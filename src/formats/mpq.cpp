#include "omc/formats/mpq.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>

#include "omc/core/byte_reader.hpp"
#include "omc/core/inflate.hpp"

namespace omc::formats {

using core::ByteReader;

namespace {

using CryptTable = std::array<uint32_t, 0x500>;

const CryptTable& crypt_table() {
    static const CryptTable table = [] {
        CryptTable t{};
        uint32_t seed = 0x00100001u;
        for (uint32_t i = 0; i < 0x100; ++i) {
            uint32_t idx = i;
            for (int k = 0; k < 5; ++k, idx += 0x100) {
                seed = (seed * 125 + 3) % 0x2AAAABu;
                uint32_t a = (seed & 0xFFFFu) << 16;
                seed = (seed * 125 + 3) % 0x2AAAABu;
                uint32_t b = seed & 0xFFFFu;
                t[idx] = a | b;
            }
        }
        return t;
    }();
    return table;
}

enum HashKind : uint32_t {
    kHashOffset = 0x000,
    kHashNameA = 0x100,
    kHashNameB = 0x200,
    kHashKey = 0x300,
};

uint32_t hash_string(const std::string& s, uint32_t kind) {
    const CryptTable& t = crypt_table();
    uint32_t s1 = 0x7FED7FEDu;
    uint32_t s2 = 0xEEEEEEEEu;
    for (char raw : s) {
        uint32_t c = uint8_t(raw);
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == '/') c = '\\';
        s1 = t[kind + c] ^ (s1 + s2);
        s2 = c + s1 + s2 + (s2 << 5) + 3;
    }
    return s1;
}

void decrypt_block(uint32_t* words, size_t n, uint32_t key) {
    const CryptTable& t = crypt_table();
    uint32_t k = key;
    uint32_t s2 = 0xEEEEEEEEu;
    for (size_t i = 0; i < n; ++i) {
        s2 += t[0x400 + (k & 0xFF)];
        uint32_t v = words[i] ^ (k + s2);
        words[i] = v;
        k = ((~k << 21) + 0x11111111u) | (k >> 11);
        s2 = v + s2 + (s2 << 5) + 3;
    }
}

uint32_t load_u32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void decrypt_bytes(uint8_t* p, size_t len, uint32_t key) {
    const CryptTable& t = crypt_table();
    uint32_t k = key;
    uint32_t s2 = 0xEEEEEEEEu;
    for (const uint8_t* end = p + len / 4 * 4; p != end; p += 4) {
        s2 += t[0x400 + (k & 0xFF)];
        const uint32_t v = load_u32(p) ^ (k + s2);
        p[0] = uint8_t(v);
        p[1] = uint8_t(v >> 8);
        p[2] = uint8_t(v >> 16);
        p[3] = uint8_t(v >> 24);
        k = ((~k << 21) + 0x11111111u) | (k >> 11);
        s2 = v + s2 + (s2 << 5) + 3;
    }
}

std::vector<uint32_t> read_u32s(const std::vector<uint8_t>& image, size_t off,
                                size_t count) {
    if (off > image.size() || count > (image.size() - off) / 4)
        throw std::runtime_error("mpq: table does not fit the archive");
    std::vector<uint32_t> out(count);
    for (size_t i = 0; i < count; ++i) out[i] = load_u32(image.data() + off + i * 4);
    return out;
}

constexpr uint32_t kFlagImplode = 0x00000100u;
constexpr uint32_t kFlagCompress = 0x00000200u;
constexpr uint32_t kFlagEncrypted = 0x00010000u;
constexpr uint32_t kFlagFixKey = 0x00020000u;
constexpr uint32_t kFlagSingleUnit = 0x01000000u;
constexpr uint32_t kFlagExists = 0x80000000u;

constexpr size_t kMaxReserve = size_t(64) << 20;

constexpr uint32_t kHashEmpty = 0xFFFFFFFFu;
constexpr uint32_t kHashDeleted = 0xFFFFFFFEu;

std::string basename_of(const std::string& name) {
    size_t p = name.find_last_of("\\/");
    return p == std::string::npos ? name : name.substr(p + 1);
}

using BzCrcTable = std::array<uint32_t, 256>;

const BzCrcTable& bz_crc_table() {
    static const BzCrcTable table = [] {
        BzCrcTable t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i << 24;
            for (int k = 0; k < 8; ++k)
                c = (c & 0x80000000u) ? (c << 1) ^ 0x04C11DB7u : (c << 1);
            t[i] = c;
        }
        return t;
    }();
    return table;
}

