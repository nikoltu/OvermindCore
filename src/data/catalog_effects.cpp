#include "catalog_walk.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace omc::data {

using core::XmlNode;

double Catalog::effect_armor_reduction(const std::string& effect_id) const {
    if (auto id = damage_effect_id(effect_id, 0))
        if (auto v = scalar_num("CEffect", *id, "ArmorReduction")) return *v;
    return 1.0;
}

std::optional<int> Catalog::effect_damage(const std::string& effect_id, int depth) const {
    return walk_damage_tree<int>(
        effect_id, depth,
        [this](const std::string& id) -> std::optional<int> {
            if (auto a = effect_amount(id)) return int(*a);
            return std::nullopt;
        },
        [this](int sub, const std::string& id) -> int {
            const int pc = int(scalar_num("CEffect", id, "PeriodCount").value_or(0));
            return sub * (pc > 0 ? pc : 1);
        });
}

std::string Catalog::effect_subclass(const std::string& effect_id) const {
    const Entry* e = find("CEffect", effect_id);
    if (!e) return {};
    const std::string& t = e->tag;
    return t.rfind("CEffect", 0) == 0 ? t.substr(7) : t;
}

std::optional<double> Catalog::effect_amount(const std::string& effect_id) const {
    if (auto a = scalar_num("CEffect", effect_id, "Amount")) return a;
    if (const Entry* e = find("CEffect", effect_id))
        if (auto d = tag_default_scalar(e->tag, "Amount"); d && !d->empty()) return std::strtod(d->c_str(), nullptr);
    return std::nullopt;
}

std::optional<EnumAreaSpec> Catalog::effect_enum_area(const std::string& effect_id) const {
    std::map<long, EnumAreaSpec> slots;
    long counter = 0;
    for (const core::XmlNode& n : resolved("CEffect", effect_id)) {
        if (n.name != "AreaArray") continue;
        long idx = counter++;
        if (const std::string* ix = n.attr("index"); ix && !ix->empty()) {
            char* end = nullptr;
            long v = std::strtol(ix->c_str(), &end, 10);
            if (end != ix->c_str()) {
                idx = v;
                counter = v + 1;
            }
        }
        EnumAreaSpec& s = slots[idx];
        if (const std::string* rm = n.attr("removed"); rm && !rm->empty() && *rm != "0") {
            s = EnumAreaSpec{};
            continue;
        }
        if (const std::string* ef = n.attr("Effect"); ef && !ef->empty()) s.child = *ef;
        if (const std::string* r = n.attr("Radius"); r && !r->empty())
            s.radius = std::strtod(r->c_str(), nullptr);
        if (const std::string* mc = n.attr("MaxCount"); mc && !mc->empty()) s.max_count = std::atoi(mc->c_str());
    }
    if (auto it = slots.find(0); it != slots.end() && !it->second.child.empty()) {
        for (const core::XmlNode& n : resolved("CEffect", effect_id))
            if (n.name == "ExcludeArray")
                if (const std::string* v = n.attr("Value"); v && *v == "Target") it->second.exclude_target = true;
        return it->second;
    }
    return std::nullopt;
}

std::uint8_t Catalog::effect_search_affiliation(const std::string& effect_id) const {
    auto sf = scalar("CEffect", effect_id, "SearchFilters");
    if (!sf || sf->empty()) return 4 | 8 | 16;
    auto bit = [](const std::string& tok) -> std::uint8_t {
        if (tok == "Self") return 1;
        if (tok == "Player") return 2;
        if (tok == "Ally") return 4;
        if (tok == "Enemy") return 8;
        if (tok == "Neutral") return 16;
        return 0;
    };
    auto split = [&](const std::string& part, std::uint8_t& rel_bits) {
        size_t i = 0;
        while (i < part.size()) {
            size_t j = part.find(',', i);
            if (j == std::string::npos) j = part.size();
            rel_bits |= bit(part.substr(i, j - i));
            i = j + 1;
        }
    };
    const size_t semi = sf->find(';');
    const std::string req = semi == std::string::npos ? *sf : sf->substr(0, semi);
    const std::string exc = semi == std::string::npos ? std::string{} : sf->substr(semi + 1);
    std::uint8_t req_bits = 0, exc_bits = 0;
    split(req, req_bits);
    split(exc, exc_bits);
    static const bool kSelfOld = std::getenv("OMC_DISGUISE_OLD") != nullptr;
    if (!kSelfOld && (exc_bits & 2) && !(req_bits & 1)) exc_bits = std::uint8_t(exc_bits | 1);
    std::uint8_t allowed = std::uint8_t((1 | 2 | 4 | 8 | 16) & ~exc_bits);
    if (req_bits) allowed = std::uint8_t(allowed & req_bits);
    return allowed;
}

