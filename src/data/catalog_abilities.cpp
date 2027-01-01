#include "omc/data/catalog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace omc::data {

using core::XmlNode;

bool Catalog::ability_flag(const std::string& abil_id, const std::string& flag) const {
    bool on = false;
    for (const core::XmlNode& n : resolved("CAbil", abil_id))
        if (n.name == "FlagArray" && n.attr_or("index", "") == flag)
            on = n.attr_or("value", "") == "1";
    return on;
}

std::vector<Catalog::CommandCardLayout>
Catalog::unit_command_cards(const std::string& unit_id) const {
    auto parse_int = [](const std::string& s) -> int {
        if (s.empty()) return -1;
        char* end = nullptr;
        long v = std::strtol(s.c_str(), &end, 10);
        return (end != s.c_str() && *end == '\0') ? static_cast<int>(v) : -1;
    };
    auto merge_attr = [](const core::XmlNode& n, const char* key, std::string& dst) {
        if (const std::string* v = n.attr(key)) {
            dst = *v;
            return;
        }
        for (const core::XmlNode& ch : n.children)
            if (ch.name == key) dst = ch.attr_or("value", dst);
    };

    std::vector<CommandCardLayout> out;
    const std::vector<NodeSlot> cards = resolve_node_slots("CUnit", unit_id, "CardLayouts");
    for (std::size_t ci = 0; ci < cards.size(); ++ci) {
        const NodeSlot& card = cards[ci];
        if (card.dead) continue;
        CommandCardLayout layout;
        layout.index = int(ci);
        struct Slot {
            std::vector<const core::XmlNode*> writes;
            bool dead = false;
        };
        std::vector<Slot> slots;
        long next_append = 0;
        for (const SlotWrite& w : card.writes) {
            merge_attr(*w.node, "CardId", layout.card_id);
            long counter = next_append;
            for (const core::XmlNode& b : w.node->children) {
                if (b.name != "LayoutButtons") continue;
                long key;
                bool has_index = false;
                long index = 0;
                if (const std::string* ix = b.attr("index")) {
                    char* end = nullptr;
                    long n = std::strtol(ix->c_str(), &end, 10);
                    if (end != ix->c_str() && *end == '\0') { has_index = true; index = n; }
                }
                if (has_index) key = index;
                else key = counter++;
                if (key < 0) key = 0;
                if (key > 65535) continue;
                if (key + 1 > next_append) next_append = key + 1;
                if (std::size_t(key) >= slots.size()) slots.resize(std::size_t(key) + 1);
                Slot& s = slots[std::size_t(key)];
                s.writes.push_back(&b);
                if (const std::string* rm = b.attr("removed"))
                    s.dead = (*rm != "0" && !rm->empty());
            }
        }
        for (std::size_t si = 0; si < slots.size(); ++si) {
            if (slots[si].dead || slots[si].writes.empty()) continue;
            CommandCardSlot cs;
            cs.index = int(si);
            std::string abil_cmd;
            std::string row, col, glossary;
            for (const core::XmlNode* b : slots[si].writes) {
                merge_attr(*b, "Type", cs.type);
                merge_attr(*b, "AbilCmd", abil_cmd);
                merge_attr(*b, "Face", cs.face);
                merge_attr(*b, "SubmenuCardId", cs.submenu_id);
                merge_attr(*b, "Requirements", cs.requirements);
                merge_attr(*b, "Row", row);
                merge_attr(*b, "Column", col);
                merge_attr(*b, "ShowInGlossary", glossary);
            }
            cs.row = parse_int(row);
            cs.col = parse_int(col);
            cs.glossary = glossary != "0" && glossary != "false";
            if (!abil_cmd.empty()) {
                const std::size_t comma = abil_cmd.find(',');
                cs.ability = comma == std::string::npos ? abil_cmd : abil_cmd.substr(0, comma);
                cs.command = comma == std::string::npos ? std::string() : abil_cmd.substr(comma + 1);
            }
            layout.slots.push_back(std::move(cs));
        }
        out.push_back(std::move(layout));
    }
    return out;
}

std::vector<std::pair<std::string, std::string>>
Catalog::unit_ability_commands(const std::string& unit_id) const {
    std::vector<std::pair<std::string, std::string>> out;
    for (const CommandCardLayout& card : unit_command_cards(unit_id))
        for (const CommandCardSlot& s : card.slots) {
            if (s.type != "AbilCmd" || s.ability.empty()) continue;
            bool dup = false;
            for (const auto& p : out)
                if (p.first == s.ability && p.second == s.command) { dup = true; break; }
            if (!dup) out.emplace_back(s.ability, s.command);
        }
    return out;
}