uint32_t bz_crc_step(uint32_t crc, uint8_t byte) {
    static const BzCrcTable& t = bz_crc_table();
    return (crc << 8) ^ t[((crc >> 24) ^ byte) & 0xFFu];
}

class BzBitReader {
public:
    BzBitReader(const uint8_t* data, size_t size) : data_(data), nbits_(size * 8) {}

    uint32_t bits(int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; ++i) {
            if (pos_ >= nbits_) throw std::runtime_error("mpq: bzip2 stream truncated");
            v = (v << 1) | ((data_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1u);
            ++pos_;
        }
        return v;
    }

private:
    const uint8_t* data_;
    size_t nbits_;
    size_t pos_ = 0;
};

constexpr int kBzMaxCodeLen = 23;

struct BzGroup {
    std::array<int64_t, kBzMaxCodeLen + 2> limit{};
    std::array<int64_t, kBzMaxCodeLen + 2> base{};
    std::vector<int> perm;
    int min_len = 0;
    int max_len = 0;
};

BzGroup bz_build_group(const std::vector<int>& len) {
    BzGroup g;
    const int alpha = int(len.size());
    g.min_len = kBzMaxCodeLen;
    g.max_len = 0;
    for (int l : len) {
        if (l < g.min_len) g.min_len = l;
        if (l > g.max_len) g.max_len = l;
    }
    g.perm.reserve(alpha);
    for (int l = g.min_len; l <= g.max_len; ++l)
        for (int s = 0; s < alpha; ++s)
            if (len[s] == l) g.perm.push_back(s);
    for (int s = 0; s < alpha; ++s) g.base[len[s] + 1] += 1;
    for (int i = 1; i <= kBzMaxCodeLen + 1; ++i) g.base[i] += g.base[i - 1];
    int64_t vec = 0;
    for (int l = g.min_len; l <= g.max_len; ++l) {
        vec += g.base[l + 1] - g.base[l];
        g.limit[l] = vec - 1;
        vec <<= 1;
    }
    for (int l = g.min_len + 1; l <= g.max_len; ++l)
        g.base[l] = ((g.limit[l - 1] + 1) << 1) - g.base[l];
    return g;
}

int bz_decode_symbol(BzBitReader& br, const BzGroup& g) {
    int l = g.min_len;
    int64_t v = int64_t(br.bits(l));
    while (l <= g.max_len && v > g.limit[l]) {
        ++l;
        if (l > g.max_len) break;
        v = (v << 1) | int64_t(br.bits(1));
    }
    if (l > g.max_len) throw std::runtime_error("mpq: bzip2 invalid Huffman code");
    int64_t rank = v - g.base[l];
    if (rank < 0 || rank >= int64_t(g.perm.size()))
        throw std::runtime_error("mpq: bzip2 invalid Huffman code");
    return g.perm[size_t(rank)];
}

