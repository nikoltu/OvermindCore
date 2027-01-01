#include "ability_internal.hpp"

#include <cstdlib>
#include <functional>

#include "omc/core/env_once.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_layers.hpp"
#include "omc/data/economy.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::app {

std::uint32_t rare_attr_bit(const std::string& name) {
    if (OMC_ENV_ONCE("OMC_RARE_ATTRIBUTE_OLD")) return 0;
    if (name == "Heroic") return sim::kAttrHeroic;
    if (name == "Robotic") return sim::kAttrRobotic;
    if (name == "Hover") return sim::kAttrHover;
    return 0;
}

std::uint32_t filter_attr_bit(const std::string& tok) {
    if (tok == "Light") return sim::kAttrLight;
    if (tok == "Armored") return sim::kAttrArmored;
    if (tok == "Biological") return sim::kAttrBiological;
    if (tok == "Mechanical") return sim::kAttrMechanical;
    if (tok == "Massive") return sim::kAttrMassive;
    if (tok == "Psionic") return sim::kAttrPsionic;
    if (tok == "Structure") return sim::kAttrStructure;
    return rare_attr_bit(tok);
}

void buff_attr_bonus(const data::Catalog::BehaviorBuff& bb, std::uint32_t& attr, Fixed& amount) {
    static const bool off = std::getenv("OMC_NO_BUFF_ATTR_BONUS") != nullptr;
    if (off) return;
    for (const auto& [tok, v] : bb.damage_attr_bonus) {
        const std::uint32_t bit = filter_attr_bit(tok);
        if (bit == 0 || v == 0.0) continue;
        attr = bit;
        amount = Fixed::from_double(v);
        return;
    }
}

void parse_ability_filters(const data::Catalog& cat, const std::string& abil_id,
                           AbilityBuild& b) {
    std::string filters;
    for (const core::XmlNode& c : cat.resolved("CAbil", abil_id))
        if (c.name == "TargetFilters")
            if (const std::string* v = c.attr("value"); v && !v->empty()) filters = *v;
    if (filters.empty()) return;
    const std::size_t semi = filters.find(';');
    const std::string req = filters.substr(0, semi);
    const std::string exc = semi == std::string::npos ? "" : filters.substr(semi + 1);
    auto each = [](const std::string& list, const std::function<void(const std::string&)>& fn) {
        std::size_t s = 0;
        while (s <= list.size()) {
            std::size_t c = list.find(',', s);
            if (c == std::string::npos) c = list.size();
            if (c > s) fn(list.substr(s, c - s));
            s = c + 1;
        }
    };
    each(req, [&](const std::string& t) {
        if (t == "HasEnergy") b.require_energy = true;
        else if (t == "CanHaveEnergy") b.require_energy_pool = std::getenv("OMC_NO_CAN_HAVE_ENERGY") == nullptr;
        else if (t == "Ground") b.requires_ground = true;
        else if (t == "Air") b.requires_air = std::getenv("OMC_BLIND_EFFECTS_OLD") == nullptr;
        else b.req_attr_mask |= filter_attr_bit(t);
    });
    each(exc, [&](const std::string& t) { b.exc_attr_mask |= filter_attr_bit(t); });
}

Fixed cabil_energy(const data::Catalog& cat, const std::string& id) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != "Cost") continue;
        std::string v = c.attr_or("Energy", "");
        if (v.empty())
            for (const core::XmlNode& g : c.children)
                if (g.name == "Vital" && g.attr_or("index", "") == "Energy")
                    v = g.attr_or("value", "");
        if (!v.empty()) result = Fixed::parse(v);
    }
    return result;
}

Fixed cabil_life(const data::Catalog& cat, const std::string& id) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& g : c.children)
            if (g.name == "Vital" && g.attr_or("index", "") == "Life") {
                const std::string v = g.attr_or("value", "");
                if (!v.empty()) result = Fixed::parse(v);
            }
    }
    return result;
}

Fixed ability_life_cost(const data::Catalog& cat, const std::string& abil_id) { return cabil_life(cat, abil_id); }

Fixed cabil_cooldown(const data::Catalog& cat, const std::string& id) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& cd : c.children) {
            if (cd.name != "Cooldown") continue;
            std::string v = cd.attr_or("TimeUse", "");
            if (v.empty())
                for (const core::XmlNode& t : cd.children)
                    if (t.name == "TimeUse") v = t.attr_or("value", "");
            if (!v.empty()) result = Fixed::parse(v);
        }
    }
    return result;
}