std::string Catalog::cabil_effect_link(const std::string& abil_id) const {
    std::string eff;
    for (const core::XmlNode& c : resolved("CAbil", abil_id))
        if (c.name == "Effect") {
            const std::string v = c.attr_or("value", "");
            if (!v.empty()) eff = v;
        }
    if (auto s = scalar("CAbil", abil_id, "Effect"); s && !s->empty()) eff = *s;
    if (!eff.empty()) return eff;

    const Entry* e = find("CAbil", abil_id);
    if (!e || (e->tag != "CAbilEffectTarget" && e->tag != "CAbilEffectInstant")) return {};
    const auto def = tag_default_scalar("CAbilEffect", "Effect");
    if (!def || def->empty()) return {};
    const std::string link = expand_id(*def, abil_id);
    return (!link.empty() && find("CEffect", link)) ? link : std::string{};
}

std::optional<std::string> Catalog::ability_set_id(const std::string& abil_id) const {
    auto v = scalar("CAbil", abil_id, "AbilSetId");
    if (!v || v->empty()) return std::nullopt;
    return v;
}

std::optional<std::string> Catalog::ability_redirect_target(const std::string& abil_id) const {
    const Entry* e = find("CAbil", abil_id);
    if (!e || e->tag.rfind("CAbilRedirect", 0) != 0) return std::nullopt;
    auto v = scalar("CAbil", abil_id, "Abil");
    if (!v || v->empty()) return std::nullopt;
    return v;
}

std::vector<Catalog::AbilityCardButton>
Catalog::unit_ability_card_buttons(const std::string& unit_id) const {
    std::vector<AbilityCardButton> out;
    for (const CommandCardLayout& card : unit_command_cards(unit_id))
        for (const CommandCardSlot& s : card.slots) {
            if (s.type != "AbilCmd" || s.ability.empty()) continue;
            bool dup = false;
            for (AbilityCardButton& e : out)
                if (e.ability == s.ability && e.command == s.command) {
                    e.glossary = e.glossary || s.glossary;
                    dup = true;
                    break;
                }
            if (dup) continue;
            AbilityCardButton e;
            e.ability = s.ability;
            e.command = s.command;
            e.face = s.face;
            e.row = s.row;
            e.col = s.col;
            e.card = card.index;
            e.glossary = s.glossary;
            out.push_back(std::move(e));
        }
    return out;
}

Catalog::AbilityAutocast Catalog::ability_autocast(const std::string& abil_id) const {
    AbilityAutocast a;
    for (const core::XmlNode& n : resolved("CAbil", abil_id)) {
        if (n.name != "Flags") continue;
        const std::string* idx = n.attr("index");
        if (!idx) continue;
        const std::string v = n.attr_or("value", "1");
        const bool on = !v.empty() && v != "0" && v != "false";
        if (*idx == "AutoCast") a.offered = on;
        else if (*idx == "AutoCastOn") a.on_by_default = on;
    }
    if (const Entry* e = find("CAbil", abil_id); e && e->tag == "CAbilSpecialize" && !std::getenv("OMC_MINE_RESTOCK_OLD"))
        for (const core::XmlNode& row : resolved("CAbil", abil_id))
            for (const core::XmlNode& n : row.children) {
                if (row.name != "InfoArray" || n.name != "Flags") continue;
                const bool on = n.attr_or("value", "1") != "0";
                if (n.attr_or("index", "") == "AutoCast") a.offered = on;
                else if (n.attr_or("index", "") == "AutoCastOn") a.on_by_default = on;
            }
    if (auto r = scalar_num("CAbil", abil_id, "AutoCastRange")) a.range = *r;
    else if (auto c = scalar_num("CAbil", abil_id, "Range")) a.range = *c;
    a.acquire_attackers = scalar_num("CAbil", abil_id, "AcquireAttackers").value_or(0.0) != 0.0;
    if (auto f = scalar("CAbil", abil_id, "AutoCastFilters"); f && !f->empty()) {
        const std::size_t semi = f->find(';');
        if (semi != std::string::npos && f->find("Enemy", semi) != std::string::npos)
            a.targets_allies = true;
    }
    return a;
}

bool Catalog::ability_automatic(const std::string& abil_id) const {
    bool automatic = false;
    for (const core::XmlNode& n : resolved("CAbil", abil_id)) {
        if (n.name != "Flags") continue;
        const std::string* idx = n.attr("index");
        if (!idx || *idx != "Automatic") continue;
        const std::string v = n.attr_or("value", "1");
        automatic = !v.empty() && v != "0" && v != "false";
    }
    return automatic;
}