std::array<uint32_t, 256> bz_read_block(BzBitReader& br, uint32_t block_max, std::vector<uint32_t>& tt) {
    bool used[256] = {};
    const uint32_t ranges = br.bits(16);
    for (int i = 0; i < 16; ++i) {
        if (!((ranges >> (15 - i)) & 1u)) continue;
        const uint32_t m = br.bits(16);
        for (int j = 0; j < 16; ++j)
            if ((m >> (15 - j)) & 1u) used[i * 16 + j] = true;
    }
    std::vector<uint8_t> seq_to_unseq;
    for (int i = 0; i < 256; ++i)
        if (used[i]) seq_to_unseq.push_back(uint8_t(i));
    if (seq_to_unseq.empty()) throw std::runtime_error("mpq: bzip2 empty symbol map");
    const int alpha = int(seq_to_unseq.size()) + 2;
    const int eob = alpha - 1;

    const int ngroups = int(br.bits(3));
    if (ngroups < 2 || ngroups > 6) throw std::runtime_error("mpq: bzip2 bad group count");
    const int nselectors = int(br.bits(15));
    if (nselectors < 1) throw std::runtime_error("mpq: bzip2 bad selector count");

    std::vector<uint8_t> selector(static_cast<size_t>(nselectors));
    {
        std::vector<uint8_t> order(static_cast<size_t>(ngroups));
        for (int i = 0; i < ngroups; ++i) order[size_t(i)] = uint8_t(i);
        for (int i = 0; i < nselectors; ++i) {
            int v = 0;
            while (br.bits(1))
                if (++v >= ngroups) throw std::runtime_error("mpq: bzip2 bad selector");
            const uint8_t sel = order[size_t(v)];
            for (int k = v; k > 0; --k) order[size_t(k)] = order[size_t(k - 1)];
            order[0] = sel;
            selector[size_t(i)] = sel;
        }
    }

    std::vector<BzGroup> groups;
    groups.reserve(size_t(ngroups));
    for (int g = 0; g < ngroups; ++g) {
        std::vector<int> len(static_cast<size_t>(alpha));
        int cur = int(br.bits(5));
        for (int s = 0; s < alpha; ++s) {
            for (;;) {
                if (cur < 1 || cur > 20)
                    throw std::runtime_error("mpq: bzip2 bad code length");
                if (!br.bits(1)) break;
                if (br.bits(1))
                    --cur;
                else
                    ++cur;
            }
            len[size_t(s)] = cur;
        }
        groups.push_back(bz_build_group(len));
    }

    tt.clear();
    std::array<uint32_t, 256> counts{};
    std::vector<uint8_t> mtf(seq_to_unseq.size());
    for (size_t i = 0; i < mtf.size(); ++i) mtf[i] = uint8_t(i);

    int group_no = -1;
    int group_pos = 0;
    auto next_symbol = [&] {
        if (group_pos == 0) {
            if (++group_no >= nselectors)
                throw std::runtime_error("mpq: bzip2 selector list exhausted");
            group_pos = 50;
        }
        --group_pos;
        return bz_decode_symbol(br, groups[selector[size_t(group_no)]]);
    };

    int sym = next_symbol();
    while (sym != eob) {
        if (sym <= 1) {
            uint64_t run = 0;
            uint64_t weight = 1;
            do {
                run += uint64_t(sym + 1) * weight;
                if (run > block_max) throw std::runtime_error("mpq: bzip2 run overflow");
                weight <<= 1;
                sym = next_symbol();
            } while (sym <= 1);
            const uint8_t byte = seq_to_unseq[mtf[0]];
            if (tt.size() + run > block_max)
                throw std::runtime_error("mpq: bzip2 block overflow");
            counts[byte] += uint32_t(run);
            tt.insert(tt.end(), size_t(run), uint32_t(byte));
            continue;
        }
        const size_t nn = size_t(sym - 1);
        if (nn >= mtf.size()) throw std::runtime_error("mpq: bzip2 symbol out of range");
        const uint8_t idx = mtf[nn];
        for (size_t k = nn; k > 0; --k) mtf[k] = mtf[k - 1];
        mtf[0] = idx;
        const uint8_t byte = seq_to_unseq[idx];
        if (tt.size() >= block_max) throw std::runtime_error("mpq: bzip2 block overflow");
        counts[byte] += 1;
        tt.push_back(uint32_t(byte));
        sym = next_symbol();
    }
    return counts;
}

struct BzSink {
    std::vector<uint8_t>& out;
    size_t left;
    uint64_t total = 0;
    uint32_t crc = 0;

    void put(size_t count, uint8_t byte) {
        for (size_t k = 0; k < count; ++k) crc = bz_crc_step(crc, byte);
        const size_t take = std::min(count, left);
        if (take == 1)
            out.push_back(byte);
        else
            out.insert(out.end(), take, byte);
        left -= take;
        total += count;
    }
};