std::uint8_t Catalog::effect_search_planes(const std::string& effect_id) const {
    auto sf = scalar("CEffect", effect_id, "SearchFilters");
    if (!sf || sf->empty()) return 1 | 2;
    const std::size_t semi = sf->find(';');
    const std::string req = semi == std::string::npos ? *sf : sf->substr(0, semi);
    const std::string exc = semi == std::string::npos ? std::string{} : sf->substr(semi + 1);
    auto planes_of = [](const std::string& part) {
        std::uint8_t bits = 0;
        std::size_t i = 0;
        while (i < part.size()) {
            std::size_t j = part.find(',', i);
            if (j == std::string::npos) j = part.size();
            const std::string tok = part.substr(i, j - i);
            if (tok == "Ground") bits |= 1;
            else if (tok == "Air") bits |= 2;
            i = j + 1;
        }
        return bits;
    };
    const std::uint8_t req_bits = planes_of(req), exc_bits = planes_of(exc);
    std::uint8_t allowed = std::uint8_t((1 | 2) & ~exc_bits);
    if (req_bits) allowed = std::uint8_t(allowed & req_bits);
    return allowed;
}

bool Catalog::effect_search_same_cliff(const std::string& effect_id) const {
    bool on = false;
    auto scan = [&](const auto& nodes) {
        for (const core::XmlNode& n : nodes)
            if (n.name == "SearchFlags" && n.attr_or("index", "") == "SameCliff") on = n.attr_or("value", "1") != "0";
    };
    if (const Entry* e = find("CEffect", effect_id))
        if (const auto* d = tag_default_indexed_nodes(e->tag)) scan(*d);
    scan(resolved("CEffect", effect_id));
    return on;
}

bool Catalog::effect_search_offset_by_radius(const std::string& effect_id) const {
    bool on = false;
    for (const core::XmlNode& n : resolved("CEffect", effect_id))
        if (n.name == "SearchFlags" && n.attr_or("index", "") == "OffsetByUnitRadius")
            on = n.attr_or("value", "1") != "0";
    return on;
}

std::uint8_t Catalog::effect_search_rocks(const std::string& effect_id) const {
    static const bool old = std::getenv("OMC_DESTRUCTIBLE_TARGET_OLD") != nullptr || std::getenv("OMC_FIELD_ROCKS_OLD") != nullptr;
    const std::string words = old ? std::string() : scalar("CEffect", effect_id, "SearchFilters").value_or("");
    std::uint8_t out = 0;
    bool left_out = false;
    for (std::size_t i = 0; i < words.size();) {
        const std::size_t j = std::min(words.find_first_of(",;", i), words.size());
        if (words.compare(i, j - i, "Destructible") == 0) out |= left_out ? 8 : 4;
        left_out = left_out || (j < words.size() && words[j] == ';');
        i = j + 1;
    }
    return out;
}

bool Catalog::effect_search_excludes_structure(const std::string& effect_id) const {
    auto sf = scalar("CEffect", effect_id, "SearchFilters");
    if (!sf || sf->empty()) return false;
    const std::size_t semi = sf->find(';');
    if (semi == std::string::npos) return false;
    const std::string exc = sf->substr(semi + 1);
    std::size_t i = 0;
    while (i < exc.size()) {
        std::size_t j = exc.find(',', i);
        if (j == std::string::npos) j = exc.size();
        if (exc.compare(i, j - i, "Structure") == 0) return true;
        i = j + 1;
    }
    return false;
}

static const std::string* vital_attribute(const core::XmlNode& row, const char* field) {
    static const bool kOld = std::getenv("OMC_VITAL_ATTRIBUTE_OLD") != nullptr;
    const std::string* v = kOld ? nullptr : row.attr(field);
    return v && !v->empty() ? v : nullptr;
}