static std::string cabil_cooldown_link(const data::Catalog& cat, const std::string& id) {
    std::string link;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& cd : c.children) {
            if (cd.name != "Cooldown") continue;
            link = cd.attr_or("Link", link);
            for (const core::XmlNode& f : cd.children)
                if (f.name == "Link") link = f.attr_or("value", link);
        }
    }
    if (link.empty()) return id;
    return link.rfind("Abil/", 0) == 0 ? link.substr(5) : link;
}

Fixed ability_energy_cost(const data::Catalog& cat, const std::string& abil_id) {
    return cabil_energy(cat, abil_id);
}
std::uint32_t ability_clock(const data::Catalog& cat, const std::string& abil_id) {
    static const bool kOld = std::getenv("OMC_CLOCK_BY_NAME_OLD") != nullptr;
    return kOld ? 0 : behavior_id_hash(cabil_cooldown_link(cat, abil_id));
}
Fixed ability_cooldown_sec(const data::Catalog& cat, const std::string& abil_id) {
    return cabil_cooldown(cat, abil_id);
}

std::uint8_t ability_target_excluded_rel(const data::Catalog& cat, const std::string& abil_id, bool& authored) {
    return target_filter_excluded_rel(cat, abil_id, authored);
}

static std::string first_effect_aim(const data::Catalog& cat, const std::string& root) {
    const std::string kind = cat.effect_subclass(root);
    if (kind == "Teleport" && effect_cap_value(cat, root, "TargetLocation") == "TargetUnit" && !OMC_ENV_ONCE("OMC_TELEPORT_UNIT_AIM_OLD")) return "Unit";
    if (kind != "EnumArea" && kind != "CreatePersistent") return {};
    const std::string at = effect_cap_value(cat, root, kind == "EnumArea" ? "ImpactLocation" : "WhichLocation");
    if (at == "TargetPoint") return "Point";
    if (at == "TargetUnit") return "Unit";
    if (at == "TargetUnitOrPoint") return "UnitOrPoint";
    return !at.empty() ? std::string() : kind == "EnumArea" ? "UnitOrPoint" : "Point";
}

AbilTargetMode ability_target_mode(const data::Catalog& cat, const std::string& abil_id) {
    if (const auto* e = cat.find("CAbil", abil_id); e && (e->tag == "CAbilEffectInstant" || (e->tag == "CAbilSpecialize" && !std::getenv("OMC_MINE_RESTOCK_OLD"))))
        return AbilTargetMode::Instant;
    static const bool kTargetModeOld = std::getenv("OMC_ABIL_TARGET_MODE_OLD") != nullptr;
    if (!kTargetModeOld) {
        const auto* tagged = cat.find("CAbil", abil_id);
        if (tagged && tagged->tag == "CAbilRedirectInstant") return AbilTargetMode::Instant;
        if (tagged && tagged->tag == "CAbilEffectTarget") {
            static const bool kBlindModeOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
            const std::string root = cat.cabil_effect_link(abil_id);
            if (!kBlindModeOld && cat.effect_subclass(root).empty()) return AbilTargetMode::Instant;
            std::string loc = cat.scalar("CEffect", root, "TargetLocationType").value_or("");
            static const bool kEitherOld = std::getenv("OMC_UNIT_OR_POINT_OLD") != nullptr;
            const std::string aim = kEitherOld || !loc.empty() ? std::string() : first_effect_aim(cat, root);
            if (!kBlindModeOld && loc.empty() && aim.empty() && cat.effect_subclass(root) == "CreatePersistent")
                loc = cat.scalar("CEffect", cat.scalar("CEffect", root, "PeriodicEffectArray").value_or(""), "TargetLocationType").value_or("");
            if (!kBlindModeOld && loc.empty() && !cat.scalar("CAbil", abil_id, "CursorEffect").value_or("").empty())
                for (const core::XmlNode& f : cat.resolved("CEffect", root))
                    if (f.name == "ValidatorArray")
                        if (const auto* ve = cat.find("CValidator", f.attr_or("value", "")); ve && ve->tag == "CValidatorUnitType")
                            return AbilTargetMode::Unit;
            if (loc.empty()) loc = aim;
            if (loc == "UnitOrPoint" && !kEitherOld) return AbilTargetMode::UnitOrPoint;
            if (loc == "Point" || loc == "UnitOrPoint") return AbilTargetMode::Point;
            if (loc == "Unit") return AbilTargetMode::Unit;
            if (!cat.scalar("CAbil", abil_id, "CursorEffect").value_or("").empty()) return AbilTargetMode::Point;
        }
    }
    auto b = make_ability(cat, abil_id);
    if (!b) return AbilTargetMode::Unit;
    const bool has_tree =
        !b->tree.empty() && b->tree_root >= 0 && b->tree_root < std::int32_t(b->tree.size());
    const sim::EffectKind kind = has_tree ? b->tree[b->tree_root].kind : b->def.kind;
    if (has_tree && kind == sim::EffectKind::LaunchMissile) {
        const std::uint8_t loc = b->tree[b->tree_root].missile_impact_loc;
        return (loc == 1 || loc == 3) ? AbilTargetMode::Point : AbilTargetMode::Unit;
    }
    if (has_tree && b->from_effect_tree && kind == sim::EffectKind::CreatePersistent) {
        const sim::EffectNode& rn = b->tree[b->tree_root];
        return (rn.persist_follow_target || rn.persist_follow_source) ? AbilTargetMode::Unit : AbilTargetMode::Point;
    }
    switch (kind) {
        case sim::EffectKind::CreatePersistent:
        case sim::EffectKind::EnumArea:
        case sim::EffectKind::CreateUnit:
        case sim::EffectKind::Teleport:
        case sim::EffectKind::Reveal:
        case sim::EffectKind::PhaseShift:
            return AbilTargetMode::Point;
        default:
            return AbilTargetMode::Unit;
    }
}