void bz_write_block(std::vector<uint32_t>& tt, const std::array<uint32_t, 256>& counts, uint32_t orig_ptr, BzSink& sink) {
    const uint32_t nblock = uint32_t(tt.size());
    if (nblock == 0 || orig_ptr >= nblock)
        throw std::runtime_error("mpq: bzip2 bad origin pointer");

    std::array<uint32_t, 257> cftab{};
    for (int i = 0; i < 256; ++i) cftab[size_t(i) + 1] = counts[size_t(i)];
    for (int i = 1; i <= 256; ++i) cftab[size_t(i)] += cftab[size_t(i) - 1];
    for (uint32_t i = 0; i < nblock; ++i) {
        const uint8_t ch = uint8_t(tt[i] & 0xFFu);
        tt[cftab[ch]] |= (i << 8);
        cftab[ch] += 1;
    }
    uint32_t tpos = tt[orig_ptr] >> 8;

    sink.crc = 0xFFFFFFFFu;
    int run = 0;
    int prev = -1;
    for (uint32_t i = 0; i < nblock; ++i) {
        if (tpos >= nblock) throw std::runtime_error("mpq: bzip2 broken BWT chain");
        tpos = tt[tpos];
        const uint8_t byte = uint8_t(tpos & 0xFFu);
        tpos >>= 8;
        if (run == 4) {
            sink.put(size_t(byte), uint8_t(prev));
            run = 0;
            prev = -1;
            continue;
        }
        if (int(byte) == prev) {
            ++run;
        } else {
            run = 1;
            prev = int(byte);
        }
        sink.put(1, byte);
    }
}

void bzip2_append(const uint8_t* data, size_t size, size_t limit, std::vector<uint32_t>& tt, std::vector<uint8_t>& out) {
    if (size < 4 || data[0] != 'B' || data[1] != 'Z' || data[2] != 'h')
        throw std::runtime_error("mpq: bzip2 bad stream header");
    const int level = data[3] - '0';
    if (level < 1 || level > 9) throw std::runtime_error("mpq: bzip2 bad block-size level");
    const uint32_t block_max = uint32_t(level) * 100000u;

    BzBitReader br(data, size);
    br.bits(32);

    BzSink sink{out, limit};
    uint32_t combined_crc = 0;
    for (;;) {
        const uint32_t magic_hi = br.bits(24);
        const uint32_t magic_lo = br.bits(24);
        if (magic_hi == 0x177245u && magic_lo == 0x385090u) {
            const uint32_t stored = br.bits(32);
            if (stored != combined_crc)
                throw std::runtime_error("mpq: bzip2 stream CRC mismatch");
            break;
        }
        if (magic_hi != 0x314159u || magic_lo != 0x265359u)
            throw std::runtime_error("mpq: bzip2 bad block magic");

        const uint32_t block_crc = br.bits(32);
        if (br.bits(1))
            throw std::runtime_error("mpq: bzip2 randomised block not supported");
        const uint32_t orig_ptr = br.bits(24);

        const std::array<uint32_t, 256> counts = bz_read_block(br, block_max, tt);
        bz_write_block(tt, counts, orig_ptr, sink);
        if (~sink.crc != block_crc)
            throw std::runtime_error("mpq: bzip2 block CRC mismatch");
        combined_crc = ((combined_crc << 1) | (combined_crc >> 31)) ^ block_crc;
        if (sink.total > limit) break;
    }
}

[[noreturn]] void fail(const std::string& what, const std::string& name) { throw std::runtime_error("mpq: " + what + ": " + name); }

struct Unpacker {
    const std::string& name;
    uint32_t flags;
    size_t file_limit;
    std::vector<uint8_t>& out;
    std::vector<uint8_t> plain;
    std::vector<uint32_t> chain;

    bool compressed() const { return (flags & (kFlagCompress | kFlagImplode)) != 0; }