std::optional<double> Catalog::effect_life_change(const std::string& effect_id, int depth) const {
    return walk_effect_first<double>(
        effect_id, depth,
        [this](const std::string& id, const std::string& tag, int, bool& terminal) -> std::optional<double> {
            if (tag != "CEffectModifyUnit") return std::nullopt;
            terminal = true;
            std::optional<double> change;
            for (const core::XmlNode& n : resolved("CEffect", id)) {
                if (n.name != "VitalArray" || n.attr_or("index", "") != "Life") continue;
                if (const std::string* v = vital_attribute(n, "Change")) change = std::strtod(v->c_str(), nullptr);
                for (const core::XmlNode& c : n.children)
                    if (c.name == "Change")
                        if (const std::string* v = c.attr("value"); v && !v->empty())
                            change = std::strtod(v->c_str(), nullptr);
            }
            return change;
        });
}

std::optional<double> Catalog::effect_energy_fraction(const std::string& effect_id, int depth) const {
    return walk_effect_first<double>(
        effect_id, depth,
        [this](const std::string& id, const std::string& tag, int, bool& terminal) -> std::optional<double> {
            if (tag != "CEffectDamage") return std::nullopt;
            terminal = true;
            std::optional<double> frac;
            for (const core::XmlNode& n : resolved("CEffect", id))
                if (n.name == "VitalFractionCurrent" && n.attr_or("index", "") == "Energy")
                    if (const std::string* v = n.attr("value"); v && !v->empty())
                        frac = std::strtod(v->c_str(), nullptr);
            return frac;
        });
}

std::optional<double> Catalog::effect_flat_energy_change(const std::string& effect_id) const {
    return walk_effect_first<double>(
        effect_id, 0,
        [this](const std::string& id, const std::string& tag, int, bool& terminal) -> std::optional<double> {
            if (tag != "CEffectModifyUnit") return std::nullopt;
            terminal = true;
            std::optional<double> change;
            for (const core::XmlNode& n : resolved("CEffect", id)) {
                if (n.name != "VitalArray" || n.attr_or("index", "") != "Energy") continue;
                if (const std::string* v = n.attr("Change"); v && !v->empty())
                    change = std::strtod(v->c_str(), nullptr);
                for (const core::XmlNode& c : n.children)
                    if (c.name == "Change")
                        if (const std::string* v = c.attr("value"); v && !v->empty())
                            change = std::strtod(v->c_str(), nullptr);
            }
            return change;
        });
}

VitalChange Catalog::effect_vital_change(const std::string& effect_id) const {
    VitalChange v;
    const Entry* e = find("CEffect", effect_id);
    if (!e || e->tag != "CEffectModifyUnit") return v;
    auto set = [&](const std::string& vital, const std::string& field, const std::string& val) {
        if (val.empty()) return;
        const double d = std::strtod(val.c_str(), nullptr);
        double* flat = vital == "Life" ? &v.life : vital == "Shields" ? &v.shields : vital == "Energy" ? &v.energy : nullptr;
        double* frac = vital == "Life" ? &v.life_frac : vital == "Shields" ? &v.shields_frac
                     : vital == "Energy" ? &v.energy_frac : nullptr;
        if (!flat) return;
        if (field == "Change") *flat = d;
        else if (field == "ChangeFraction") *frac = d;
        else return;
        v.any = v.any || d != 0;
    };
    for (const core::XmlNode& n : resolved("CEffect", effect_id)) {
        if (n.name != "VitalArray") continue;
        const std::string vital = n.attr_or("index", "");
        for (const char* f : {"Change", "ChangeFraction"})
            if (const std::string* a = n.attr(f)) set(vital, f, *a);
        for (const core::XmlNode& c : n.children) set(vital, c.name, c.attr_or("value", ""));
    }
    return v;
}

std::optional<Catalog::VitalChange> Catalog::effect_energy_vital_change(const std::string& effect_id) const {
    return walk_effect_first<VitalChange>(
        effect_id, 0,
        [this](const std::string& id, const std::string& tag, int, bool& terminal) -> std::optional<VitalChange> {
            if (tag != "CEffectModifyUnit") return std::nullopt;
            const VitalChange v = effect_vital_change(id);
            if (v.energy == 0 && v.energy_frac == 0) return std::nullopt;
            terminal = true;
            return v;
        });
}