static Fixed cabil_cast_phase(const data::Catalog& cat, const std::string& id, const char* field) {
    Fixed result;
    for (const core::XmlNode& c : cat.resolved("CAbil", id)) {
        if (c.name != field) continue;
        if (const std::string* ix = c.attr("index"); ix && *ix != "0") continue;
        if (const std::string* v = c.attr("value"); v && !v->empty()) result = Fixed::parse(*v);
    }
    return result;
}

bool set_launches_missile(const data::Catalog& cat, const std::string& eff, int depth) {
    if (depth > 8 || eff.empty()) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "LaunchMissile") return true;
    if (sub == "CreatePersistent") {
        for (const char* fld : {"InitialEffect", "ExpireEffect", "FinalEffect", "PeriodicEffect"})
            if (set_launches_missile(cat, cat.scalar("CEffect", eff, fld).value_or(""), depth + 1))
                return true;
        return false;
    }
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (set_launches_missile(cat, c, depth + 1)) return true;
        return false;
    }
    if (sub == "Switch") {
        for (const core::XmlNode& node : cat.resolved("CEffect", eff))
            if (node.name == "CaseArray")
                if (const std::string* e = node.attr("Effect"); e && set_launches_missile(cat, *e, depth + 1)) return true;
        return set_launches_missile(cat, cat.scalar("CEffect", eff, "CaseDefault").value_or(""), depth + 1);
    }
    return false;
}

bool set_channels(const data::Catalog& cat, const std::string& eff, int depth) {
    if (depth > 8 || eff.empty()) return false;
    const std::string sub = cat.effect_subclass(eff);
    if (sub == "CreatePersistent")
        return cat.effect_flag_set(eff, "Channeled") && !cat.scalar("CEffect", eff, "ExpireEffect").value_or("").empty();
    if (sub == "Set") {
        for (const std::string& c : cat.effect_set_children(eff))
            if (set_channels(cat, c, depth + 1)) return true;
        return false;
    }
    if (sub == "Switch") {
        for (const core::XmlNode& node : cat.resolved("CEffect", eff))
            if (node.name == "CaseArray")
                if (const std::string* e = node.attr("Effect"); e && set_channels(cat, *e, depth + 1)) return true;
        return set_channels(cat, cat.scalar("CEffect", eff, "CaseDefault").value_or(""), depth + 1);
    }
    return false;
}

