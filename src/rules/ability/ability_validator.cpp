#include "ability_internal.hpp"

#include <cstdlib>
#include <utility>

#include "omc/core/env_once.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_layers.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

WhichUnitRef which_unit(const data::Catalog& cat, const char* family, const std::string& id) {
    WhichUnitRef w;
    const auto& kids = cat.resolved(family, id);
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
        if (it->name != "WhichUnit") continue;
        if (const std::string* v = it->attr("Value")) w.value = *v;
        else if (const std::string* v2 = it->attr("value")) w.value = *v2;
        if (const std::string* e = it->attr("Effect")) w.effect = *e;
        break;
    }
    return w;
}

static std::string validator_field(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                   const char* field, const char* fallback) {
    if (auto v = cat.scalar("CValidator", vid, field)) return *v;
    if (auto d = cat.tag_default_scalar(tag, field); d && !d->empty()) return *d;
    return fallback;
}

static std::optional<sim::VitalGate> parse_vital_validator(const data::Catalog& cat,
                                                           const std::string& vid) {
    if (vid.empty()) return std::nullopt;
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve || ve->tag != "CValidatorUnitCompareVital") return std::nullopt;
    sim::VitalGate g;
    const std::string vital = cat.scalar("CValidator", vid, "Vital").value_or("Life");
    g.vital = vital == "Energy" ? sim::VitalGate::Energy
              : vital == "Shields" ? sim::VitalGate::Shields
                                   : sim::VitalGate::Life;
    const std::string cmp = validator_field(cat, vid, ve->tag, "Compare", "LT");
    g.cmp = cmp == "LE"   ? sim::VitalGate::LE
            : cmp == "GT" ? sim::VitalGate::GT
            : cmp == "GE" ? sim::VitalGate::GE
            : cmp == "EQ" ? sim::VitalGate::EQ
            : cmp == "NE" ? sim::VitalGate::NE
                          : sim::VitalGate::LT;
    g.value = Fixed::parse(cat.scalar("CValidator", vid, "Value").value_or("0"));
    g.fraction = cat.scalar("CValidator", vid, "Type").value_or("") == "Fraction";
    return g;
}

static bool vital_gate_unit_old() { return OMC_ENV_ONCE("OMC_VITAL_GATE_UNIT_OLD"); }

static bool vital_on_target(const data::Catalog& cat, const std::string& vid, bool outer_is_source) {
    if (vital_gate_unit_old()) return true;
    const WhichUnitRef who = which_unit(cat, "CValidator", vid);
    return who.effect.empty() && !who.on_caster(outer_is_source);
}

std::vector<sim::VitalGate> parse_effect_vital_gates(const data::Catalog& cat, const std::string& eff,
                                                     bool outer_is_source) {
    std::vector<sim::VitalGate> gates;
    if (eff.empty()) return gates;
    for (const std::string& vid : cat.array_links("CEffect", eff, "ValidatorArray"))
        if (auto g = parse_vital_validator(cat, vid); g && vital_on_target(cat, vid, outer_is_source)) gates.push_back(*g);
    return gates;
}
static void parse_autocast_validators(const data::Catalog& cat, const std::string& vid, AbilityBuild& b,
                                      int depth = 0) {
    if (vid.empty() || depth > 4) return;
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve) return;
    if (ve->tag == "CValidatorCombine") {
        const bool all = validator_field(cat, vid, ve->tag, "Type", "Or") == "And";
        AbilityBuild one;
        int modelled = 0;
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray")) {
            AbilityBuild& into = all ? b : one;
            const std::size_t g = into.autocast_caster_gates.size(), n = into.autocast_not_behaviors.size();
            parse_autocast_validators(cat, c, into, depth + 1);
            modelled += into.autocast_caster_gates.size() != g || into.autocast_not_behaviors.size() != n;
        }
        if (!all && modelled == 1) {
            b.autocast_caster_gates.insert(b.autocast_caster_gates.end(), one.autocast_caster_gates.begin(),
                                           one.autocast_caster_gates.end());
            b.autocast_not_behaviors.insert(b.autocast_not_behaviors.end(), one.autocast_not_behaviors.begin(),
                                            one.autocast_not_behaviors.end());
        }
        return;
    }
    const bool caster = which_unit(cat, "CValidator", vid).on_caster();
    if (ve->tag == "CValidatorUnitCompareVital" && caster) {
        if (auto g = parse_vital_validator(cat, vid)) b.autocast_caster_gates.push_back(*g);
        return;
    }
    if (ve->tag == "CValidatorUnitCompareBehaviorCount" && caster) {
        const std::string beh = cat.scalar("CValidator", vid, "Behavior").value_or("");
        const std::string cmp = validator_field(cat, vid, ve->tag, "Compare", "EQ");
        const std::string val = validator_field(cat, vid, ve->tag, "Value", "0");
        if (!beh.empty() && cmp == "EQ" && val == "0") b.autocast_not_behaviors.push_back(behavior_id_hash(beh));
    }
}

void parse_ability_validators(const data::Catalog& cat, const std::string& eff,
                              AbilityBuild& b) {
    for (const std::string& vid : cat.array_links("CEffect", eff, "ValidatorArray")) {
        auto g = parse_vital_validator(cat, vid);
        if (!g) continue;
        const WhichUnitRef who = which_unit(cat, "CValidator", vid);
        g->on_caster = !vital_gate_unit_old() && who.effect.empty() && who.on_caster();
        if (vital_gate_unit_old() || who.effect.empty()) b.vital_gates.push_back(*g);
    }
}
void parse_ability_autocast_validators(const data::Catalog& cat, const std::string& abil_id, AbilityBuild& b) {
    for (const std::string& vid : cat.array_links("CAbil", abil_id, "AutoCastValidatorArray"))
        parse_autocast_validators(cat, vid, b);
}

