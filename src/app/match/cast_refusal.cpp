#include "omc/app/cast_refusal.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/rules/ability.hpp"

namespace omc::app {

namespace {

using sim::CmdError;

struct Words {
    std::vector<std::string> need, bar;
};

Words filter_words(const std::string& text) {
    Words out;
    const std::size_t half = text.find(';');
    for (std::size_t from = 0; from < text.size();) {
        const std::size_t end = std::min(text.find_first_of(",;", from), text.size());
        if (end > from) (from > half ? out.bar : out.need).push_back(text.substr(from, end - from));
        from = end + 1;
    }
    return out;
}

struct Trait {
    const char* word;
    std::uint32_t attribute;
    CmdError must, cant;
};

constexpr Trait kTraits[] = {
    {"Structure", sim::kAttrStructure, CmdError::MustTargetStructures, CmdError::CantTargetStructures},
    {"Light", sim::kAttrLight, CmdError::MustTargetLightUnits, CmdError::CantTargetLightUnits},
    {"Armored", sim::kAttrArmored, CmdError::MustTargetArmoredUnits, CmdError::CantTargetArmoredUnits},
    {"Biological", sim::kAttrBiological, CmdError::MustTargetBiologicalUnits, CmdError::CantTargetBiologicalUnits},
    {"Mechanical", sim::kAttrMechanical, CmdError::MustTargetMechanicalUnits, CmdError::CantTargetMechanicalUnits},
    {"Robotic", sim::kAttrRobotic, CmdError::MustTargetRoboticUnits, CmdError::CantTargetRoboticUnits},
    {"Psionic", sim::kAttrPsionic, CmdError::MustTargetPsionicUnits, CmdError::CantTargetPsionicUnits},
    {"Massive", sim::kAttrMassive, CmdError::MustTargetMassiveUnits, CmdError::CantTargetMassiveUnits},
    {"Heroic", sim::kAttrHeroic, CmdError::MustTargetHeroicUnits, CmdError::CantTargetHeroicUnits},
};

CmdError relation_refusal(const sim::World& world, const sim::Unit& caster, const sim::Unit& t, const std::string& word) {
    if (t.id == caster.id) return word == "Self" ? CmdError::CantTargetThatUnit : CmdError::None;
    if (sim::World::is_neutral(t.player)) return word == "Neutral" ? CmdError::CantTargetNeutralUnits : CmdError::None;
    if (t.player == caster.player) return word == "Player" ? CmdError::CantTargetYourOwnUnits : CmdError::None;
    if (world.are_allied(t.player, caster.player)) return word == "Ally" ? CmdError::CantTargetFriendlyUnits : CmdError::None;
    return word == "Enemy" ? CmdError::CantTargetEnemyUnits : CmdError::None;
}

CmdError target_refusal(const sim::World& world, const sim::Unit& caster, const sim::Unit& t, const Words& words) {
    const auto needs = [&](const char* w) { return std::find(words.need.begin(), words.need.end(), w) != words.need.end(); };
    if (world.hidden_from(caster.player, t) || !world.visible_to(caster.player, t)) return CmdError::MustTargetVisibleUnit;
    static const bool kOld = std::getenv("OMC_NO_TARGET_WORD_OLD") != nullptr;
    if (!kOld && t.no_target()) return CmdError::CantTargetThatUnit;
    for (const std::string& w : words.bar) {
        if (const CmdError e = relation_refusal(world, caster, t, w); e != CmdError::None) return e;
        if (w == "Ground" && !t.flying) return CmdError::CantTargetGroundUnits;
        if (w == "Air" && t.flying) return CmdError::CantTargetAirUnits;
        if (w == "Invulnerable" && world.is_invulnerable(t)) return CmdError::CantTargetInvulnerableUnits;
        if (w == "UnderConstruction" && t.constructing) return CmdError::CantTargetUnderConstructionUnits;
        for (const Trait& k : kTraits)
            if (w == k.word && (t.attributes & k.attribute)) return k.cant;
    }
    if (needs("Ground") && !needs("Air") && t.flying) return CmdError::MustTargetGroundUnits;
    if (needs("Air") && !needs("Ground") && !t.flying) return CmdError::MustTargetAirUnits;
    for (const Trait& k : kTraits)
        if (needs(k.word) && !(t.attributes & k.attribute)) return k.must;
    return CmdError::None;
}

CmdError reach_refusal(const data::Catalog& cat, const sim::Unit& caster, const std::string& abil, sim::Fixed x, sim::Fixed y, sim::Fixed radius) {
    if (caster.speed.raw() > 0 || (caster.flying && caster.speed_air.raw() > 0)) return CmdError::None;
    const std::string range = cat.scalar("CAbil", abil, "Range").value_or("");
    if (range.empty()) return CmdError::None;
    const sim::Fixed dx = x - caster.x, dy = y - caster.y, reach = sim::Fixed::parse(range) + caster.radius + radius;
    return dx * dx + dy * dy > reach * reach ? CmdError::TargetIsOutOfRange : CmdError::None;
}

}

sim::CmdError cast_refusal(const sim::World& world, const data::Catalog& cat, int player, const std::vector<std::uint32_t>& units,
                           const std::string& abil, const CastAim& aim) {
    const Words words = filter_words(cat.scalar("CAbil", abil, "TargetFilters").value_or(""));
    const sim::Fixed life = ability_life_cost(cat, abil);
    const bool aimed = aim.target < world.units().size() && world.units()[aim.target].alive;
    CmdError first = CmdError::None;
    for (const std::uint32_t id : units) {
        if (id >= world.units().size()) continue;
        const sim::Unit& u = world.units()[id];
        if (!u.alive || u.player != player || !cat.unit_carries_ability(u.catalog_id, abil)) continue;
        CmdError why = life.raw() > 0 && u.hp <= life ? CmdError::NotEnoughLife : CmdError::None;
        if (why == CmdError::None && aimed) {
            const sim::Unit& t = world.units()[aim.target];
            why = target_refusal(world, u, t, words);
            if (why == CmdError::None) why = reach_refusal(cat, u, abil, t.x, t.y, t.radius);
        } else if (why == CmdError::None && aim.has_point) {
            why = reach_refusal(cat, u, abil, aim.x, aim.y, {});
        }
        if (why == CmdError::None) return why;
        if (first == CmdError::None) first = why;
    }
    return first;
}

bool report_cast_refusal(sim::World& world, const data::Catalog* cat, int player, const std::vector<std::uint32_t>& units,
                         const std::string& abil, const CastAim& aim) {
    static const bool kOld = std::getenv("OMC_CAST_REFUSAL_OLD") != nullptr;
    if (kOld || !cat || player < 0) return false;
    if (const CmdError why = cast_refusal(world, *cat, player, units, abil, aim); why != CmdError::None) world.report_error(player, why);
    return false;
}

}