static bool cabil_flag(const data::Catalog& cat, const std::string& id, const std::string& flag) {
    int own = -1;
    auto scan = [&](const auto& nodes) {
        for (const core::XmlNode& n : nodes)
            if ((n.name == "Flags" || n.name == "FlagArray") && n.attr_or("index", "") == flag)
                own = n.attr_or("value", "") == "1";
    };
    scan(cat.resolved("CAbil", id));
    if (own < 0)
        if (const data::Catalog::Entry* e = cat.find("CAbil", id)) {
            if (const std::vector<core::XmlNode>* d = cat.tag_default_indexed_nodes(e->tag)) scan(*d);
            if (own < 0 && e->tag.rfind("CAbilEffect", 0) == 0)
                if (const std::vector<core::XmlNode>* d = cat.tag_default_indexed_nodes("CAbilEffect")) scan(*d);
        }
    return own == 1;
}

void bind_cast_times(const data::Catalog& cat, const std::string& abil_id, AbilityBuild& b) {
    b.def.transient = cabil_flag(cat, abil_id, "Transient");
    static const bool kPreferredOld = std::getenv("OMC_TRANSIENT_PREFERRED_OLD") != nullptr;
    b.def.transient_preferred = !kPreferredOld && cabil_flag(cat, abil_id, "TransientPreferred");
    b.def.defer_cooldown = cabil_flag(cat, abil_id, "DeferCooldown");
    b.cast_intro_time = cabil_cast_phase(cat, abil_id, "CastIntroTime");
    b.cast_finish_time = cabil_cast_phase(cat, abil_id, "FinishTime");
    b.cast_outro_time = cabil_cast_phase(cat, abil_id, "CastOutroTime");
    b.def.prep_time = cabil_cast_phase(cat, abil_id, "PrepTime");
    b.def.cast_intro = b.cast_intro_time;
    b.def.cast_outro = b.cast_outro_time;
    b.def.cast_finish = b.cast_finish_time;
    b.def.cooldown = b.cooldown;
    b.def.abil_tag = behavior_id_hash(abil_id);
    if (!OMC_ENV_ONCE("OMC_COOLDOWN_LINK_OLD")) b.def.cooldown_tag = behavior_id_hash(cabil_cooldown_link(cat, abil_id));
    if (auto rs = cat.scalar("CAbil", abil_id, "RangeSlop"); rs && !rs->empty()) b.def.range_slop = Fixed::parse(*rs);
    else b.def.range_slop = Fixed::from_int(1);
    static const bool kCastArcOld = std::getenv("OMC_CAST_ARC_OLD") != nullptr;
    if (const data::Catalog::Entry* e = cat.find("CAbil", abil_id);
        !kCastArcOld && e && e->tag.rfind("CAbilEffectTarget", 0) == 0) {
        Fixed arc, slop;
        if (auto a = cat.scalar("CAbil", abil_id, "Arc"); a && !a->empty()) arc = Fixed::parse(*a);
        if (auto s = cat.scalar("CAbil", abil_id, "ArcSlop"); s && !s->empty()) slop = Fixed::parse(*s);
        else if (auto d = cat.tag_default_scalar("CAbilEffect", "ArcSlop"); d && !d->empty()) slop = Fixed::parse(*d);
        if (arc < Fixed::from_int(360)) b.def.face_arc = arc + slop;
    }
    b.def.uninterruptible = 0;
    b.def.cancel_effect_prep = sim::kNoEffect;
    for (const core::XmlNode& c : cat.resolved("CAbil", abil_id)) {
        if (c.name == "UninterruptibleArray") {
            const std::string ix = c.attr_or("index", "");
            const std::uint8_t bit = ix == "Prep" ? 1 : ix == "Cast" ? 2 : ix == "Channel" ? 4 : ix == "Finish" ? 8 : 0;
            if (c.attr_or("value", "1") != "0") b.def.uninterruptible |= bit;
            else b.def.uninterruptible &= std::uint8_t(~bit);
        } else if (c.name == "CancelEffect" && c.attr_or("index", "") == "Prep") {
            const std::string id = c.attr_or("value", "");
            if (!id.empty() && b.tree_root >= 0) b.def.cancel_effect_prep = build_effect_rec(cat, TreeBuild{}, id, b, 1);
        }
    }
}