namespace {

static int compare_code(const std::string& cmp) {
    if (cmp == "EQ") return 0;
    if (cmp == "NE") return 1;
    if (cmp == "LT") return 2;
    if (cmp == "LE") return 3;
    if (cmp == "GT") return 4;
    if (cmp == "GE") return 5;
    return -1;
}

static std::string validator_cap(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                 const char* field) {
    const auto& kids = cat.resolved("CValidator", vid);
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
        if (it->name != field) continue;
        if (const std::string* v = it->attr("Value")) return *v;
        if (const std::string* v = it->attr("value")) return *v;
        return {};
    }
    if (auto d = cat.tag_default_scalar(tag, field); d && !d->empty()) return *d;
    return {};
}

static std::uint8_t location_slot(const std::string& where) {
    if (where.rfind("Source", 0) == 0 || where.rfind("Caster", 0) == 0 || where.rfind("Origin", 0) == 0) return 1;
    return 0;
}

static bool unit_is_air_only(const data::Catalog& cat, const std::string& unit_id) {
    bool air = false, ground = false;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id)) {
        if (n.name != "PlaneArray") continue;
        const std::string* idx = n.attr("index");
        if (!idx) continue;
        const std::string v = n.attr_or("value", "1");
        const bool on = !(v.empty() || v == "0");
        if (*idx == "Air") air = on;
        else if (*idx == "Ground") ground = on;
    }
    return air && !ground;
}

}

static bool validate_unit_type(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops,
                               sim::ValidatorOp& op) {
    op.kind = sim::ValidatorOp::UnitType;
    op.unit_type = cat.scalar("CValidator", vid, "Value").value_or("");
    if (op.unit_type.empty()) return false;
    if (cat.scalar("CValidator", vid, "Find").value_or("1") == "0") op.negate = !op.negate;
    static const bool kSelectAliasOld = std::getenv("OMC_VALIDATOR_SELECT_ALIAS_OLD") != nullptr;
    if (!kSelectAliasOld && cat.scalar("CValidator", vid, "Type").value_or("") == "SelectAlias") {
        std::vector<std::string> types{op.unit_type};
        for (const std::string& id : cat.ids("CUnit"))
            if (id != op.unit_type && cat.unit_select_alias(id) == op.unit_type) types.push_back(id);
        if (types.size() > 1) {
            sim::ValidatorOp any;
            any.kind = sim::ValidatorOp::Or;
            any.negate = op.negate;
            any.on_caster = op.on_caster;
            any.on_source = op.on_source;
            for (const std::string& t : types) {
                sim::ValidatorOp k;
                k.kind = sim::ValidatorOp::UnitType;
                k.unit_type = t;
                k.on_caster = op.on_caster;
                k.on_source = op.on_source;
                ops.push_back(std::move(k));
                any.kids.push_back(std::uint16_t(ops.size() - 1));
            }
            op = std::move(any);
        }
    }
    return true;
}

static bool validate_behavior_count(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid,
                                    const std::string& tag, bool inverted, bool strict, sim::ValidatorOp& op) {
    const std::string beh = cat.scalar("CValidator", vid, "Behavior").value_or("");
    const std::string cmp = validator_field(cat, vid, tag, "Compare", "EQ");
    const std::string val = validator_field(cat, vid, tag, "Value", "0");
    const bool none = (cmp == "EQ" && val == "0") || (cmp == "LT" && val == "1") || (cmp == "LE" && val == "0");
    if (beh.empty()) return false;
    if (tb.autocast_validators && none && beh == "PowerUserWarpable") {
        op.kind = sim::ValidatorOp::Filters;
        op.exc_warping = true;
    } else if (none && !strict && inverted == op.negate) {
        op.kind = sim::ValidatorOp::NoBehavior;
        op.behavior = behavior_id_hash(beh);
    } else {
        const int code = compare_code(cmp);
        if (code < 0) return false;
        op.kind = sim::ValidatorOp::BehaviorCount;
        op.behavior = behavior_id_hash(beh);
        op.cmp = std::uint8_t(code);
        op.count_value = std::atoi(val.c_str());
    }
    return true;
}

static bool validate_player_requirement(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                        sim::ValidatorOp& op) {
    const std::string req = cat.scalar("CValidator", vid, "Value").value_or("");
    if (req.empty()) return false;
    static const bool kPlayerReqOld = std::getenv("OMC_PLAYER_REQ_OLD") != nullptr;
    op.kind = sim::ValidatorOp::PlayerRequirement;
    op.requirement = req;
    op.find = cat.scalar("CValidator", vid, "Find").value_or(kPlayerReqOld ? "1" : "0") != "0";
    op.on_caster = true;
    if (!kPlayerReqOld && validator_cap(cat, vid, tag, "WhichPlayer") == "Target") {
        op.on_caster = false;
        op.player_target = true;
    }
    return true;
}

static bool validate_order_queue(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                 sim::ValidatorOp& op) {
    const std::string link = cat.scalar("CValidator", vid, "AbilLink").value_or("");
    const std::string idx = cat.scalar("CValidator", vid, "AbilCmdIndex").value_or("");
    std::string low = link;
    for (char& c : low)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    std::uint16_t mask = 0;
    auto bit = [](sim::OrderType t) { return std::uint16_t(1u << int(t)); };
    if (low == "attack") mask = std::uint16_t(bit(sim::OrderType::Attack) | bit(sim::OrderType::AttackMove));
    else if (low == "move") mask = idx == "2" ? bit(sim::OrderType::HoldPosition) : bit(sim::OrderType::Move);
    else if (low == "patrol") mask = bit(sim::OrderType::Patrol);
    else if (low == "gather" || low == "harvest") mask = bit(sim::OrderType::Gather);
    else if (low == "stop") mask = 0;
    else if (const data::Catalog::Entry* le = cat.find("CAbil", link);
             le && le->tag == "CAbilTransport" && !std::getenv("OMC_LOAD_ORDER_VALIDATOR_OLD"))
        mask = bit(sim::OrderType::Load);
    else return false;
    op.kind = sim::ValidatorOp::OrderQueue;
    op.order_mask = mask;
    op.find = cat.scalar("CValidator", vid, "Find").value_or("1") != "0";
    static const bool kOrderTargetOld = std::getenv("OMC_ORDER_TARGET_OLD") != nullptr;
    if (const std::string tw = validator_cap(cat, vid, tag, "Target");
        !kOrderTargetOld && !tw.empty() && tw != "Unknown") {
        if (mask == 0) return false;
        if (tw == "CasterUnit" || tw == "Caster") op.order_target_which = 1;
        else if (tw == "SourceUnit" || tw == "Source") op.order_target_which = 2;
        else if (tw == "TargetUnit" || tw == "Target") op.order_target_which = 3;
        else return false;
    }
    if (cat.scalar("CValidator", vid, "WhichUnit").value_or("").empty() && which_unit(cat, "CValidator", vid).value.empty())
        op.on_caster = true;
    return true;
}

