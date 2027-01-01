#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

inline constexpr std::size_t kMostInRuns = std::size_t(1) << 26;

template <class T>
inline constexpr bool kInRuns = std::is_unsigned_v<T> && !std::is_same_v<T, bool>;

template <class T>
using Bits = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;

inline std::uint64_t sum_of(const std::uint8_t* at, std::size_t n) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::size_t i = 0; i < n; ++i) h = (h ^ at[i]) * 1099511628211ull;
    return h;
}

template <class Map>
auto sorted_keys(const Map& m) {
    std::vector<typename Map::key_type> keys;
    keys.reserve(m.size());
    for (const auto& row : m) {
        if constexpr (std::is_same_v<typename Map::key_type, typename Map::value_type>) keys.push_back(row);
        else keys.push_back(row.first);
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

template <class Each>
class StateOut {
public:
    std::vector<std::uint8_t> bytes;

    void number(std::uint64_t v) {
        for (; v >= 0x80; v >>= 7) bytes.push_back(std::uint8_t(v | 0x80));
        bytes.push_back(std::uint8_t(v));
    }

    template <class T>
    void value(const T& v) {
        if constexpr (std::is_enum_v<T>) value(std::underlying_type_t<T>(v));
        else if constexpr (std::is_floating_point_v<T>) {
            Bits<T> n{};
            std::memcpy(&n, &v, sizeof n);
            number(n);
        }
        else if constexpr (std::is_integral_v<T> && std::is_signed_v<T>) number((std::uint64_t(v) << 1) ^ std::uint64_t(std::int64_t(v) >> 63));
        else if constexpr (std::is_integral_v<T>) number(std::uint64_t(v));
        else Each::each(*this, v, static_cast<const T*>(nullptr));
    }
    void value(const Fixed& v) { value(v.raw()); }
    template <class R, class... A>
    void value(const std::function<R(A...)>&) {}
    void value(const std::string& v) {
        number(v.size());
        bytes.insert(bytes.end(), v.begin(), v.end());
    }
    template <class A, class B>
    void value(const std::pair<A, B>& v) {
        value(v.first);
        value(v.second);
    }
    template <class T, std::size_t N>
    void value(const T (&v)[N]) {
        for (const T& x : v) value(x);
    }
    template <class T, std::size_t N>
    void value(const std::array<T, N>& v) {
        for (const T& x : v) value(x);
    }
    template <class T>
    void value(const std::vector<T>& v) {
        number(v.size());
        if constexpr (kInRuns<T>) {
            for (std::size_t i = 0, n = 0; i < v.size(); i += n) {
                for (n = 1; i + n < v.size() && v[i + n] == v[i]; ++n) {}
                number(n);
                number(v[i]);
            }
        } else {
            for (const T& x : v) value(x);
        }
    }
    template <class T>
    void value(const std::deque<T>& v) {
        number(v.size());
        for (const T& x : v) value(x);
    }
    template <class K, class V, class... R>
    void value(const std::map<K, V, R...>& v) { rows(v); }
    template <class K, class V, class... R>
    void value(const std::unordered_map<K, V, R...>& v) { rows(v); }
    template <class K, class... R>
    void value(const std::set<K, R...>& v) { keys(v); }
    template <class K, class... R>
    void value(const std::unordered_set<K, R...>& v) { keys(v); }

private:
    template <class Map>
    void rows(const Map& v) {
        number(v.size());
        for (const auto& k : sorted_keys(v)) {
            value(k);
            value(v.at(k));
        }
    }
    template <class Set>
    void keys(const Set& v) {
        number(v.size());
        for (const auto& k : sorted_keys(v)) value(k);
    }
};

template <class Each>
class StateIn {
public:
    StateIn(const std::uint8_t* from, const std::uint8_t* to) : at_(from), end_(to) {}
    bool ended() const { return ok_ && at_ == end_; }
    void fail() { ok_ = false; }

    std::uint64_t number() {
        std::uint64_t v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (at_ == end_) break;
            const std::uint8_t b = *at_++;
            v |= std::uint64_t(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
        ok_ = false;
        return 0;
    }

    template <class T>
    void value(T& v) {
        if constexpr (std::is_enum_v<T>) {
            std::underlying_type_t<T> n{};
            value(n);
            v = T(n);
        } else if constexpr (std::is_floating_point_v<T>) {
            Bits<T> n{};
            value(n);
            std::memcpy(&v, &n, sizeof v);
        } else if constexpr (std::is_same_v<T, bool>) {
            v = number() != 0;
        } else if constexpr (std::is_integral_v<T>) {
            const std::uint64_t n = number();
            const std::uint64_t plain = std::is_signed_v<T> ? (n >> 1) ^ (~(n & 1) + 1) : n;
            v = T(plain);
            if (std::uint64_t(v) != plain) ok_ = false;
        } else {
            Each::each(*this, v, static_cast<const T*>(nullptr));
        }
    }
    void plain(std::vector<std::uint8_t>& v) {
        const std::size_t n = count();
        v.assign(at_, at_ + n);
        at_ += n;
    }
    template <class R, class... A>
    void value(std::function<R(A...)>&) {}
    void value(Fixed& v) {
        std::int32_t raw = 0;
        value(raw);
        v = Fixed::from_raw(raw);
    }
    void value(std::string& v) {
        const std::size_t n = count();
        v.assign(at_, at_ + n);
        at_ += n;
    }
    template <class A, class B>
    void value(std::pair<A, B>& v) {
        value(v.first);
        value(v.second);
    }
    template <class T, std::size_t N>
    void value(T (&v)[N]) {
        for (T& x : v) value(x);
    }
    template <class T, std::size_t N>
    void value(std::array<T, N>& v) {
        for (T& x : v) value(x);
    }
    template <class T>
    void value(std::vector<T>& v) {
        v.clear();
        if constexpr (kInRuns<T>) {
            const std::uint64_t whole = number();
            if (whole > kMostInRuns) ok_ = false;
            while (ok_ && v.size() < whole) {
                const std::uint64_t n = number();
                T x{};
                value(x);
                if (n == 0 || n > whole - v.size()) ok_ = false;
                else v.insert(v.end(), std::size_t(n), x);
            }
        } else {
            list(v);
        }
    }
    template <class T>
    void value(std::deque<T>& v) {
        v.clear();
        list(v);
    }
    template <class K, class V, class... R>
    void value(std::map<K, V, R...>& v) { rows(v); }
    template <class K, class V, class... R>
    void value(std::unordered_map<K, V, R...>& v) { rows(v); }
    template <class K, class... R>
    void value(std::set<K, R...>& v) { keys(v); }
    template <class K, class... R>
    void value(std::unordered_set<K, R...>& v) { keys(v); }

private:
    std::size_t count() {
        const std::uint64_t n = number();
        if (n > std::uint64_t(end_ - at_)) ok_ = false;
        return ok_ ? std::size_t(n) : 0;
    }
    template <class List>
    void list(List& v) {
        for (std::size_t n = count(); n > 0 && ok_; --n) value(v.emplace_back());
    }
    template <class Map>
    void rows(Map& v) {
        v.clear();
        for (std::size_t n = count(); n > 0 && ok_; --n) {
            typename Map::key_type k{};
            value(k);
            value(v[k]);
        }
    }
    template <class Set>
    void keys(Set& v) {
        v.clear();
        for (std::size_t n = count(); n > 0 && ok_; --n) {
            typename Set::key_type k{};
            value(k);
            v.insert(std::move(k));
        }
    }

    const std::uint8_t* at_;
    const std::uint8_t* end_;
    bool ok_ = true;
};

inline void put_sum(std::vector<std::uint8_t>& bytes) {
    const std::uint64_t sum = sum_of(bytes.data(), bytes.size());
    for (int i = 0; i < 8; ++i) bytes.push_back(std::uint8_t(sum >> (8 * i)));
}

inline bool sum_good(const std::uint8_t* bytes, std::size_t size) {
    if (size < 8) return false;
    std::uint64_t sum = 0;
    for (int i = 0; i < 8; ++i) sum |= std::uint64_t(bytes[size - 8 + std::size_t(i)]) << (8 * i);
    return sum == sum_of(bytes, size - 8);
}

}