bool Catalog::unit_has_worker_rally(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        const Entry* e = find("CAbil", ab);
        if (!e || e->tag != "CAbilRally") continue;
        for (const core::XmlNode& n : resolved("CAbil", ab))
            if (n.name == "InfoArray" && n.attr_or("UseFilters", "").compare(0, 6, "Worker") == 0) return true;
    }
    return false;
}

bool Catalog::rally_command_serves_workers(const std::string& abil_id, const std::string& command) const {
    if (command.empty()) return false;
    const std::string last(1, command.back());
    int row = 0;
    for (const core::XmlNode& n : resolved("CAbil", abil_id)) {
        if (n.name != "InfoArray") continue;
        ++row;
        const std::string index = n.attr_or("index", std::to_string(row - 1));
        const bool named = index == command || (!index.empty() && index.find_first_not_of("0123456789") == std::string::npos &&
                                                std::to_string(std::atoi(index.c_str()) + 1) == last);
        if (named && n.attr_or("UseFilters", "").compare(0, 6, "Worker") == 0) return true;
    }
    return false;
}

bool Catalog::unit_rally_exempt(const std::string& unit_id) const {
    const auto& all = ground().families_;
    auto fam = all.find("CAbil");
    if (fam == all.end()) return false;
    for (const auto& [abil_id, entry] : fam->second) {
        if (entry.tag != "CAbilRally") continue;
        int validated = 0, rejected = 0;
        for (const core::XmlNode& n : resolved("CAbil", abil_id)) {
            if (n.name != "InfoArray") continue;
            bool has = false, rejects = false;
            for (const core::XmlNode& c : n.children) {
                if (c.name != "UseValidators") continue;
                has = true;
                if (const std::string* v = c.attr("value"); v && unit_type_validator_rejects(*v, unit_id)) rejects = true;
            }
            if (!has) continue;
            ++validated;
            if (rejects) ++rejected;
        }
        if (validated > 0 && rejected == validated) return true;
    }
    return false;
}

bool Catalog::ability_transfers_selection(const std::string& abil_id) const {
    std::vector<std::string> stack = array_links("CAbil", abil_id, "EffectArray");
    std::vector<std::string> seen;
    while (!stack.empty()) {
        const std::string cur = std::move(stack.back());
        stack.pop_back();
        if (cur.empty() || std::find(seen.begin(), seen.end(), cur) != seen.end()) continue;
        seen.push_back(cur);
        if (effect_subclass(cur) == "ModifyUnit")
            for (const core::XmlNode& n : resolved("CEffect", cur))
                if (n.name == "SelectTransferUnit") return true;
        for (const std::string& c : effect_set_children(cur)) stack.push_back(c);
    }
    return false;
}

std::optional<std::array<int, 3>> Catalog::ability_rally_color(const std::string& ability_id) const {
    if (ability_id.empty()) return std::nullopt;
    for (const core::XmlNode& n : resolved("CAbil", ability_id)) {
        if (n.name != "OrderArray") continue;
        std::string v = n.attr_or("Color", "");
        if (v.empty())
            for (const core::XmlNode& ch : n.children)
                if (ch.name == "Color") { v = ch.attr_or("value", ""); break; }
        if (v.empty()) continue;
        int comp[4] = {255, 200, 200, 200};
        std::size_t i = 0;
        for (int k = 0; k < 4 && i <= v.size(); ++k) {
            const std::size_t c = v.find(',', i);
            try {
                comp[k] = std::stoi(v.substr(i, c == std::string::npos ? c : c - i));
            } catch (...) {   }
            if (c == std::string::npos) break;
            i = c + 1;
        }
        return std::array<int, 3>{comp[1], comp[2], comp[3]};
    }
    return std::nullopt;
}

std::string Catalog::unit_rally_ability(const std::string& unit_id) const {
    if (unit_id.empty()) return {};
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray")) {
        const Entry* e = find("CAbil", ab);
        if (e && e->tag == "CAbilRally") return ab;
    }
    return {};
}

bool Catalog::unit_carries_ability(const std::string& unit_id, const std::string& abil_id) const {
    const std::vector<std::string> own = array_links("CUnit", unit_id, "AbilArray");
    if (own.empty()) return true;
    return std::find(own.begin(), own.end(), abil_id) != own.end();
}