static bool validate_compare_range(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                   sim::ValidatorOp& op) {
    auto cap = [&](const char* field) -> std::string {
        const auto& kids = cat.resolved("CValidator", vid);
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            if (it->name != field) continue;
            if (const std::string* v = it->attr("Value")) return *v;
            if (const std::string* v = it->attr("value")) return *v;
            return {};
        }
        return {};
    };
    const int code = compare_code(validator_field(cat, vid, tag, "Compare", "LT"));
    const std::string rs = cat.scalar("CValidator", vid, "Range").value_or("");
    if (code < 0 || rs.empty()) return false;
    op.kind = sim::ValidatorOp::CompareRange;
    op.cmp = std::uint8_t(code);
    op.range = sim::Fixed::from_double(std::strtod(rs.c_str(), nullptr));
    op.loc_a_target = cap("WhichLocation").rfind("Target", 0) == 0;
    op.loc_b_target = cap("Value").rfind("Target", 0) == 0;
    op.on_caster = true;
    return true;
}

static bool validate_compare_field(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                   sim::ValidatorOp& op) {
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
    if (code < 0) return false;
    op.kind = sim::ValidatorOp::Compare;
    op.cmp = std::uint8_t(code);
    op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
    if (tag == "CValidatorUnitCompareCargo") {
        op.field = 0;
    } else if (tag == "CValidatorUnitCompareResourceContents") {
        op.field = 1;
    } else if (tag == "CValidatorUnitCompareField") {
        const std::string fld = cat.scalar("CValidator", vid, "Field").value_or("");
        static const bool kRaceFieldOld = std::getenv("OMC_DISGUISE_OLD") != nullptr;
        if (fld == "Height" && !kBlindOld) {
            op.field = 4;
        } else if (fld == "Race" && !kRaceFieldOld) {
            const int rc = sim::race_code_of(validator_field(cat, vid, tag, "Value", ""));
            if (rc < 0 || (code != 0 && code != 1)) return false;
            op.field = 6;
            op.value = sim::Fixed::from_int(rc);
        } else if (fld != "Radius") {
            return false;
        } else {
            op.field = 2;
        }
    } else if (tag == "CValidatorUnitCompareChargeUsed") {
        std::string abil;
        for (const char* field : {"Charge", "ChargeLink", "Ability", "AbilLink"})
            if (abil.empty()) abil = cat.scalar("CValidator", vid, field).value_or("");
        if (abil.rfind("Abil/", 0) == 0) abil.erase(0, 5);
        abil = abil.substr(0, abil.find(','));
        if (abil.empty()) return false;
        op.field = 7;
        op.abil_tag = behavior_id_hash(abil);
    } else {
        const std::string abil = cat.scalar("CValidator", vid, "Ability").value_or("");
        if (abil.empty()) return false;
        op.field = 3;
        op.abil_tag = behavior_id_hash(abil);
    }
    return true;
}