std::optional<std::string> Catalog::effect_control_transfer_behavior(const std::string& effect_id) const {
    return walk_effect_first<std::string>(
        effect_id, 0,
        [this](const std::string& id, const std::string& tag, int,
               bool& terminal) -> std::optional<std::string> {
            if (tag != "CEffectApplyBehavior") return std::nullopt;
            if (auto beh = effect_apply_behavior(id))
                if (auto bb = behavior_buff(*beh); bb && bb->control_transfer && bb->duration > 0.0) {
                    terminal = true;
                    return *beh;
                }
            return std::nullopt;
        });
}

std::vector<std::string> Catalog::effect_apply_behaviors(const std::string& effect_id) const {
    std::vector<std::string> out;
    auto add = [&](const std::string& eff) {
        if (auto b = effect_apply_behavior(eff); b && !b->empty() &&
            std::find(out.begin(), out.end(), *b) == out.end())
            out.push_back(*b);
    };
    const Entry* e = find("CEffect", effect_id);
    if (e && e->tag == "CEffectSet")
        for (const std::string& member : array_links("CEffect", effect_id, "EffectArray")) add(member);
    else
        add(effect_id);
    return out;
}

std::optional<double> Catalog::effect_apply_duration(const std::string& effect_id) const {
    auto beh = effect_apply_behavior(effect_id);
    if (!beh) return std::nullopt;
    if (effect_subclass(effect_id) == "ApplyBehavior") {
        bool use = false;
        for (const core::XmlNode& n : resolved("CEffect", effect_id))
            if (n.name == "Flags" && n.attr_or("index", "") == "UseDuration")
                use = n.attr_or("value", "1") != "0";
        if (use)
            if (auto d = scalar_num("CEffect", effect_id, "Duration")) return *d;
    }
    auto bb = behavior_buff(*beh);
    return bb ? std::optional<double>(bb->duration) : std::nullopt;
}

std::optional<std::string> Catalog::effect_apply_behavior(const std::string& effect_id,
                                                          int depth) const {
    return walk_effect_first<std::string>(
        effect_id, depth,
        [this](const std::string& id, const std::string& tag, int,
               bool& terminal) -> std::optional<std::string> {
            if (tag != "CEffectApplyBehavior") return std::nullopt;
            terminal = true;
            static const bool kFirstOld = std::getenv("OMC_FIRST_BEHAVIOR_OLD") != nullptr;
            for (const core::XmlNode& n : resolved("CEffect", id))
                if (kFirstOld && n.name == "Behavior")
                    if (const std::string* v = n.attr("value"); v && !v->empty()) return *v;
            if (auto b = scalar("CEffect", id, "Behavior"); b && !b->empty()) return *b;
            if (find("CBehavior", id)) return id;
            return std::nullopt;
        },
        [this](const std::string& id, int node_depth) -> std::optional<std::string> {
            for (const core::XmlNode& n : resolved("CEffect", id))
                if (n.name == "AreaArray")
                    if (const std::string* ef = n.attr("Effect"); ef && !ef->empty())
                        if (auto d = effect_apply_behavior(*ef, node_depth + 1)) return d;
            return std::nullopt;
        });
}

std::optional<std::string> Catalog::effect_movement_slow_behavior(const std::string& effect_id) const {
    return walk_effect_first<std::string>(
        effect_id, 0,
        [this](const std::string& id, const std::string& tag, int,
               bool& terminal) -> std::optional<std::string> {
            if (tag != "CEffectSet") return std::nullopt;
            std::vector<std::string> behs;
            bool any = false;
            for (const std::string& c : effect_set_children(id)) {
                if (c.empty()) continue;
                any = true;
                if (effect_subclass(c) != "ApplyBehavior") return std::nullopt;
                if (auto b = effect_apply_behavior(c)) behs.push_back(*b);
            }
            if (!any) return std::nullopt;
            terminal = true;
            for (const std::string& b : behs)
                if (auto bb = behavior_buff(b); bb && bb->move_speed_mult < 1.0 && bb->move_speed_mult >= 0.0)
                    return b;
            return std::nullopt;
        },
        [this](const std::string& id, int) -> std::optional<std::string> {
            for (const core::XmlNode& n : resolved("CEffect", id))
                if (n.name == "AreaArray")
                    if (const std::string* ef = n.attr("Effect"); ef && !ef->empty())
                        if (auto d = effect_movement_slow_behavior(*ef)) return d;
            return std::nullopt;
        });
}

