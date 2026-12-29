#include "omc/core/inflate.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace omc::core {
namespace {

constexpr uint32_t kLongestCode = 15;
constexpr uint32_t kTableBits = 10;
constexpr int kMaxLiterals = 288;
constexpr int kMaxDistances = 32;

class BitReader {
public:
    BitReader(const uint8_t* d, size_t n) : d_(d), n_(n) {}

    uint32_t bits(uint32_t count) {
        if (have_ < count) fill();
        const uint32_t v = uint32_t(hold_) & ((1u << count) - 1);
        drop(count);
        return v;
    }
    uint64_t peek_code() {
        if (have_ < kLongestCode) fill();
        return hold_;
    }
    uint32_t have() const { return have_; }
    void drop(uint32_t count) {
        if (count > have_) out_of_input();
        hold_ >>= count;
        have_ -= count;
    }
    void align() {
        pos_ -= have_ / 8;
        hold_ = 0;
        have_ = 0;
    }
    const uint8_t* bytes(size_t count) {
        if (count > n_ - pos_) out_of_input();
        const uint8_t* p = d_ + pos_;
        pos_ += count;
        return p;
    }
    [[noreturn]] static void out_of_input() { throw std::runtime_error("inflate: out of input"); }

private:
    void fill() {
        if (n_ - pos_ >= 8) {
            uint64_t word;
            std::memcpy(&word, d_ + pos_, 8);
            hold_ |= word << have_;
            const uint32_t took = (63 - have_) / 8;
            pos_ += took;
            have_ += took * 8;
            return;
        }
        while (have_ <= 55 && pos_ < n_) {
            hold_ |= uint64_t(d_[pos_++]) << have_;
            have_ += 8;
        }
    }

    const uint8_t* d_;
    size_t n_;
    size_t pos_ = 0;
    uint64_t hold_ = 0;
    uint32_t have_ = 0;
};

class Huffman {
public:
    void build(const uint8_t* lengths, int n) {
        std::fill(std::begin(count_), std::end(count_), uint16_t(0));
        for (int i = 0; i < n; ++i) ++count_[lengths[i]];
        count_[0] = 0;
        longest_ = kLongestCode;
        while (longest_ && !count_[longest_]) --longest_;
        uint16_t at[kLongestCode + 2] = {};
        for (uint32_t l = 1; l <= longest_; ++l) at[l + 1] = uint16_t(at[l] + count_[l]);
        for (int i = 0; i < n; ++i)
            if (lengths[i]) symbol_[at[lengths[i]]++] = uint16_t(i);
        fill_table();
    }

    int decode(BitReader& br) const {
        const uint64_t hold = br.peek_code();
        const uint16_t entry = table_[hold & mask_];
        if (!entry) return decode_long(br, hold);
        br.drop(entry & 15u);
        return entry >> 4;
    }

private:
    void fill_table() {
        const uint32_t bits = std::min(longest_, kTableBits), size = 1u << bits;
        mask_ = size - 1;
        std::fill(table_, table_ + size, uint16_t(0));
        uint32_t code = 0, index = 0;
        for (uint32_t l = 1; l <= bits; ++l, code <<= 1)
            for (uint32_t k = 0; k < count_[l]; ++k, ++code, ++index) {
                if (code >> l) return;
                uint32_t slot = 0;
                for (uint32_t b = 0; b < l; ++b) slot |= ((code >> b) & 1u) << (l - 1 - b);
                for (; slot < size; slot += 1u << l) table_[slot] = uint16_t(symbol_[index] << 4 | l);
            }
    }

    int decode_long(BitReader& br, uint64_t hold) const {
        uint32_t code = 0, first = 0, index = 0;
        for (uint32_t l = 1; l <= longest_; ++l) {
            if (l > br.have()) BitReader::out_of_input();
            code |= uint32_t(hold >> (l - 1)) & 1u;
            if (code < first + count_[l]) {
                br.drop(l);
                return symbol_[index + code - first];
            }
            index += count_[l];
            first = (first + count_[l]) << 1;
            code <<= 1;
        }
        throw std::runtime_error("inflate: bad Huffman code");
    }