static bool validate_enum_area(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid,
                               const std::string& tag, std::vector<sim::ValidatorOp>& ops, int depth, bool strict,
                               bool skip_dash, sim::ValidatorOp& op) {
    static const bool off = std::getenv("OMC_NO_ENUM_AREA_VALIDATOR") != nullptr;
    if (off) return false;
    const core::XmlNode* area = nullptr;
    int areas = 0;
    for (const core::XmlNode& n : cat.resolved("CValidator", vid))
        if (n.name == "AreaArray") { area = &n; ++areas; }
    if (!area || areas != 1) return false;
    std::string acmp = "GE", acount = "1", aradius, avalid;
    for (const core::XmlNode& c : area->children) {
        const std::string v = c.attr_or("value", "");
        if (c.name == "Compare") acmp = v;
        else if (c.name == "Count") acount = v;
        else if (c.name == "Radius") aradius = v;
        else if (c.name == "Validator") avalid = v;
    }
    if (const std::string* r = area->attr("Radius")) aradius = *r;
    if (const std::string* r = area->attr("Validator")) avalid = *r;
    const int acode = compare_code(acmp), ocode = compare_code(validator_field(cat, vid, tag, "Compare", "GE"));
    if (aradius.empty() || acode < 0 || ocode < 0) return false;
    op.kind = sim::ValidatorOp::EnumArea;
    op.area_radius = sim::Fixed::from_double(std::strtod(aradius.c_str(), nullptr));
    op.area_cmp = std::uint8_t(acode);
    op.area_count = std::atoi(acount.c_str());
    op.cmp = std::uint8_t(ocode);
    op.count_value = std::atoi(validator_field(cat, vid, tag, "Count", "1").c_str());
    op.on_caster = false;
    std::string where;
    for (const core::XmlNode& n : cat.resolved("CValidator", vid))
        if (n.name == "WhichLocation") {
            if (const std::string* v = n.attr("Value")) where = *v;
            else if (const std::string* v2 = n.attr("value")) where = *v2;
        }
    op.loc_source = where == "SourceUnit" || where == "CasterUnit" || where == "SourcePoint" || where == "CasterPoint";
    for (const core::XmlNode& n : cat.resolved("CValidator", vid))
        if (n.name == "SearchFlags" && n.attr_or("index", "") == "ExtendByUnitRadius")
            op.area_extend = n.attr_or("value", "1") != "0";
    const std::string f = cat.scalar("CValidator", vid, "SearchFilters").value_or("");
    const std::size_t semi = f.find(';');
    const std::string req = f.substr(0, semi), exc = semi == std::string::npos ? "" : f.substr(semi + 1);
    bool ok = true;
    auto each = [](const std::string& list, auto&& fn) {
        std::size_t s = 0;
        while (s < list.size()) {
            std::size_t c = list.find(',', s);
            if (c == std::string::npos) c = list.size();
            if (c > s) fn(list.substr(s, c - s));
            s = c + 1;
        }
    };
    each(req, [&](const std::string& t) {
        if (t == "-" || t == "Visible") return;
        if (t == "Ground") op.req_plane |= 1;
        else if (t == "Air") op.req_plane |= 2;
        else if (const std::uint32_t bit = filter_attr_bit(t)) op.req_attr |= bit;
        else ok = false;
    });
    each(exc, [&](const std::string& t) {
        if (t == "-" || t == "Missile" || t == "Dead" || t == "Hidden" || t == "Item" || t == "Stasis" ||
            t == "Destructible" || t == "RawResource" || t == "HarvestableResource" || t == "Visible")
            return;
        const std::uint8_t rel = t == "Self" ? 1 : t == "Player" ? 2 : t == "Ally" ? 4 : t == "Enemy" ? 8
                               : t == "Neutral" ? 16 : 0;
        if (rel) op.exc_rel |= rel;
        else if (t == "Ground") op.exc_plane |= 1;
        else if (t == "Air") op.exc_plane |= 2;
        else if (t == "Worker") op.exc_worker = true;
        else if (t == "UnderConstruction") op.exc_constructing = true;
        else if (const std::uint32_t bit = filter_attr_bit(t)) op.exc_attr |= bit;
        else ok = false;
    });
    if (!ok) return false;
    if (!avalid.empty()) {
        const int k = compile_validator(cat, tb, avalid, ops, depth + 1, false, strict, skip_dash);
        if (k < 0) return false;
        op.kids.push_back(std::uint16_t(k));
    }
    return true;
}

static bool validate_condition(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid,
                               std::vector<sim::ValidatorOp>& ops, int depth, bool strict, bool skip_dash,
                               sim::ValidatorOp& op) {
    static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (kLockOnOld) return false;
    std::vector<std::uint16_t> rows;
    for (const core::XmlNode& n : cat.resolved("CValidator", vid)) {
        if (n.name != "IfArray") continue;
        const int t = compile_validator(cat, tb, n.attr_or("Test", ""), ops, depth + 1, false, strict, skip_dash);
        const int ret = compile_validator(cat, tb, n.attr_or("Return", ""), ops, depth + 1, false, strict, skip_dash);
        if (t < 0 || ret < 0) return false;
        if (ops[std::size_t(ret)].kind == sim::ValidatorOp::Filters &&
            cat.scalar("CValidator", n.attr_or("Return", ""), "Filters").value_or("").rfind("Visible", 0) == 0)
            ops[std::size_t(ret)].req_visible = true;
        sim::ValidatorOp no;
        no.kind = sim::ValidatorOp::Or;
        no.negate = true;
        no.kids.push_back(std::uint16_t(t));
        ops.push_back(no);
        const int nt = int(ops.size()) - 1;
        sim::ValidatorOp either;
        either.kind = sim::ValidatorOp::Or;
        either.kids.push_back(std::uint16_t(nt));
        either.kids.push_back(std::uint16_t(ret));
        ops.push_back(either);
        rows.push_back(std::uint16_t(ops.size() - 1));
    }
    if (rows.empty()) return false;
    op.kind = sim::ValidatorOp::And;
    op.kids = rows;
    return true;
}

static bool validate_unit_class(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops,
                                sim::ValidatorOp& op) {
    const std::string klass = cat.scalar("CValidator", vid, "AbilClass").value_or("");
    sim::ValidatorOp any;
    any.kind = sim::ValidatorOp::Or;
    any.negate = op.negate;
    if (cat.scalar("CValidator", vid, "Find").value_or("1") == "0") any.negate = !any.negate;
    any.on_caster = op.on_caster;
    any.on_source = op.on_source;
    for (const std::string& id : cat.ids("CUnit")) {
        bool has = false;
        for (const std::string& ab : cat.array_links("CUnit", id, "AbilArray")) {
            const data::Catalog::Entry* ae = cat.find("CAbil", ab);
            if (ae && ae->tag == klass) { has = true; break; }
        }
        if (!has) continue;
        sim::ValidatorOp k;
        k.kind = sim::ValidatorOp::UnitType;
        k.unit_type = id;
        k.on_caster = op.on_caster;
        k.on_source = op.on_source;
        ops.push_back(std::move(k));
        any.kids.push_back(std::uint16_t(ops.size() - 1));
    }
    if (any.kids.empty()) return false;
    op = std::move(any);
    return true;
}