const std::vector<RangeRing>& Catalog::unit_range_rings(const std::string& unit_id) const {
    build_range_rings();
    static const std::vector<RangeRing> kNone;
    auto it = range_rings_.find(unit_id);
    return it == range_rings_.end() ? kNone : it->second;
}

const std::vector<double>& Catalog::minimap_range_rings(const std::string& unit_id) const {
    build_range_rings();
    static const std::vector<double> kNone;
    auto it = minimap_rings_.find(unit_id);
    return it == minimap_rings_.end() ? kNone : it->second;
}

std::optional<double> Catalog::ability_range_ring(const std::string& abil_id) const {
    build_range_rings();
    auto it = abil_rings_.find(abil_id);
    if (it == abil_rings_.end()) return std::nullopt;
    return it->second;
}

const std::set<std::string>& Catalog::carded_ability_commands() const {
    if (!carded_cmds_built_) {
        carded_cmds_built_ = true;
        for (const std::string& unit : ids("CUnit"))
            for (const AbilityCardButton& b : unit_ability_card_buttons(unit))
                carded_cmds_.insert(b.ability + "," + b.command);
    }
    return carded_cmds_;
}

bool Catalog::ability_disables_class(const std::string& abil, const std::string& cls) const {
    const Entry* e = find("CAbil", abil);
    if (!e) return false;
    int own = -1;
    for (const core::XmlNode& n : resolved("CAbil", abil))
        if (n.name == "AbilClassDisableArray" && n.attr_or("index", "") == cls) own = n.attr_or("value", "0") != "0";
    if (own >= 0) return own == 1;
    if (const std::vector<core::XmlNode>* d = tag_default_indexed_nodes(e->tag))
        for (const core::XmlNode& n : *d)
            if (n.name == "AbilClassDisableArray" && n.attr_or("index", "") == cls) own = n.attr_or("value", "0") != "0";
    return own == 1;
}

