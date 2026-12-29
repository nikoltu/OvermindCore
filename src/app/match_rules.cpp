#include "omc/app/match_rules.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

ClientAction PlayerRules::leave_action() {
    ClientAction a;
    a.kind = ActionKind::PlayerRule;
    a.page = std::int32_t(PlayerRule::Leave);
    return a;
}

ClientAction PlayerRules::share_control_action(std::int32_t with, bool on) {
    ClientAction a;
    a.kind = ActionKind::PlayerRule;
    a.page = std::int32_t(PlayerRule::ShareControl);
    a.target = std::uint32_t(with);
    a.flags = on ? 1 : 0;
    return a;
}

bool PlayerRules::apply(sim::World& w, std::int32_t player, const ClientAction& a) {
    if (!known(player) || left(player) || a.kind != ActionKind::PlayerRule || !a.units.empty()) return false;
    if (a.page == std::int32_t(PlayerRule::Leave)) {
        left_ |= 1u << player;
        w.player(player).defeated = true;
        return true;
    }
    if (a.page == std::int32_t(PlayerRule::ShareControl)) {
        if (a.target >= std::uint32_t(kPlayers)) return false;
        const std::int32_t with = std::int32_t(a.target);
        const bool on = (a.flags & 1) != 0;
        if (with == player || shares_control(player, with) == on) return false;
        if (on && !w.are_allied(player, with)) return false;
        shared_[std::size_t(player)] ^= 1u << with;
        return true;
    }
    return false;
}

bool PlayerRules::controls(const sim::World& w, std::int32_t player, std::int32_t owner) const {
    if (player < 0 || owner < 0 || left(player)) return false;
    if (player == owner) return true;
    return (left(owner) || shares_control(owner, player)) && w.are_allied(owner, player);
}

std::uint64_t PlayerRules::mix_into(const sim::World& w, std::uint64_t h) const {
    auto mix = [](std::uint64_t s, std::uint64_t v) { return s ^ (v + 0x9E3779B97F4A7C15ull + (s << 6) + (s >> 2)); };
    std::uint32_t defeated = 0;
    for (std::int32_t p = 0; p < kPlayers; ++p)
        if (w.player(p).defeated) defeated |= 1u << p;
    if (defeated) h = mix(mix(h, 0xDEFEu), defeated);
    if (left_) h = mix(mix(h, 0x1EF7u), left_);
    for (std::int32_t p = 0; p < kPlayers; ++p)
        if (shared_[std::size_t(p)]) h = mix(mix(h, 0x5A7Eu + std::uint32_t(p)), shared_[std::size_t(p)]);
    return h;
}

}