static bool validate_unit_filters(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid, bool inverted,
                                  bool strict, bool skip_dash, sim::ValidatorOp& op) {
    op.kind = sim::ValidatorOp::Filters;
    static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    if (!kLockOnOld)
        for (const core::XmlNode& wu : cat.resolved("CValidator", vid))
            if (wu.name == "WhichUnit")
                if (const std::string* fx = wu.attr("Effect"); fx && !fx->empty()) op.frame_tag = behavior_id_hash(*fx);
    const std::string f = cat.scalar("CValidator", vid, "Filters").value_or("");
    const std::size_t semi = f.find(';');
    const std::string req = f.substr(0, semi), exc = semi == std::string::npos ? "" : f.substr(semi + 1);
    bool modelled = false, whole = true;
    auto each = [](const std::string& list, auto&& fn) {
        std::size_t s = 0;
        while (s < list.size()) {
            std::size_t c = list.find(',', s);
            if (c == std::string::npos) c = list.size();
            if (c > s) fn(list.substr(s, c - s));
            s = c + 1;
        }
    };
    bool never = false;
    auto inert = [](const std::string& t) {
        return t == "Missile" || t == "Dead" || t == "Hidden" || t == "Item" || t == "Stasis" || t == "Destructible" ||
               t == "RawResource" || t == "HarvestableResource" || t == "Visible";
    };
    each(req, [&](const std::string& t) {
        if ((tb.full_validators || skip_dash) && t == "-") return;
        if (tb.full_validators && t == "Visible") return;
        if (tb.full_validators && !kLockOnOld && t == "Cloaked") { op.req_cloaked = true; modelled = true; return; }
        if (tb.full_validators && !kLockOnOld && t == "Buried") { op.req_buried = true; modelled = true; return; }
        if (tb.full_validators && t == "UnderConstruction" && !OMC_ENV_ONCE("OMC_INNATE_MODS_OLD")) {
            op.req_constructing = true;
            modelled = true;
            return;
        }
        if (tb.full_validators && (t == "Missile" || t == "Dead" || t == "Hidden" || t == "Item")) { never = true; return; }
        if (t == "Ground") { op.req_plane |= 1; modelled = true; }
        else if (t == "Air") { op.req_plane |= 2; modelled = true; }
        else if (const std::uint32_t bit = filter_attr_bit(t)) { op.req_attr |= bit; modelled = true; }
        else whole = false;
    });
    each(exc, [&](const std::string& t) {
        if (op.frame_tag != 0 && t == "Dead") { op.exc_dead = true; modelled = true; return; }
        if (!kLockOnOld && t == "Stunned") { op.exc_stunned = true; modelled = true; return; }
        if (tb.full_validators && t == "Hallucination" && !std::getenv("OMC_BROOD_ESCORT_OLD")) {
            if (tb.full_tolerated) tb.full_tolerated->push_back("Validator " + vid + " excludes Hallucination (no hallucinated units)");
            modelled = true;
            return;
        }
        if (tb.autocast_validators && t == "Hidden") { op.exc_hidden = true; modelled = true; return; }
        if (t == "UnderConstruction") {
            op.exc_constructing = true;
            modelled = true;
            return;
        }
        if (tb.full_validators && (t == "-" || inert(t))) return;
        const std::uint8_t rel = t == "Self" ? 1 : t == "Player" ? 2 : t == "Ally" ? 4 : t == "Enemy" ? 8
                               : t == "Neutral" ? 16 : 0;
        if (rel) { op.exc_rel |= rel; modelled = true; }
        else if (t == "Ground") { op.exc_plane |= 1; modelled = true; }
        else if (t == "Air") { op.exc_plane |= 2; modelled = true; }
        else if (t == "Invulnerable") { op.exc_invulnerable = true; modelled = true; }
        else if (const std::uint32_t bit = filter_attr_bit(t)) { op.exc_attr |= bit; modelled = true; }
        else whole = false;
    });
    if (tb.full_validators && whole && never) {
        op.kind = sim::ValidatorOp::ConstFalse;
    } else if (tb.full_validators && whole && !modelled) {
    } else if (!modelled || (!whole && (strict || inverted != op.negate))) return false;
    return true;
}

static bool validate_location(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid,
                              const std::string& tag, std::vector<sim::ValidatorOp>& ops, int depth, bool strict,
                              bool skip_dash, sim::ValidatorOp& op) {
    const std::string wl = validator_cap(cat, vid, tag, "WhichLocation");
    op.loc_which = location_slot(wl);
    op.on_caster = false;
    if (tag == "CValidatorLocationCompareCliffLevel") {
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (code < 0) return false;
        op.kind = sim::ValidatorOp::CliffLevel;
        op.cmp = std::uint8_t(code);
        op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
        const std::string other = validator_cap(cat, vid, tag, "OtherLocation");
        if (!other.empty() && other != "Unknown") op.other_which = location_slot(other);
    } else if (tag == "CValidatorLocationVision") {
        op.kind = sim::ValidatorOp::LocVision;
        op.find = validator_field(cat, vid, tag, "Find", "1") != "0";
        op.player_target = validator_cap(cat, vid, tag, "WhichPlayer") == "Target";
    } else if (tag == "CValidatorLocationPlacement") {
        const std::string unit = validator_field(cat, vid, tag, "Unit", "");
        if (unit.empty() || !cat.find("CUnit", unit)) return false;
        op.kind = sim::ValidatorOp::LocPlacement;
        op.unit_type = unit;
        op.want_fly = unit_is_air_only(cat, unit);
        op.range = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Range", "0").c_str(), nullptr));
    } else if (tag == "CValidatorLocationType") {
        op.kind = sim::ValidatorOp::LocType;
        const std::string pv = validator_field(cat, vid, tag, "Point", "");
        const std::string uv = validator_field(cat, vid, tag, "Unit", "");
        if (!pv.empty()) {
            const int k = compile_validator(cat, tb, pv, ops, depth + 1, false, strict, skip_dash);
            if (k < 0) return false;
            op.point_kid = std::uint16_t(k);
        }
        if (!uv.empty()) {
            const int k = compile_validator(cat, tb, uv, ops, depth + 1, false, strict, skip_dash);
            if (k < 0) return false;
            op.unit_kid = std::uint16_t(k);
        }
    } else {
        const std::string link = validator_field(cat, vid, tag, "PowerLink", "");
        if (link.empty() || !cat.power_field_link(link) || !validator_field(cat, vid, tag, "PowerSource", "").empty())
            return false;
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (code < 0) return false;
        op.kind = sim::ValidatorOp::LocPower;
        op.cmp = std::uint8_t(code);
        op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
    }
    return true;
}