    void append(const uint8_t* data, size_t len, size_t out_size, uint32_t key) {
        if (flags & kFlagEncrypted) {
            plain.assign(data, data + len);
            decrypt_bytes(plain.data(), len, key);
            data = plain.data();
        }
        const size_t room = file_limit - out.size();
        if (!compressed() || len >= out_size)
            out.insert(out.end(), data, data + std::min({len, out_size, room + 1}));
        else
            unpack(data, len, std::min(out_size, room + 1));
        if (out.size() > file_limit) fail("file unpacks to too many bytes", name);
    }

private:
    void unpack(const uint8_t* data, size_t len, size_t most) {
        if (flags & kFlagImplode) fail("PKWARE implode not supported (TODO)", name);
        if (!len) fail("empty compressed sector", name);
        const uint8_t method = data[0];
        const uint8_t* body = data + 1;
        const size_t body_len = len - 1;
        if (method == 0x02) {
            if (body_len >= 2 && body_len < 6 && (body[1] & 0x20)) fail("truncated zlib header", name);
            core::zlib_inflate_head(body, body_len, most, out);
        } else if (method == 0x10) {
            bzip2_append(body, body_len, most, chain, out);
        } else if (method == 0) {
            out.insert(out.end(), body, body + std::min(body_len, most));
        } else {
            const char* digits = "0123456789abcdef";
            const char text[] = {digits[method >> 4], digits[method & 0xF], 0};
            fail(std::string("unsupported compression 0x") + text, name);
        }
    }
};

}

Mpq Mpq::open(const std::vector<uint8_t>& bytes) {
    Mpq m;
    m.image_ = bytes;
    m.parse();
    return m;
}

Mpq Mpq::open(std::vector<uint8_t>&& bytes) {
    Mpq m;
    m.image_ = std::move(bytes);
    m.parse();
    return m;
}

void Mpq::parse() {
    bool found = false;
    for (size_t o = 0; o + 4 <= image_.size(); o += 512) {
        if (image_[o] == 'M' && image_[o + 1] == 'P' && image_[o + 2] == 'Q' &&
            image_[o + 3] == 0x1A) {
            base_ = o;
            found = true;
            break;
        }
    }
    if (!found) throw std::runtime_error("mpq: no MPQ header signature");

    ByteReader h(image_);
    h.seek(base_ + 12);
    format_version_ = h.u16le();
    uint32_t sector_shift = h.u16le();
    if ((sector_shift & 0x1F) > 22)
        throw std::runtime_error("mpq: implausible sector size shift");
    sector_size_ = 512u << (sector_shift & 0x1F);
    uint32_t hash_pos = h.u32le();
    uint32_t block_pos = h.u32le();
    uint32_t hash_count = h.u32le();
    uint32_t block_count = h.u32le();

    if (hash_count) {
        auto words = read_u32s(image_, base_ + hash_pos, size_t(hash_count) * 4);
        decrypt_block(words.data(), words.size(), hash_string("(hash table)", kHashKey));
        hash_.resize(hash_count);
        for (uint32_t i = 0; i < hash_count; ++i) {
            hash_[i].name1 = words[i * 4 + 0];
            hash_[i].name2 = words[i * 4 + 1];
            hash_[i].locale_platform = words[i * 4 + 2];
            hash_[i].block_index = words[i * 4 + 3];
        }
    }

    if (block_count) {
        auto words = read_u32s(image_, base_ + block_pos, size_t(block_count) * 4);
        decrypt_block(words.data(), words.size(), hash_string("(block table)", kHashKey));
        block_.resize(block_count);
        for (uint32_t i = 0; i < block_count; ++i) {
            block_[i].file_pos = words[i * 4 + 0];
            block_[i].comp_size = words[i * 4 + 1];
            block_[i].file_size = words[i * 4 + 2];
            block_[i].flags = words[i * 4 + 3];
        }
    }
}

long Mpq::find(const std::string& name) const {
    if (hash_.empty()) return -1;
    uint32_t size = uint32_t(hash_.size());
    uint32_t start = hash_string(name, kHashOffset) % size;
    uint32_t a = hash_string(name, kHashNameA);
    uint32_t b = hash_string(name, kHashNameB);
    for (uint32_t i = 0; i < size; ++i) {
        const HashEntry& e = hash_[(start + i) % size];
        if (e.block_index == kHashEmpty) return -1;
        if (e.block_index != kHashDeleted && e.name1 == a && e.name2 == b)
            return long(e.block_index);
    }
    return -1;
}

bool Mpq::contains(const std::string& name) const {
    long bi = find(name);
    if (bi < 0 || size_t(bi) >= block_.size()) return false;
    return (block_[size_t(bi)].flags & kFlagExists) != 0;
}

