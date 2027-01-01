#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "omc/campaign/per_player.hpp"
#include "omc/script/state.hpp"
#include "omc/core/fixed.hpp"

namespace omc::campaign {

struct StateIo {
    static void put(script::StateWriter& w, bool v) { w.flag(v); }
    static void put(script::StateWriter& w, std::uint8_t v) { w.u8(v); }
    static void put(script::StateWriter& w, std::int32_t v) { w.i32(v); }
    static void put(script::StateWriter& w, std::uint32_t v) { w.u32(v); }
    static void put(script::StateWriter& w, std::int64_t v) { w.i64(v); }
    static void put(script::StateWriter& w, std::uint64_t v) { w.u64(v); }
    static void put(script::StateWriter& w, sim::Fixed v) { w.i32(v.raw()); }
    static void put(script::StateWriter& w, const std::string& v) { w.text(v); }
    template <typename T>
    static void put(script::StateWriter& w, const std::vector<T>& v) {
        w.count(v.size());
        for (const T& one : v) put(w, one);
    }
    template <typename K, typename T>
    static void put(script::StateWriter& w, const std::map<K, T>& v) {
        w.count(v.size());
        for (const auto& [key, one] : v) {
            put(w, key);
            put(w, one);
        }
    }
    template <typename T>
    static void put(script::StateWriter& w, const PerPlayer<T>& v) {
        put(w, v.base());
        w.count(v.own().size());
        for (const auto& [player, own] : v.own()) {
            w.u8(std::uint8_t(player));
            put(w, own);
        }
    }
    template <typename T, std::enable_if_t<std::is_enum_v<T>, int> = 0>
    static void put(script::StateWriter& w, T v) {
        w.u8(std::uint8_t(v));
    }
    template <typename T, std::enable_if_t<std::is_class_v<T>, int> = 0>
    static void put(script::StateWriter& w, const T& v) {
        std::apply([&w](const auto&... f) { (put(w, f), ...); }, state_fields(v));
    }

    static void get(script::StateReader& r, bool& v) { v = r.flag(); }
    static void get(script::StateReader& r, std::uint8_t& v) { v = r.u8(); }
    static void get(script::StateReader& r, std::int32_t& v) { v = r.i32(); }
    static void get(script::StateReader& r, std::uint32_t& v) { v = r.u32(); }
    static void get(script::StateReader& r, std::int64_t& v) { v = r.i64(); }
    static void get(script::StateReader& r, std::uint64_t& v) { v = r.u64(); }
    static void get(script::StateReader& r, sim::Fixed& v) { v = sim::Fixed::from_raw(r.i32()); }
    static void get(script::StateReader& r, std::string& v) { v = r.text(); }
    template <typename T>
    static void get(script::StateReader& r, std::vector<T>& v) {
        const std::size_t n = r.count(1);
        v.clear();
        for (std::size_t i = 0; i < n && r.ok(); ++i) get(r, v.emplace_back());
    }
    template <typename K, typename T>
    static void get(script::StateReader& r, std::map<K, T>& v) {
        const std::size_t n = r.count(1);
        v.clear();
        for (std::size_t i = 0; i < n && r.ok(); ++i) {
            K key{};
            get(r, key);
            T one{};
            get(r, one);
            if (!v.emplace(key, std::move(one)).second) r.reject();
        }
    }
    template <typename T>
    static void get(script::StateReader& r, PerPlayer<T>& v) {
        get(r, v.base());
        const std::size_t n = r.count(1);
        v.own().clear();
        for (std::size_t i = 0; i < n && r.ok(); ++i) {
            const int player = r.u8();
            T own{};
            get(r, own);
            if (player >= kPlayers || !v.own().emplace(player, std::move(own)).second) r.reject();
        }
    }
    template <typename T, std::enable_if_t<std::is_enum_v<T>, int> = 0>
    static void get(script::StateReader& r, T& v) {
        const int n = r.u8();
        if (n > state_most(v)) return r.reject();
        v = T(n);
    }
    template <typename T, std::enable_if_t<std::is_class_v<T>, int> = 0>
    static void get(script::StateReader& r, T& v) {
        std::apply([&r](auto&... f) { (get(r, f), ...); }, state_fields(v));
    }
};

}