static bool validate_order_target_range(const data::Catalog& cat, const std::string& vid, const std::string& tag,
                                        sim::ValidatorOp& op) {
    const std::string link = validator_field(cat, vid, tag, "AbilLink", "");
    const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
    if (link.empty() || code < 0) return false;
    std::string low = link;
    for (char& c : low)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    auto bit = [](sim::OrderType t) { return std::uint16_t(1u << int(t)); };
    op.kind = sim::ValidatorOp::OrderTargetRange;
    if (low == "attack") op.order_mask = std::uint16_t(bit(sim::OrderType::Attack) | bit(sim::OrderType::AttackMove));
    else if (low == "move") op.order_mask = bit(sim::OrderType::Move);
    else if (const data::Catalog::Entry* le = cat.find("CAbil", link);
             le && le->tag == "CAbilTransport" && !std::getenv("OMC_LOAD_ORDER_VALIDATOR_OLD"))
        op.order_mask = bit(sim::OrderType::Load);
    else op.abil_tag = behavior_id_hash(link);
    op.cmp = std::uint8_t(code);
    op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
    return true;
}

static bool names_own_kind(const data::Catalog& cat, const std::string& vid) {
    if (cat.scalar("CValidator", vid, "Type") || cat.scalar("CValidator", vid, "Negate").value_or("0") != "1") return false;
    bool kind = false, owner = false;
    for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray")) {
        const data::Catalog::Entry* e = cat.find("CValidator", c);
        if (!e) return false;
        if (e->tag == "CValidatorUnitFilters") owner = owner || cat.scalar("CValidator", c, "Filters").value_or("") == "-;Ally,Neutral,Enemy";
        else kind = kind || e->tag == "CValidatorCombine" || e->tag == "CValidatorUnitType";
    }
    return kind && owner;
}