    uint16_t table_[1u << kTableBits];
    uint16_t symbol_[kMaxLiterals];
    uint16_t count_[kLongestCode + 1];
    uint32_t mask_ = 0;
    uint32_t longest_ = 0;
};

const uint16_t kLenBase[29] = {3,   4,   5,   6,   7,   8,   9,   10,  11, 13,
                               15,  17,  19,  23,  27,  31,  35,  43,  51, 59,
                               67,  83,  99,  115, 131, 163, 195, 227, 258};
const uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                               2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1,    2,    3,    4,    5,    7,     9,    13,
                                17,   25,   33,   49,   65,   97,    129,  193,
                                257,  385,  513,  769,  1025, 1537,  2049, 3073,
                                4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,
                                4, 4, 5, 5, 6, 6, 7, 7,  8,  8,
                                9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

class Output {
public:
    Output(std::vector<uint8_t>& to, size_t expect, size_t limit, bool cut)
        : to_(to), start_(to.size()), at_(start_), limit_(limit), expect_(expect), cut_(cut) {}

    bool literal(uint8_t byte) {
        if (at_ == to_.size() && !room(1)) return false;
        to_[at_++] = byte;
        return true;
    }
    bool stored(BitReader& br, size_t length) {
        const size_t take = room(length);
        const uint8_t* from = br.bytes(take);
        if (take) std::memcpy(to_.data() + at_, from, take);
        at_ += take;
        return take == length;
    }
    bool repeat(size_t distance, size_t length) {
        if (distance > at_ - start_) throw std::runtime_error("inflate: distance too far back");
        const size_t take = length <= to_.size() - at_ ? length : room(length);
        uint8_t* to = to_.data() + at_;
        const uint8_t* from = to - distance;
        at_ += take;
        if (distance >= 8 && to_.size() - at_ >= 8) {
            for (size_t i = 0; i < take; i += 8) std::memcpy(to + i, from + i, 8);
        } else if (distance == 1) {
            std::fill(to, to + take, *from);
        } else {
            for (size_t i = 0; i < take; ++i) to[i] = from[i];
        }
        return take == length;
    }
    void finish() { to_.resize(at_); }

private:
    size_t room(size_t more) {
        const size_t left = limit_ - (at_ - start_);
        if (more > left && !cut_) throw std::runtime_error("inflate: output too large");
        more = std::min(more, left);
        if (more > to_.size() - at_) {
            const size_t used = at_ - start_;
            to_.resize(start_ + std::min(limit_, std::max(used + more, used ? used * 2 : expect_)));
        }
        return more;
    }