size_t Mpq::file_count() const {
    size_t n = 0;
    for (const HashEntry& e : hash_) {
        if (e.block_index >= block_.size()) continue;
        if (block_[e.block_index].flags & kFlagExists) ++n;
    }
    return n;
}

size_t Mpq::file_size(const std::string& name) const {
    const long bi = find(name);
    return bi < 0 || size_t(bi) >= block_.size() ? 0 : block_[size_t(bi)].file_size;
}

std::vector<uint8_t> Mpq::read_head(const std::string& name, size_t bytes) const {
    std::vector<uint8_t> out = read_upto(name, bytes);
    if (out.size() > bytes) out.resize(bytes);
    return out;
}

std::vector<uint8_t> Mpq::read_upto(const std::string& name, size_t bytes) const {
    long bi = find(name);
    if (bi < 0 || size_t(bi) >= block_.size())
        throw std::runtime_error("mpq: file not found: " + name);
    const BlockEntry& b = block_[size_t(bi)];
    if (!(b.flags & kFlagExists))
        throw std::runtime_error("mpq: no EXISTS flag: " + name);

    const size_t pos = base_ + b.file_pos;
    const uint32_t fsize = b.file_size;
    const bool encrypted = (b.flags & kFlagEncrypted) != 0;

    uint32_t key = 0;
    if (encrypted) {
        key = hash_string(basename_of(name), kHashKey);
        if (b.flags & kFlagFixKey) key = (key + b.file_pos) ^ fsize;
    }

    auto require = [&](size_t end) {
        if (end > image_.size()) fail("read past end", name);
    };

    std::vector<uint8_t> out;
    Unpacker to{name, b.flags, std::max(image_.size(), core::kInflateMaxOutput), out, {}, {}};

    if (b.flags & kFlagSingleUnit) {
        require(pos + b.comp_size);
        to.append(image_.data() + pos, b.comp_size, fsize, key);
        return out;
    }

    const size_t nsec = (size_t(fsize) + sector_size_ - 1) / sector_size_;
    if (!to.compressed()) {
        require(pos + fsize);
        const size_t want = bytes >= fsize ? fsize : std::min<size_t>(fsize, (bytes + sector_size_ - 1) / sector_size_ * sector_size_);
        out.assign(image_.data() + pos, image_.data() + pos + want);
        if (encrypted)
            for (size_t off = 0, i = 0; off < want; off += sector_size_, ++i)
                decrypt_bytes(out.data() + off, std::min<size_t>(sector_size_, want - off), uint32_t(key + i));
        return out;
    }

    require(pos + (nsec + 1) * 4);
    auto sot = read_u32s(image_, pos, nsec + 1);
    if (encrypted) decrypt_block(sot.data(), sot.size(), uint32_t(key - 1));

    const size_t packed = std::min<size_t>(b.comp_size, image_.size());
    const size_t likely = std::max(image_.size(), std::min(packed * 8, kMaxReserve));
    out.reserve(std::min({size_t(fsize), likely, bytes}));
    for (size_t i = 0; i < nsec && out.size() < bytes; ++i) {
        if (sot[i + 1] < sot[i]) fail("bad sector table", name);
        const size_t sec_off = pos + sot[i];
        const size_t sec_len = sot[i + 1] - sot[i];
        require(sec_off + sec_len);
        to.append(image_.data() + sec_off, sec_len, std::min<size_t>(sector_size_, fsize - i * sector_size_), uint32_t(key + i));
    }
    return out;
}

std::vector<std::string> Mpq::list() const {
    std::vector<std::string> names;
    if (!contains("(listfile)")) return names;
    std::vector<uint8_t> data;
    try {
        data = read_file("(listfile)");
    } catch (const std::exception&) {
        return names;
    }
    std::string cur;
    auto flush = [&] {
        if (!cur.empty()) names.push_back(cur);
        cur.clear();
    };
    for (uint8_t byte : data) {
        char c = char(byte);
        if (c == '\r' || c == '\n' || c == ';')
            flush();
        else
            cur.push_back(c);
    }
    flush();
    return names;
}

}