static int compile_op(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid, std::vector<sim::ValidatorOp>& ops,
                      int depth, bool inverted, bool strict, bool skip_dash) {
    if (vid.empty() || depth > 8) return -1;
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve) return -1;
    sim::ValidatorOp op;
    op.negate = cat.scalar("CValidator", vid, "Negate").value_or("0") == "1";
    op.on_caster = which_unit(cat, "CValidator", vid).on_caster(tb.outer_is_source);
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    static const bool kValidatorExtOld = std::getenv("OMC_VALIDATOR_EXT_OLD") != nullptr;
    if (!kBlindOld && which_unit(cat, "CValidator", vid).value == "Source") op.on_source = true;
    const std::string& tag = ve->tag;
    if (!kBlindOld && tag == "CValidatorUnitCompareOrderCount") {
        const std::string link = cat.scalar("CValidator", vid, "AbilLink").value_or("");
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (link.empty() || code < 0) return -1;
        op.kind = sim::ValidatorOp::OrderCount;
        op.abil_tag = behavior_id_hash(link);
        op.cmp = std::uint8_t(code);
        op.count_value = std::atoi(validator_field(cat, vid, tag, "Value", "0").c_str());
        ops.push_back(std::move(op));
        return int(ops.size()) - 1;
    }
    if (!kBlindOld && tag == "CValidatorUnitOrderQueue") {
        const std::string link = cat.scalar("CValidator", vid, "AbilLink").value_or("");
        std::string low = link;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        static const bool kLoadOrderOld = std::getenv("OMC_LOAD_ORDER_VALIDATOR_OLD") != nullptr;
        const data::Catalog::Entry* le = link.empty() ? nullptr : cat.find("CAbil", link);
        const bool load_link = !kLoadOrderOld && le && le->tag == "CAbilTransport";
        if (!link.empty() && !load_link && low != "attack" && low != "move" && low != "patrol" && low != "gather" && low != "harvest" && low != "stop") {
            const bool find = cat.scalar("CValidator", vid, "Find").value_or("1") != "0";
            op.kind = sim::ValidatorOp::OrderCount;
            op.abil_tag = behavior_id_hash(link);
            op.cmp = std::uint8_t(find ? 4 : 0);
            op.count_value = 0;
            ops.push_back(std::move(op));
            return int(ops.size()) - 1;
        }
    }
    if (tag == "CValidatorCombine") {
        op.kind = names_own_kind(cat, vid) || validator_field(cat, vid, tag, "Type", "Or") == "And" ? sim::ValidatorOp::And
                                                                                                    : sim::ValidatorOp::Or;
        const bool inv = inverted != op.negate;
        const bool may_drop = (op.kind == sim::ValidatorOp::And) != inv;
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray")) {
            const int k = compile_validator(cat, tb, c, ops, depth + 1, inv, strict, skip_dash);
            if (k < 0 && (strict || !may_drop)) return -1;
            if (k >= 0) op.kids.push_back(std::uint16_t(k));
        }
        if (op.kids.empty()) return -1;
    } else if (tag == "CValidatorUnitCompareVital") {
        auto g = parse_vital_validator(cat, vid);
        if (!g) return -1;
        op.kind = sim::ValidatorOp::Vital;
        op.vital = *g;
    } else if (tag == "CValidatorUnitType") {
        if (!validate_unit_type(cat, vid, ops, op)) return -1;
    } else if (tag == "CValidatorUnitCompareBehaviorCount") {
        if (!validate_behavior_count(cat, tb, vid, tag, inverted, strict, op)) return -1;
    } else if (tag == "CValidatorPlayerRequirement") {
        if (!validate_player_requirement(cat, vid, tag, op)) return -1;
    } else if (tag == "CValidatorUnitOrderQueue") {
        if (!validate_order_queue(cat, vid, tag, op)) return -1;
    } else if (tag == "CValidatorLocationCompareRange") {
        if (!validate_compare_range(cat, vid, tag, op)) return -1;
    } else if (tag == "CValidatorUnitCompareCargo" || tag == "CValidatorUnitCompareResourceContents" ||
               tag == "CValidatorUnitCompareField" || tag == "CValidatorUnitCompareCooldown" ||
               (tag == "CValidatorUnitCompareChargeUsed" && !std::getenv("OMC_MINE_RESTOCK_OLD"))) {
        if (!validate_compare_field(cat, vid, tag, op)) return -1;
    } else if (tag == "CValidatorUnitMover") {
        const std::string mv = cat.scalar("CValidator", vid, "Value").value_or("");
        if (mv != "Fly" && mv != "Ground") return -1;
        op.kind = sim::ValidatorOp::Mover;
        op.want_fly = mv == "Fly";
        op.find = cat.scalar("CValidator", vid, "Find").value_or("1") != "0";
    } else if (tag == "CValidatorFunction") {
        if (vid != "Failure") return -1;
        op.kind = sim::ValidatorOp::ConstFalse;
    } else if (tb.weapon_tree && !std::getenv("OMC_LURKER_SPINE_OLD") && tag == "CValidatorUnitCompareMarkerCount" &&
               !cat.scalar("CValidator", vid, "Value") && !cat.scalar("CValidator", vid, "Compare")) {
        op.kind = sim::ValidatorOp::NoMarker;
    } else if (tb.full_validators && tag == "CValidatorUnitCompareMarkerCount" && !cat.scalar("CValidator", vid, "Value")) {
        op.kind = sim::ValidatorOp::Filters;
        read_marker_count(cat, vid, op);
        if (tb.full_tolerated) tb.full_tolerated->push_back("Validator " + vid + " (marker count, always passes)");
    } else if (tag == "CValidatorLocationEnumArea") {
        if (!validate_enum_area(cat, tb, vid, tag, ops, depth, strict, skip_dash, op)) return -1;
    } else if (tag == "CValidatorCondition" && tb.full_validators) {
        if (!validate_condition(cat, tb, vid, ops, depth, strict, skip_dash, op)) return -1;
    } else if (!tb.autocast_validators && tag == "CValidatorUnitAbil" && !OMC_ENV_ONCE("OMC_UNIT_ABIL_CLASS_OLD") &&
               !cat.scalar("CValidator", vid, "AbilClass").value_or("").empty()) {
        if (!validate_unit_class(cat, vid, ops, op)) return -1;
    } else if (tb.autocast_validators && tag == "CValidatorUnitAbil") {
        op.kind = sim::ValidatorOp::Compare;
        op.field = 5;
        op.cmp = std::uint8_t(compare_code("GE"));
        op.value = sim::Fixed::from_int(1);
        if (cat.scalar("CValidator", vid, "Find").value_or("1") == "0") op.negate = !op.negate;
    } else if (tag == "CValidatorIsUnitTracked" && !OMC_ENV_ONCE("OMC_MAGAZINE_OLD")) {
        const std::string trk = cat.scalar("CValidator", vid, "BehaviorLink").value_or("");
        const std::string tu = validator_cap(cat, vid, tag, "TrackedUnit");
        if (trk.empty() || (!tu.empty() && tu != "Target" && tu != "TargetUnit")) return -1;
        op.kind = sim::ValidatorOp::UnitTracked;
        op.behavior = behavior_id_hash(trk);
        op.on_caster = true;
        op.on_source = false;
        op.find = cat.scalar("CValidator", vid, "Find").value_or("0") != "0";
    } else if (tag == "CValidatorLocationPathable") {
        op.kind = sim::ValidatorOp::Pathable;
    } else if (tag == "CValidatorLocationCompareCliffLevel" && !OMC_ENV_ONCE("OMC_DAMAGE_AREA_FILTERS_OLD") &&
               (kValidatorExtOld || OMC_ENV_ONCE("OMC_CLIFF_COMPARE_OLD"))) {
        const std::string c = cat.scalar("CValidator", vid, "Compare").value_or("EQ");
        if (c == "NE" || c == "LT" || c == "GT") op.kind = sim::ValidatorOp::ConstFalse;
        else op.kind = sim::ValidatorOp::And;
    } else if (tag == "CValidatorUnitFilters") {
        if (!validate_unit_filters(cat, tb, vid, inverted, strict, skip_dash, op)) return -1;
    } else if (!kValidatorExtOld && tag.rfind("CValidatorLocation", 0) == 0 &&
               (tag == "CValidatorLocationCompareCliffLevel" || tag == "CValidatorLocationVision" ||
                tag == "CValidatorLocationPlacement" || tag == "CValidatorLocationType" ||
                tag == "CValidatorLocationComparePower")) {
        if (!validate_location(cat, tb, vid, tag, ops, depth, strict, skip_dash, op)) return -1;
    } else if (!kValidatorExtOld && tag == "CValidatorUnitBehaviorState") {
        const std::string st = validator_field(cat, vid, tag, "BehaviorState", "");
        op.kind = sim::ValidatorOp::BehaviorState;
        if (st == "SuppressEnergy") op.field = 0;
        else if (st == "Untargetable") op.field = 1;
        else return -1;
        op.find = validator_field(cat, vid, tag, "Find", "0") == "1";
    } else if (!kValidatorExtOld && tag == "CValidatorUnitCompareSpeed") {
        const int code = compare_code(validator_field(cat, vid, tag, "Compare", "EQ"));
        if (code < 0) return -1;
        op.kind = sim::ValidatorOp::Speed;
        op.cmp = std::uint8_t(code);
        op.value = sim::Fixed::from_double(std::strtod(validator_field(cat, vid, tag, "Value", "0").c_str(), nullptr));
    } else if (!kValidatorExtOld && tag == "CValidatorUnitCompareOrderTargetRange") {
        if (!validate_order_target_range(cat, vid, tag, op)) return -1;
    } else if (!kValidatorExtOld && tag == "CValidatorUnitWeaponFiring") {
        op.kind = sim::ValidatorOp::WeaponFiring;
        op.find = validator_field(cat, vid, tag, "Find", "1") != "0";
    } else if (!kValidatorExtOld && tag == "CValidatorUnitInWeaponRange") {
        op.kind = sim::ValidatorOp::InWeaponRange;
        const std::string wu = which_unit(cat, "CValidator", vid).value;
        op.on_caster = wu.empty() || which_unit(cat, "CValidator", vid).on_caster(tb.outer_is_source);
    } else {
        return -1;
    }
    ops.push_back(std::move(op));
    return int(ops.size()) - 1;
}