std::optional<Catalog::CreateUnitSpec> Catalog::effect_create_unit(const std::string& effect_id,
                                                                  int depth) const {
    return walk_effect_first<CreateUnitSpec>(
        effect_id, depth,
        [this](const std::string& id, const std::string& tag, int,
               bool& terminal) -> std::optional<CreateUnitSpec> {
            if (tag != "CEffectCreateUnit") return std::nullopt;
            terminal = true;
            CreateUnitSpec s;
            if (auto u = scalar("CEffect", id, "SpawnUnit"); u && !u->empty()) s.unit = *u;
            if (auto c = scalar("CEffect", id, "SpawnCount"); c && !c->empty())
                s.count = std::atoi(c->c_str());
            if (auto f = scalar("CEffect", id, "SpawnEffect"); f && !f->empty()) s.spawn_effect = *f;
            if (auto r = scalar_num("CEffect", id, "SpawnRange"); r && *r > 0) s.spawn_range = *r;
            for (const core::XmlNode& n : resolved("CEffect", id)) {
                if (n.name != "SpawnOwner") continue;
                const std::string* v = n.attr("Value");
                if (!v) continue;
                if (*v == "Neutral") s.spawn_owner = SpawnOwner::Neutral;
                else if (*v == "Target") s.spawn_owner = SpawnOwner::Target;
                else if (*v == "Source") s.spawn_owner = SpawnOwner::Source;
                else s.spawn_owner = SpawnOwner::Caster;
            }
            if (s.unit.empty()) return std::nullopt;
            return s;
        });
}

std::vector<double> Catalog::effect_launch_periods(const std::string& effect_id) const {
    std::vector<double> out;
    if (effect_subclass(effect_id) != "CreatePersistent") return out;
    for (const std::string& pp : array_links("CEffect", effect_id, "PeriodicPeriodArray"))
        out.push_back(std::strtod(pp.c_str(), nullptr));
    return out;
}

std::optional<Catalog::PersistentSpec> Catalog::effect_persistent(const std::string& effect_id,
                                                                  int depth) const {
    if (depth > 32) return std::nullopt;
    const Entry* e = find("CEffect", effect_id);
    if (!e) return std::nullopt;
    if (e->tag == "CEffectCreatePersistent") {
        PersistentSpec s;
        s.count = int(scalar_num("CEffect", effect_id, "PeriodCount").value_or(0));
        if (auto pp = array_links("CEffect", effect_id, "PeriodicPeriodArray");
            !pp.empty() && !pp[0].empty())
            s.period = std::strtod(pp[0].c_str(), nullptr);
        else if (auto p = scalar_num("CEffect", effect_id, "Period"))
            s.period = *p;
        for (const std::string& pe : array_links("CEffect", effect_id, "PeriodicEffectArray"))
            if (!pe.empty())
                if (auto ar = area_damage_radius(pe, depth + 1)) {
                    s.amount = ar->first;
                    s.radius = ar->second;
                    s.affiliation = effect_search_affiliation(pe);
                    s.excludes_structure = effect_search_excludes_structure(pe);
                    s.rocks = effect_search_rocks(pe);
                    break;
                }
        if (s.amount == 0 && s.radius == 0)
            for (const XmlNode& n : resolved("CEffect", effect_id)) {
                if (n.name != "PeriodicEffectArray") continue;
                const std::string* pe = n.attr("value");
                if (!pe) pe = n.attr("Link");
                if (!pe || pe->empty()) continue;
                if (auto ar = area_damage_radius(*pe, depth + 1)) {
                    s.amount = ar->first;
                    s.radius = ar->second;
                    break;
                }
            }
        std::vector<double> offs;
        for (const std::string& off : array_links("CEffect", effect_id, "PeriodicOffsetArray")) {
            if (off.empty()) continue;
            char* end = nullptr;
            const double x = std::strtod(off.c_str(), &end);
            double y = 0.0;
            if (end && *end == ',') y = std::strtod(end + 1, nullptr);
            offs.push_back(x != 0.0 ? x : y);
        }
        if (offs.size() >= 2) {
            s.line_count = static_cast<int>(offs.size());
            s.line_first = *std::min_element(offs.begin(), offs.end());
            s.line_last = *std::max_element(offs.begin(), offs.end());
            s.line_step = (s.line_last - s.line_first) / (s.line_count - 1);
            for (const XmlNode& n : resolved("CEffect", effect_id))
                if (n.name == "WhichLocation")
                    if (const std::string* v = n.attr("Value"); v && *v == "SourcePoint")
                        s.line_from_source = true;
        }
        if (s.amount == 0 && s.radius == 0) return std::nullopt;
        return s;
    }
    for (const char* f : {"ImpactEffect", "InitialEffect", "FinalEffect", "ExpireEffect"})
        if (auto link = scalar("CEffect", effect_id, f); link && !link->empty())
            if (auto d = effect_persistent(*link, depth + 1)) return d;
    for (const char* f : {"EffectArray", "CaseArray"})
        for (const std::string& link : array_links("CEffect", effect_id, f))
            if (!link.empty())
                if (auto d = effect_persistent(link, depth + 1)) return d;
    return std::nullopt;
}