void Catalog::build_range_rings() const {
    if (range_rings_built_) return;
    range_rings_built_ = true;

    static const bool kMinimapRingOld = std::getenv("OMC_MINIMAP_RANGE_OLD") != nullptr;
    if (!kMinimapRingOld)
        for (const std::string& id : ids("CActorRange")) {
            bool on_minimap = false;
            double radius = 0.0;
            for (const XmlNode& n : resolved("CActorRange", id)) {
                if (n.name == "RangeFlags" && n.attr_or("index", "") == "Minimap") on_minimap = n.attr_or("value", "") == "1";
                if (n.name == "Range") radius = std::strtod(n.attr_or("value", "0").c_str(), nullptr);
            }
            if (!on_minimap || radius <= 0.0) continue;
            std::vector<std::string> minimap_behaviors;
            for (const ActorRule& r : actor_rules(id, "CActorRange"))
                if (r.head == "Behavior" && r.sub == "On" && r.verb == "Create" && r.args.empty() && r.target.empty() &&
                    !r.subject.empty() && r.subject.find('*') == std::string::npos)
                    minimap_behaviors.push_back(r.subject);
            if (minimap_behaviors.empty()) continue;
            for (const std::string& unit : ids("CUnit"))
                for (const std::string& b : array_links("CUnit", unit, "BehaviorArray"))
                    if (std::find(minimap_behaviors.begin(), minimap_behaviors.end(), b) != minimap_behaviors.end()) {
                        minimap_rings_[unit].push_back(radius);
                        break;
                    }
        }

    static const bool kRingFamilyOld = std::getenv("OMC_RANGE_RINGS_OLD") != nullptr;
    std::vector<std::string> actor_fams;
    if (kRingFamilyOld) actor_fams.push_back("CActor");
    else
        for (const auto& kv : ground().families_)
            if (kv.first.rfind("CActor", 0) == 0) actor_fams.push_back(kv.first);
    std::sort(actor_fams.begin(), actor_fams.end());
    auto fam_of = [&](const std::string& id) -> const std::string* {
        for (const std::string& f : actor_fams)
            if (find(f, id)) return &f;
        return nullptr;
    };
    auto find_actor = [&](const std::string& id) -> const Entry* {
        const std::string* f = fam_of(id);
        return f ? find(*f, id) : nullptr;
    };
    auto in_placement_chain = [&](const std::string& actor_id) {
        std::string cur = actor_id;
        for (int hops = 0; hops < 16 && !cur.empty(); ++hops) {
            if (cur == "PlacementModel") return true;
            const Entry* e = find_actor(cur);
            if (!e) return false;
            cur = e->parent;
        }
        return false;
    };
    auto field = [&](const std::string& id, const char* name, const char* key) -> std::string {
        const std::string* f = fam_of(id);
        if (!f) return std::string();
        const auto& kids = resolved(*f, id);
        std::string v;
        for (const XmlNode& n : kids)
            if (n.name == name)
                if (const std::string* a = n.attr(key)) v = *a;
        if (v.empty()) return v;
        v = expand_entry_tokens(*f, id, v);
        return v.find("##") == std::string::npos ? v : std::string();
    };

    std::unordered_set<std::string> placement_rings;
    std::vector<std::string> actors;
    for (const std::string& f : actor_fams)
        for (const std::string& id : ids(f)) actors.push_back(id);
    for (const std::string& id : actors) {
        const Entry* e = find_actor(id);
        if (!e) continue;
        const bool placement_parent = in_placement_chain(id);
        for (const XmlNode& n : e->own) {
            if (n.name != "On") continue;
            const std::string terms = n.attr_or("Terms", "");
            const std::string send = n.attr_or("Send", "");
            if (terms.rfind("ActorCreation", 0) != 0 || send.rfind("Create ", 0) != 0) continue;
            if (!placement_parent && terms.find("Placement") == std::string::npos) continue;
            const std::string ring = send.substr(7);
            const Entry* r = find_actor(ring);
            if (r && r->tag == "CActorRange") placement_rings.insert(ring);
        }
    }

    for (const std::string& id : actors) {
        const Entry* e = find_actor(id);
        if (!e || e->tag != "CActorRange") continue;
        const std::string& afam = *fam_of(id);
        const std::string weapon = field(id, "Weapon", "value");
        const std::string abil = field(id, "Abil", "Link");
        const std::string sight = field(id, "Sight", "value");
        const std::string own_range = field(id, "Range", "value");
        double radius = 0;
        if (!own_range.empty()) radius = std::strtod(own_range.c_str(), nullptr);
        else if (!weapon.empty()) radius = std::strtod(scalar("CWeapon", weapon, "Range").value_or("0").c_str(), nullptr);
        else if (!abil.empty()) radius = std::strtod(scalar("CAbil", abil, "Range").value_or("0").c_str(), nullptr);
        else if (!sight.empty()) radius = std::strtod(scalar("CUnit", sight, "Sight").value_or("0").c_str(), nullptr);
        if (radius <= 0) continue;

        std::vector<std::string> selected_units;
        bool targeting = false;
        for (const XmlNode& n : resolved(afam, id)) {
            if (n.name != "On") continue;
            const std::string terms = expand_entry_tokens(afam, id, n.attr_or("Terms", ""));
            const std::string send = n.attr_or("Send", "");
            if (terms.rfind("SelectionLocalUpdate.", 0) == 0 && (send == "Create" || send == "SetVisibility 1")) {
                const std::size_t a = 21, b = terms.find('.', a);
                if (b != std::string::npos && terms.compare(b, 6, ".Start") == 0) {
                    const std::string unit = terms.substr(a, b - a);
                    if (unit != "*") selected_units.push_back(unit);
                }
            }
            if (terms.rfind("Abil.", 0) == 0 && terms.size() > 14 &&
                terms.compare(terms.size() - 9, 9, ".TargetOn") == 0 && send == "Create")
                targeting = true;
        }
        if (targeting && !abil.empty()) abil_rings_[abil] = radius;

        RangeRing ring;
        ring.radius = radius;
        ring.source = id;
        const bool placed = placement_rings.count(id) != 0;
        for (const std::string& unit : selected_units) {
            std::vector<RangeRing>& rs = range_rings_[unit];
            bool same = false;
            for (RangeRing& r : rs)
                if (r.source == id || (r.on_selection && std::fabs(r.radius - radius) < 1e-6)) {
                    r.on_selection = true;
                    same = true;
                }
            if (same) continue;
            RangeRing r = ring;
            r.on_selection = true;
            rs.push_back(r);
        }
        if (placed) {
            for (const std::string& unit : ids("CUnit")) {
                bool owns = false;
                if (!weapon.empty()) {
                    for (const std::string& w : equipped_weapons(unit, true))
                        if (w == weapon) { owns = true; break; }
                } else if (!abil.empty()) {
                    owns = unit_carries_ability(unit, abil);
                }
                if (!owns) continue;
                std::vector<RangeRing>& rs = range_rings_[unit];
                bool merged = false;
                for (RangeRing& r : rs)
                    if (r.source == id) { r.on_placement = true; merged = true; }
                if (!merged) {
                    RangeRing r = ring;
                    r.on_placement = true;
                    rs.push_back(r);
                }
            }
        }
    }
}

}