int compile_validator(const data::Catalog& cat, const TreeBuild& tb, const std::string& vid, std::vector<sim::ValidatorOp>& ops,
                      int depth, bool inverted, bool strict, bool skip_dash) {
    const std::size_t noted = tb.uncompiled ? tb.uncompiled->size() : 0;
    const int r = compile_op(cat, tb, vid, ops, depth, inverted, strict, skip_dash);
    if (r < 0 && tb.uncompiled && !vid.empty() && tb.uncompiled->size() == noted) {
        const data::Catalog::Entry* ve = cat.find("CValidator", vid);
        tb.uncompiled->push_back(vid + " (" + (ve ? ve->tag : std::string("not in the catalog")) + ")");
    }
    return r;
}

namespace {

std::vector<std::string> effect_validator_ids(const data::Catalog& cat, const std::string& eff) {
    std::vector<std::string> slots;
    for (const core::XmlNode& f : cat.resolved("CEffect", eff)) {
        if (f.name != "ValidatorArray") continue;
        const std::string v = f.attr_or("value", "");
        if (const std::string* ix = f.attr("index"); ix && !ix->empty()) {
            const std::size_t k = std::size_t(std::strtoul(ix->c_str(), nullptr, 10));
            if (k >= 256) continue;
            if (slots.size() <= k) slots.resize(k + 1);
            slots[k] = v;
        } else {
            slots.push_back(v);
        }
    }
    return slots;
}

}

void attach_validators(const data::Catalog& cat, const TreeBuild& tb, const std::string& eff, sim::EffectNode& n,
                       std::vector<std::string>* unbuilt) {
    const std::vector<std::string> ids =
        unbuilt ? effect_validator_ids(cat, eff) : cat.array_links("CEffect", eff, "ValidatorArray");
    for (const std::string& vid : ids) {
        const data::Catalog::Entry* ve = cat.find("CValidator", vid);
        if (ve && ve->tag == "CValidatorUnitCompareVital" && !n.gates.empty() && vital_on_target(cat, vid, tb.outer_is_source)) continue;
        const int r = compile_validator(cat, tb, vid, n.validators, 0, false, unbuilt != nullptr);
        if (r >= 0) n.validator_roots.push_back(std::uint16_t(r));
        else if (unbuilt && ve) unbuilt->push_back("Validator " + vid + " (" + ve->tag + ") on " + eff);
    }
}

int compile_unit_validator(const data::Catalog& cat, const std::string& vid, std::vector<sim::ValidatorOp>& ops) {
    return compile_validator(cat, TreeBuild{}, vid, ops, 0, false, false);
}

void compile_autocast_validators(const data::Catalog& cat, const std::string& abil_id, std::vector<sim::ValidatorOp>& ops,
                                 std::vector<std::uint16_t>& roots, std::vector<std::string>* uncompiled) {
    const bool full = !OMC_ENV_ONCE("OMC_AUTOCAST_LOADED_OLD");
    TreeBuild tb;
    tb.full_validators = full;
    tb.autocast_validators = full;
    tb.uncompiled = uncompiled;
    for (const std::string& vid : cat.array_links("CAbil", abil_id, "AutoCastValidatorArray")) {
        const int r = compile_validator(cat, tb, vid, ops, 0, false);
        if (r >= 0) roots.push_back(std::uint16_t(r));
    }
}

static bool death_validator_unmodelled(const data::Catalog& cat, const std::string& vid, DeathValidatorCache& cache, int depth) {
    if (depth > 8) return true;
    if (!cache.addon_behaviors_resolved) {
        cache.addon_behaviors_resolved = true;
        for (const std::string& id : cat.ids("CUnit"))
            for (const core::XmlNode& n : cat.resolved("CUnit", id))
                if (n.name == "AddedOnArray") {
                    const std::string b = n.attr_or("BehaviorLink", "");
                    if (!b.empty()) cache.addon_behaviors.insert(b);
                }
    }
    const data::Catalog::Entry* ve = cat.find("CValidator", vid);
    if (!ve) return true;
    if (ve->tag == "CValidatorCombine") {
        for (const std::string& c : cat.array_links("CValidator", vid, "CombineArray"))
            if (death_validator_unmodelled(cat, c, cache, depth + 1)) return true;
        return false;
    }
    if (ve->tag == "CValidatorUnitCompareBehaviorCount")
        return cache.addon_behaviors.count(cat.scalar("CValidator", vid, "Behavior").value_or("")) != 0;
    return false;
}

int death_validator_passes(const data::Catalog& cat, const sim::World& w, std::uint32_t unit, const std::string& vid,
                           DeathValidatorCache& cache) {
    auto it = cache.compiled.find(vid);
    if (it == cache.compiled.end()) {
        DeathValidatorCache::Entry e;
        if (!death_validator_unmodelled(cat, vid, cache, 0)) e.root = compile_validator(cat, TreeBuild{}, vid, e.ops, 0, false, true, true);
        it = cache.compiled.emplace(vid, std::move(e)).first;
    }
    if (it->second.root < 0 || unit >= w.units().size()) return -1;
    return w.validators_pass(it->second.ops, std::uint16_t(it->second.root), unit, unit) ? 1 : 0;
}

}
