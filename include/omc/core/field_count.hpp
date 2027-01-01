#pragma once

#include <array>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace omc::core {

struct AnyMember {
    template <class T>
    operator T() const;
};

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-braces"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
template <class T, std::size_t... I>
auto takes_members(std::index_sequence<I...>) -> decltype(T{(void(I), AnyMember{})...}, std::true_type{});
#pragma GCC diagnostic pop
template <class T>
std::false_type takes_members(...);

template <class T, std::size_t N = 1>
constexpr std::size_t member_count() {
    if constexpr (decltype(takes_members<T>(std::make_index_sequence<N>{}))::value) return member_count<T, N + 1>();
    else return N - 1;
}

template <class F>
inline constexpr std::size_t kMemberPlaces = 1;
template <class F, std::size_t N>
inline constexpr std::size_t kMemberPlaces<F[N]> = N * kMemberPlaces<F>;

template <class T, std::size_t Apart, class... F>
inline constexpr bool kAllMembers = member_count<T>() == (Apart + ... + kMemberPlaces<std::remove_reference_t<F>>);

template <class T, class Tuple, std::size_t Apart = 0>
struct ListsAll;
template <class T, template <class...> class Tuple, class... F, std::size_t Apart>
struct ListsAll<T, Tuple<F...>, Apart> : std::bool_constant<!std::is_aggregate_v<T> || kAllMembers<T, Apart, F...>> {};

}
