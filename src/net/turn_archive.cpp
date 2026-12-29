#include "omc/net/turn_archive.hpp"

#include <algorithm>
#include <exception>
#include <utility>

#include "byte_codec.hpp"
#include "omc/core/inflate.hpp"
#include "omc/net/wire.hpp"

namespace omc::net {

namespace {

constexpr std::size_t kSegment = 32 * 1024;
constexpr std::size_t kSegmentPackedMax = kSegment + 5;
constexpr std::size_t kTurnOverhead = 4 + 1 + 8;
constexpr std::size_t kMaxRaw = std::size_t(kArchiveBlockTurns) * (kMaxFrameBody + kTurnOverhead);
constexpr std::size_t kMinMatch = 3;
constexpr std::size_t kMaxMatch = 258;
constexpr int kMaxChain = 64;
constexpr std::size_t kHashSize = 1 << 13;

constexpr uint16_t kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                   31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

struct BitWriter {
    std::vector<uint8_t> out;
    uint32_t hold = 0;
    int fill = 0;

    void bits(uint32_t v, int n) {
        for (int i = 0; i < n; ++i) {
            hold |= ((v >> i) & 1u) << fill;
            if (++fill == 8) flush();
        }
    }
    void code(uint32_t v, int n) {
        for (int i = n - 1; i >= 0; --i) bits(v >> i, 1);
    }
    void flush() {
        if (fill == 0) return;
        out.push_back(uint8_t(hold));
        hold = 0;
        fill = 0;
    }
    void literal(uint32_t s) {
        if (s < 144) code(0x30 + s, 8);
        else if (s < 256) code(0x190 + s - 144, 9);
        else if (s < 280) code(s - 256, 7);
        else code(0xC0 + s - 280, 8);
    }
    void match(std::size_t len, std::size_t dist) {
        int l = 28;
        while (kLenBase[l] > len) --l;
        literal(uint32_t(257 + l));
        bits(uint32_t(len - kLenBase[l]), kLenExtra[l]);
        int d = 29;
        while (kDistBase[d] > dist) --d;
        code(uint32_t(d), 5);
        bits(uint32_t(dist - kDistBase[d]), kDistExtra[d]);
    }
};

std::size_t hash3(const uint8_t* p) {
    const uint32_t v = uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16;
    return (v * 2654435761u) >> 19;
}

std::vector<uint8_t> deflate_segment(const uint8_t* p, std::size_t n) {
    BitWriter w;
    w.bits(1, 1);
    w.bits(1, 2);
    std::vector<int32_t> head(kHashSize, -1), prev(n, -1);
    const auto note = [&](std::size_t i) {
        if (i + kMinMatch > n) return;
        int32_t& h = head[hash3(p + i)];
        prev[i] = h;
        h = int32_t(i);
    };
    for (std::size_t i = 0; i < n;) {
        std::size_t best = 0, dist = 0;
        if (i + kMinMatch <= n) {
            const std::size_t limit = std::min(kMaxMatch, n - i);
            int chain = kMaxChain;
            for (int32_t c = head[hash3(p + i)]; c >= 0 && chain-- > 0; c = prev[std::size_t(c)]) {
                std::size_t len = 0;
                while (len < limit && p[std::size_t(c) + len] == p[i + len]) ++len;
                if (len > best) {
                    best = len;
                    dist = i - std::size_t(c);
                    if (len == limit) break;
                }
            }
        }
        if (best < kMinMatch) {
            w.literal(p[i]);
            note(i++);
            continue;
        }
        w.match(best, dist);
        for (std::size_t k = 0; k < best; ++k) note(i++);
    }
    w.literal(256);
    w.flush();
    if (w.out.size() <= n + 5) return w.out;
    std::vector<uint8_t> stored{uint8_t(1), uint8_t(n), uint8_t(n >> 8), uint8_t(~n), uint8_t(~n >> 8)};
    stored.insert(stored.end(), p, p + n);
    return stored;
}

core::Sha256Digest block_digest(const core::Sha256Digest& previous, const ArchiveBlock& b) {
    std::vector<uint8_t> head;
    ByteWriter w{head};
    w.raw(previous);
    w.u32(b.first);
    w.u32(b.turns);
    w.u32(b.raw_size);
    core::Sha256 h;
    h.update(head.data(), head.size());
    h.update(b.packed.data(), b.packed.size());
    return h.finish();
}

}

std::vector<uint8_t> pack_bytes(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> out;
    ByteWriter w{out};
    for (std::size_t at = 0; at < raw.size();) {
        const std::size_t n = std::min(kSegment, raw.size() - at);
        const std::vector<uint8_t> seg = deflate_segment(raw.data() + at, n);
        w.u32(uint32_t(seg.size()));
        out.insert(out.end(), seg.begin(), seg.end());
        at += n;
    }
    return out;
}

bool unpack_bytes(const std::vector<uint8_t>& packed, std::size_t raw_size, std::vector<uint8_t>& out) {
    out.clear();
    ByteReader r = reader_over(packed);
    while (out.size() < raw_size) {
        const std::size_t want = std::min(kSegment, raw_size - out.size());
        const std::size_t size = r.u32();
        if (size > kSegmentPackedMax || !r.avail(size)) return false;
        try {
            const std::vector<uint8_t> seg = core::raw_inflate(r.p, size, want);
            if (seg.size() != want) return false;
            out.insert(out.end(), seg.begin(), seg.end());
        } catch (const std::exception&) {
            return false;
        }
        r.p += size;
    }
    return r.p == r.end;
}

std::vector<uint8_t> encode_block(const ArchiveBlock& b) {
    std::vector<uint8_t> o;
    ByteWriter w{o};
    w.u32(b.first);
    w.u32(b.turns);
    w.u32(b.raw_size);
    w.raw(b.digest);
    o.insert(o.end(), b.packed.begin(), b.packed.end());
    return o;
}

bool decode_block(const std::vector<uint8_t>& bytes, ArchiveBlock& out) {
    ByteReader r = reader_over(bytes);
    ArchiveBlock b;
    b.first = r.u32();
    b.turns = r.u32();
    b.raw_size = r.u32();
    r.raw(b.digest);
    if (!r.ok) return false;
    b.packed.assign(r.p, r.end);
    out = std::move(b);
    return true;
}

core::Sha256Digest archive_root(const ArchiveKey& game) { return core::sha256(game.data(), game.size()); }

ArchiveBlock pack_block(const core::Sha256Digest& previous, const ArchivedTurn* turns, std::size_t count) {
    std::vector<uint8_t> raw;
    ByteWriter w{raw};
    for (std::size_t i = 0; i < count; ++i) {
        const std::vector<uint8_t> body = encode_turn(turns[i].turn);
        w.u32(uint32_t(body.size()));
        raw.insert(raw.end(), body.begin(), body.end());
    }
    for (std::size_t i = 0; i < count; ++i) {
        w.u8(turns[i].hashed ? 1 : 0);
        w.u64(turns[i].hash);
    }
    ArchiveBlock b;
    b.first = count ? turns[0].turn.n : 0;
    b.turns = uint32_t(count);
    b.raw_size = uint32_t(raw.size());
    b.packed = pack_bytes(raw);
    b.digest = block_digest(previous, b);
    return b;
}

bool TurnArchive::append(const Turn& t) {
    if (t.n != next_turn() || t.ticks < 0) return false;
    open_.push_back(ArchivedTurn{t, false, 0});
    hashes_.push_back({});
    return true;
}

bool TurnArchive::set_hash(uint32_t turn, uint64_t hash) {
    if (turn >= next_turn() || hashes_[turn].known) return false;
    hashes_[turn] = HashEntry{hash, true};
    ArchivedTurn& t = open_[turn - open_.front().turn.n];
    t.hashed = true;
    t.hash = hash;
    seal();
    return true;
}

bool TurnArchive::hash_at(uint32_t turn, uint64_t& out) const {
    if (turn >= next_turn() || !hashes_[turn].known) return false;
    out = hashes_[turn].hash;
    return true;
}

bool TurnArchive::newest_hash(uint32_t& turn, uint64_t& out) const {
    for (std::size_t n = hashes_.size(); n-- > 0;) {
        if (!hashes_[n].known) continue;
        turn = uint32_t(n);
        out = hashes_[n].hash;
        return true;
    }
    return false;
}

void TurnArchive::seal() {
    while (open_.size() >= kArchiveBlockTurns) {
        const auto end = open_.begin() + std::ptrdiff_t(kArchiveBlockTurns);
        if (!std::all_of(open_.begin(), end, [](const ArchivedTurn& t) { return t.hashed; })) return;
        blocks_.push_back(pack_block(head_, open_.data(), kArchiveBlockTurns));
        head_ = blocks_.back().digest;
        open_.erase(open_.begin(), end);
    }
}

std::vector<ArchiveBlock> TurnArchive::tail() const {
    std::vector<ArchiveBlock> out;
    core::Sha256Digest head = head_;
    for (std::size_t at = 0; at < open_.size(); at += kArchiveBlockTurns) {
        out.push_back(pack_block(head, open_.data() + at, std::min<std::size_t>(kArchiveBlockTurns, open_.size() - at)));
        head = out.back().digest;
    }
    return out;
}

std::size_t TurnArchive::packed_bytes() const {
    std::size_t n = 0;
    for (const ArchiveBlock& b : blocks_) n += b.packed.size();
    return n;
}

bool ArchiveReader::refuse(const char* why) {
    error_ = why;
    return false;
}

bool ArchiveReader::link(const ArchiveBlock& b) {
    if (!error_.empty()) return false;
    if (b.first != next_ || b.turns == 0 || b.turns > kArchiveBlockTurns || b.raw_size > kMaxRaw)
        return refuse("block out of order");
    if (block_digest(head_, b) != b.digest) return refuse("block digest differs");
    next_ += b.turns;
    head_ = b.digest;
    return true;
}

bool ArchiveReader::open(const ArchiveBlock& b, std::vector<ArchivedTurn>& out) {
    if (!error_.empty()) return false;
    std::vector<uint8_t> raw;
    if (!unpack_bytes(b.packed, b.raw_size, raw)) return refuse("block does not unpack");
    ByteReader r = reader_over(raw);
    std::vector<ArchivedTurn> turns(b.turns);
    for (uint32_t i = 0; i < b.turns; ++i) {
        const std::size_t size = r.u32();
        if (size > kMaxFrameBody || !r.avail(size)) return refuse("bad turn");
        const std::vector<uint8_t> body(r.p, r.p + size);
        r.p += size;
        if (!decode_turn(body, turns[i].turn) || turns[i].turn.n != b.first + i) return refuse("bad turn");
    }
    for (ArchivedTurn& t : turns) {
        t.hashed = r.flag();
        t.hash = r.u64();
    }
    if (!r.ok || r.p != r.end) return refuse("bad hash log");
    for (ArchivedTurn& t : turns) out.push_back(std::move(t));
    return true;
}

}