std::optional<double> Catalog::effect_vital_fraction(const std::string& effect_id,
                                                     const std::string& vital) const {
    const Entry* e = find("CEffect", effect_id);
    if (!e || e->tag != "CEffectModifyUnit") return std::nullopt;
    for (const XmlNode& va : resolved("CEffect", effect_id)) {
        if (va.name != "VitalArray" || va.attr_or("index", "") != vital) continue;
        if (const std::string* v = vital_attribute(va, "ChangeFraction")) return std::atof(v->c_str());
        for (const XmlNode& c : va.children)
            if (c.name == "ChangeFraction")
                if (const std::string* v = c.attr("value"); v && !v->empty())
                    return std::atof(v->c_str());
    }
    return std::nullopt;
}

bool Catalog::effect_flag_set(const std::string& id, const char* name) const {
    for (const core::XmlNode& c : resolved("CEffect", id))
        if (c.name == "Flags" && c.attr_or("index", "") == name && c.attr_or("value", "0") != "0")
            return true;
    return false;
}

std::optional<double> Catalog::apply_behavior_duration(const std::string& effect_id, int depth) const {
    return walk_effect_first<double>(
        effect_id, depth,
        [this](const std::string& id, const std::string& tag, int,
               bool& terminal) -> std::optional<double> {
            if (tag != "CEffectApplyBehavior") return std::nullopt;
            if (auto d = scalar_num("CEffect", id, "Duration"); d && *d > 0) {
                terminal = true;
                return *d;
            }
            return std::nullopt;
        });
}

std::optional<std::pair<double, double>> Catalog::area_damage_radius(const std::string& effect_id,
                                                                     int depth) const {
    return walk_effect_first<std::pair<double, double>>(
        effect_id, depth,
        [this](const std::string& id, const std::string& tag, int node_depth,
               bool& terminal) -> std::optional<std::pair<double, double>> {
            if (tag != "CEffectEnumArea") return std::nullopt;
            terminal = true;
            double radius = 0;
            std::string dmg_eff;
            for (const core::XmlNode& n : resolved("CEffect", id))
                if (n.name == "AreaArray") {
                    if (const std::string* r = n.attr("Radius")) radius = std::strtod(r->c_str(), nullptr);
                    if (const std::string* ef = n.attr("Effect"); ef && !ef->empty()) dmg_eff = *ef;
                }
            if (dmg_eff.empty()) return std::nullopt;
            std::optional<double> amt = effect_damage_f(dmg_eff);
            if (!amt)
                if (auto beh = effect_apply_behavior(dmg_eff, node_depth + 1))
                    if (auto pe = scalar("CBehavior", *beh, "PeriodicEffect"); pe && !pe->empty())
                        amt = effect_damage_f(*pe);
            if (amt) return std::make_pair(*amt, radius);
            return std::nullopt;
        });
}

std::optional<std::string> Catalog::damage_effect_id(const std::string& effect_id, int depth) const {
    return walk_damage_tree<std::string>(
        effect_id, depth,
        [](const std::string& id) -> std::optional<std::string> { return id; },
        [](std::string sub, const std::string&) -> std::string { return sub; });
}

std::vector<std::string> Catalog::switch_effects(const std::string& effect_id) const {
    std::vector<std::string> out;
    for (const core::XmlNode& n : resolved("CEffect", effect_id))
        if (n.name == "CaseArray")
            if (const std::string* e = n.attr("Effect"); e && !e->empty()) out.push_back(*e);
    static const bool kCaseDefaultOld = std::getenv("OMC_SWITCH_CASE_DEFAULT_OLD") != nullptr;
    if (auto d = scalar("CEffect", effect_id, kCaseDefaultOld ? "DefaultEffect" : "CaseDefault"); d && !d->empty())
        out.push_back(*d);
    return out;
}

}