    std::vector<uint8_t>& to_;
    size_t start_;
    size_t at_;
    size_t limit_;
    size_t expect_;
    bool cut_;
};

bool inflate_codes(BitReader& br, const Huffman& lit, const Huffman& dist, Output& out) {
    for (;;) {
        int sym = lit.decode(br);
        if (sym < 256) {
            if (!out.literal(uint8_t(sym))) return false;
            continue;
        }
        if (sym == 256) return true;
        sym -= 257;
        if (sym >= 29) throw std::runtime_error("inflate: bad length symbol");
        const size_t length = kLenBase[sym] + br.bits(kLenExtra[sym]);
        const int dsym = dist.decode(br);
        if (dsym >= 30) throw std::runtime_error("inflate: bad distance symbol");
        const size_t distance = kDistBase[dsym] + br.bits(kDistExtra[dsym]);
        if (!out.repeat(distance, length)) return false;
    }
}

struct Codes {
    Huffman lit, dist;
};

const Codes& fixed_codes() {
    static const Codes codes = [] {
        uint8_t l[kMaxLiterals];
        for (int i = 0; i < kMaxLiterals; ++i) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        Codes c;
        c.lit.build(l, kMaxLiterals);
        std::fill(l, l + 30, uint8_t(5));
        c.dist.build(l, 30);
        return c;
    }();
    return codes;
}

void read_dynamic(BitReader& br, Codes& codes) {
    static const uint8_t kOrder[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                       11, 4,  12, 3, 13, 2, 14, 1, 15};
    const int hlit = int(br.bits(5)) + 257;
    const int hdist = int(br.bits(5)) + 1;
    const int hclen = int(br.bits(4)) + 4;

    uint8_t lengths[kMaxLiterals + kMaxDistances] = {};
    for (int i = 0; i < hclen; ++i) lengths[kOrder[i]] = uint8_t(br.bits(3));
    Huffman& cl = codes.dist;
    cl.build(lengths, 19);

    const int all = hlit + hdist;
    for (int n = 0; n < all;) {
        const int sym = cl.decode(br);
        if (sym < 16) {
            lengths[n++] = uint8_t(sym);
            continue;
        }
        if (sym == 16 && n == 0) throw std::runtime_error("inflate: repeat w/o prev");
        const uint8_t value = sym == 16 ? lengths[n - 1] : uint8_t(0);
        const int times = int(sym == 16 ? 3 + br.bits(2) : sym == 17 ? 3 + br.bits(3) : 11 + br.bits(7));
        if (times > all - n) throw std::runtime_error("inflate: code length overrun");
        std::fill(lengths + n, lengths + n + times, value);
        n += times;
    }
    codes.lit.build(lengths, hlit);
    codes.dist.build(lengths + hlit, hdist);
}

void inflate_stream(const uint8_t* data, size_t size, Output out) {
    BitReader br(data, size);
    Codes codes;
    for (bool more = true; more;) {
        const bool last = br.bits(1) != 0;
        const uint32_t type = br.bits(2);
        if (type == 0) {
            br.align();
            const uint8_t* head = br.bytes(4);
            more = out.stored(br, size_t(head[0] | head[1] << 8));
        } else if (type == 1) {
            const Codes& fixed = fixed_codes();
            more = inflate_codes(br, fixed.lit, fixed.dist, out);
        } else if (type == 2) {
            read_dynamic(br, codes);
            more = inflate_codes(br, codes.lit, codes.dist, out);
        } else {
            throw std::runtime_error("inflate: reserved block type");
        }
        more = more && !last;
    }
    out.finish();
}

size_t expected(size_t size) { return std::max(size, size_t(64)) * 2; }

size_t zlib_body(const uint8_t* data, size_t size) {
    if (size < 2) throw std::runtime_error("zlib: too small");
    uint8_t cmf = data[0], flg = data[1];
    if ((cmf & 0x0F) != 8) throw std::runtime_error("zlib: not deflate");
    if (((cmf << 8) | flg) % 31 != 0) throw std::runtime_error("zlib: bad check");
    size_t start = 2;
    if (flg & 0x20) start += 4;
    if (size < start) throw std::runtime_error("zlib: truncated dictionary id");
    return start;
}

}

std::vector<uint8_t> raw_inflate(const uint8_t* data, size_t size, size_t max_output) {
    std::vector<uint8_t> out;
    inflate_stream(data, size, Output(out, expected(size), max_output, false));
    return out;
}

std::vector<uint8_t> zlib_inflate(const uint8_t* data, size_t size, size_t max_output) {
    const size_t start = zlib_body(data, size);
    return raw_inflate(data + start, size - start, max_output);
}

std::vector<uint8_t> zlib_inflate_head(const uint8_t* data, size_t size, size_t bytes) {
    std::vector<uint8_t> out;
    zlib_inflate_head(data, size, bytes, out);
    return out;
}

void zlib_inflate_head(const uint8_t* data, size_t size, size_t bytes, std::vector<uint8_t>& append_to) {
    const size_t start = zlib_body(data, size);
    inflate_stream(data + start, size - start, Output(append_to, expected(size), bytes, true));
}

}
