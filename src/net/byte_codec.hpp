#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace omc::net {

inline std::size_t utf8_sequence(const std::string& s, std::size_t at) {
    const auto byte = [&](std::size_t i) { return i < s.size() ? uint8_t(s[i]) : uint8_t(0); };
    const auto tail = [&](std::size_t i) { return (byte(i) & 0xC0) == 0x80; };
    const uint8_t a = byte(at);
    const uint8_t b = byte(at + 1);
    if (a >= 0x20 && a < 0x7F) return 1;
    if (a >= 0xC2 && a <= 0xDF && tail(at + 1)) return a == 0xC2 && b < 0xA0 ? 0 : 2;
    if (a >= 0xE0 && a <= 0xEF && tail(at + 1) && tail(at + 2))
        return (a == 0xE0 && b < 0xA0) || (a == 0xED && b >= 0xA0) ? 0 : 3;
    if (a >= 0xF0 && a <= 0xF4 && tail(at + 1) && tail(at + 2) && tail(at + 3))
        return (a == 0xF0 && b < 0x90) || (a == 0xF4 && b >= 0x90) ? 0 : 4;
    return 0;
}

inline std::string clean_text(const std::string& s, std::size_t limit) {
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t n = utf8_sequence(s, i);
        if (n == 0) {
            ++i;
            continue;
        }
        if (out.size() + n > limit) break;
        out.append(s, i, n);
        i += n;
    }
    return out;
}

struct ByteWriter {
    std::vector<uint8_t>& o;
    void u8(uint8_t v) { o.push_back(v); }
    void u16(uint16_t v) {
        for (int i = 0; i < 2; ++i) o.push_back(uint8_t(v >> (8 * i)));
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> (8 * i)));
    }
    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) o.push_back(uint8_t(v >> (8 * i)));
    }
    void text(const std::string& s, std::size_t limit) {
        const std::string t = clean_text(s, limit < 255 ? limit : 255);
        u8(uint8_t(t.size()));
        o.insert(o.end(), t.begin(), t.end());
    }
    template <std::size_t N>
    void raw(const std::array<uint8_t, N>& a) {
        o.insert(o.end(), a.begin(), a.end());
    }
};

struct ByteReader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    bool avail(std::size_t n) {
        if (!ok || std::size_t(end - p) < n) ok = false;
        return ok;
    }
    uint64_t number(int n) {
        if (!avail(std::size_t(n))) return 0;
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i);
        p += n;
        return v;
    }
    uint8_t u8() { return uint8_t(number(1)); }
    uint16_t u16() { return uint16_t(number(2)); }
    uint32_t u32() { return uint32_t(number(4)); }
    uint64_t u64() { return number(8); }
    std::string text(std::size_t limit) {
        const std::size_t n = u8();
        if (!avail(n)) return {};
        std::string s(reinterpret_cast<const char*>(p), n);
        p += n;
        if (n > limit || clean_text(s, limit) != s) ok = false;
        return s;
    }
    template <std::size_t N>
    void raw(std::array<uint8_t, N>& a) {
        for (uint8_t& b : a) b = u8();
    }
    bool flag() {
        const uint8_t v = u8();
        if (v > 1) ok = false;
        return v == 1;
    }
};

inline ByteReader reader_over(const std::vector<uint8_t>& b) { return ByteReader{b.data(), b.data() + b.size()}; }

}