std::uint8_t target_filter_excluded_rel(const data::Catalog& cat, const std::string& abil_id, bool& authored) {
    std::string filters;
    for (const core::XmlNode& c : cat.resolved("CAbil", abil_id))
        if (c.name == "TargetFilters")
            if (const std::string* v = c.attr("value"); v && !v->empty()) filters = *v;
    authored = !filters.empty();
    const std::size_t semi = filters.find(';');
    if (semi == std::string::npos) return 0;
    const std::string exc = "," + filters.substr(semi + 1) + ",";
    auto has = [&](const char* tok) { return exc.find(std::string(",") + tok + ",") != std::string::npos; };
    std::uint8_t m = 0;
    if (has("Self")) m |= sim::kAffilSelf;
    if (has("Player")) m |= sim::kAffilPlayer;
    if (has("Ally")) m |= sim::kAffilAlly;
    if (has("Enemy")) m |= sim::kAffilEnemy;
    if (has("Neutral")) m |= sim::kAffilNeutral;
    return m;
}

static AutoCastFilter read_unit_filter(const std::string& s) {
    AutoCastFilter f;
    const std::size_t semi = s.find(';');
    const std::string req = s.substr(0, semi), exc = semi == std::string::npos ? "" : s.substr(semi + 1);
    auto each = [](const std::string& list, auto&& fn) {
        std::size_t b = 0;
        while (b < list.size()) {
            std::size_t c = list.find(',', b);
            if (c == std::string::npos) c = list.size();
            if (c > b) fn(list.substr(b, c - b));
            b = c + 1;
        }
    };
    each(req, [&](const std::string& t) {
        if (t == "Visible") f.visible = true;
        else if (t == "Ground") f.req_plane |= 1;
        else if (t == "Air") f.req_plane |= 2;
        else if (t == "Destructible") f.req_destructible = !OMC_ENV_ONCE("OMC_DESTRUCTIBLE_TARGET_OLD");
        else f.req_attr |= filter_attr_bit(t);
    });
    each(exc, [&](const std::string& t) {
        if (t == "UnderConstruction") f.exc_constructing = true;
        else if (t == "Invulnerable") f.exc_invulnerable = true;
        else if (t == "Ground") f.exc_plane |= 1;
        else if (t == "Air") f.exc_plane |= 2;
        else f.exc_attr |= filter_attr_bit(t);
    });
    return f;
}

bool weapon_reaches_shielded(const data::Catalog& cat, const std::string& weapon) {
    static const bool kOld = std::getenv("OMC_TYPE_SHIELD_WEAPON_OLD") != nullptr;
    const std::string filters = cat.scalar("CWeapon", weapon, "TargetFilters").value_or("");
    return !kOld && !filters.empty() && !read_unit_filter(filters).exc_invulnerable;
}

AutoCastFilter parse_autocast_filter(const data::Catalog& cat, const std::string& abil_id) {
    return read_unit_filter(cat.scalar("CAbil", abil_id, "AutoCastFilters").value_or(""));
}

AutoCastFilter parse_target_filter(const data::Catalog& cat, const std::string& abil_id) {
    if (OMC_ENV_ONCE("OMC_TARGET_FILTER_OLD")) return {};
    AutoCastFilter f = read_unit_filter(cat.scalar("CAbil", abil_id, "TargetFilters").value_or(""));
    f.visible = false;
    f.req_attr = f.exc_attr = 0;
    return f;
}

bool autocast_reaches_allies(const data::Catalog& cat, const std::string& abil_id) {
    const auto lets_in = [](const std::string& filters) {
        const std::size_t semi = filters.find(';');
        const std::string need = "," + filters.substr(0, semi) + ",";
        const std::string bar = semi == std::string::npos ? std::string() : "," + filters.substr(semi + 1) + ",";
        const auto needs = [&](const char* word) { return need.find(word) != std::string::npos; };
        if (bar.find(",Ally,") != std::string::npos) return false;
        return needs(",Ally,") || !(needs(",Self,") || needs(",Player,") || needs(",Enemy,") || needs(",Neutral,"));
    };
    const std::string by_itself = cat.scalar("CAbil", abil_id, "AutoCastFilters").value_or("");
    return !by_itself.empty() && lets_in(by_itself) && lets_in(cat.scalar("CAbil", abil_id, "TargetFilters").value_or(""));
}

}
