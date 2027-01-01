#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <memory>
#include <string>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/environment.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/command_gate.hpp"
#include "omc/script/script_math.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/lifted_marks.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

std::int64_t pack_color(double r, double g, double b, double a) {
    auto c = [](double v) {
        const double k = std::clamp(v, 0.0, 100.0);
        return std::max<std::int64_t>(0, script::whole_number(k * 100.0));
    };
    return (std::int64_t(1) << 60) | (c(r) << 42) | (c(g) << 28) | (c(b) << 14) | c(a);
}

double color_part(std::int64_t v, int k) {
    const int shift = k == 0 ? 42 : k == 1 ? 28 : k == 2 ? 14 : 0;
    return double((v >> shift) & 0x3FFF) / 100.0;
}

std::int64_t parse_date_time(const std::string& s) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0;
    if (std::sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &sec) < 3 &&
        std::sscanf(s.c_str(), "%d/%d/%d %d:%d:%d", &mo, &d, &y, &h, &mi, &sec) < 3)
        return 0;
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    const int m = mo <= 2 ? mo + 9 : mo - 3;
    const int yy = mo <= 2 ? y - 1 : y;
    const std::int64_t era = yy / 400;
    const std::int64_t yoe = yy - era * 400;
    const std::int64_t doy = (153 * m + 2) / 5 + d - 1;
    const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const std::int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + h * 3600 + mi * 60 + sec;
}

}

int MissionScript::conversation_value(const std::string& key) const {
    auto it = conv_values_.find(key);
    return it == conv_values_.end() ? 0 : it->second;
}

int MissionScript::conversation_played(const std::string& id) const {
    auto it = conv_nodes_.find(id);
    return it == conv_nodes_.end() ? 0 : it->second;
}

void MissionScript::bind_progress() {
    const char* old = std::getenv("OMC_STORY_PROGRESS_OLD");
    if (old && *old && *old != '0') return;
    script::Vm& vm = rt_.vm();
    auto store = [this](std::int64_t h) -> BankStore* {
        const BankObj* b = rt_.vm().as<BankObj>(h);
        if (!b) return nullptr;
        auto it = banks_.find(b->key);
        return it == banks_.end() ? nullptr : &it->second;
    };
    auto of_state = [](const std::string& key, const std::string& state) {
        return key == state || (key.size() > state.size() && key[state.size()] == '|' && key.compare(0, state.size(), state) == 0);
    };
    auto save_int = [](BankStore& b, const std::string& section, const std::string& key, int v) {
        BankStoreValue* x = b.value(section, key, true);
        *x = BankStoreValue{};
        x->i = v;
    };
    auto saved_int = [](BankStore& b, const std::string& section, const std::string& key, int& v) {
        const BankStoreValue* x = b.value(section, key, false);
        if (x) v = int(x->i);
        return x != nullptr;
    };
    auto drop = [](BankStore& b, const std::string& section, const std::function<bool(const std::string&)>& hit) {
        auto* keys = b.section(section, false);
        if (!keys) return;
        keys->erase(std::remove_if(keys->begin(), keys->end(), [&](const auto& k) { return hit(k.first); }), keys->end());
    };
    vm.bind_since(script::kRunVersion, "ConversationDataSaveStateValues", [this, store, of_state, save_int, drop](NativeCall& c) {
        BankStore* b = store(c.i(1));
        if (!b) return Value{};
        const std::string state = c.s(0), section = c.s(2);
        std::map<std::string, int> values;
        for (const auto& [k, v] : conv_values_)
            if (of_state(k, state)) values.emplace(k, v);
        drop(*b, section, [&](const std::string& k) { return of_state(k, state); });
        for (const auto& [k, v] : values) save_int(*b, section, k, v);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "ConversationDataLoadStateValues", [this, store, of_state](NativeCall& c) {
        BankStore* b = store(c.i(1));
        auto* keys = b ? b->section(c.s(2), false) : nullptr;
        if (!keys) return Value{};
        const std::string state = c.s(0);
        for (const auto& [k, v] : *keys)
            if (of_state(k, state)) conv_values_[k] = int(v.i);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "ConversationDataSaveStateValue", [this, store, save_int](NativeCall& c) {
        if (BankStore* b = store(c.i(1))) save_int(*b, c.s(2), c.s(0), conversation_value(c.s(0)));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "ConversationDataLoadStateValue", [this, store, saved_int](NativeCall& c) {
        BankStore* b = store(c.i(1));
        int v = 0;
        if (b && saved_int(*b, c.s(2), c.s(0), v)) conv_values_[c.s(0)] = v;
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "ConversationDataResetStateValues", [this, of_state](NativeCall& c) {
        const std::string state = c.s(0);
        for (auto it = conv_values_.begin(); it != conv_values_.end();)
            it = of_state(it->first, state) ? conv_values_.erase(it) : std::next(it);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "ConversationDataSaveNodeState", [this, store, save_int, drop](NativeCall& c) {
        BankStore* b = store(c.i(1));
        if (!b) return Value{};
        const std::string key = "node:" + c.s(0), section = c.s(2);
        if (const int n = conversation_played(c.s(0))) save_int(*b, section, key, n);
        else drop(*b, section, [&](const std::string& k) { return k == key; });
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "ConversationDataLoadNodeState", [this, store, saved_int](NativeCall& c) {
        BankStore* b = store(c.i(1));
        int n = 0;
        if (b && saved_int(*b, c.s(2), "node:" + c.s(0), n) && n > 0) conv_nodes_[c.s(0)] = n;
        else conv_nodes_.erase(c.s(0));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "ConversationDataResetNodeState", [this](NativeCall& c) {
        conv_nodes_.erase(c.s(0));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "SetNextMissionDifficulty", [this](NativeCall& c) {
        next_difficulty_ = int(c.i(1));
        rt_.log("transition", "next difficulty " + std::to_string(next_difficulty_));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "BankReload", [this, store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        if (!b) return Value{};
        std::string xml;
        const auto saved = saved_banks_.find(bank_file_name(b->name, b->player));
        if (saved != saved_banks_.end()) xml = saved->second;
        if (saved != saved_banks_.end() || read_bank(b->name, b->player, xml)) {
            b->exists = b->from_xml(xml);
            if (!b->exists) b->sections.clear();
        }
        return Value{};
    });
}

void MissionScript::bind_conversation_data() {
    script::Vm& vm = rt_.vm();
    auto text_of = [this](const std::string& key) {
        const std::string* t = rt_.external(key);
        return Value::of_string(t ? *t : key);
    };
    auto idx = [this](NativeCall& c) -> const ConversationIndex* {
        return conv_ ? conv_->index(c.s(0)) : nullptr;
    };

    vm.bind("ConversationDataStateIndexCount", [this](NativeCall& c) {
        return Value::of_int(conv_ ? std::int64_t(conv_->index_count(c.s(0))) : 0);
    });
    vm.bind("ConversationDataStateIndex", [this](NativeCall& c) {
        return Value::of_string(conv_ ? conv_->index_key(c.s(0), int(c.i(1))) : std::string());
    });
    vm.bind("ConversationDataStateName", [idx, text_of](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        return x ? text_of(x->name) : Value::of_string("");
    });
    vm.bind("ConversationDataStateText", [idx, text_of](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        if (x)
            for (const auto& [id, key] : x->text)
                if (id == c.s(1) && !key.empty()) return text_of(key);
        return Value::of_string("");
    });
    vm.bind("ConversationDataStateFixedValue", [idx](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        if (x)
            for (const auto& [id, v] : x->value)
                if (id == c.s(1)) return Value::of_fixed(v);
        return Value::of_fixed(0);
    });
    vm.bind("ConversationDataStateImagePath", [idx](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        return Value::of_string(x ? x->image_path : std::string());
    });
    vm.bind("ConversationDataStateImageEdge", [idx](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        return Value::of_int(x ? x->image_edge : 0);
    });
    vm.bind("ConversationDataStateAttachPoint", [idx](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        return Value::of_string(x ? x->attach_point : std::string());
    });
    vm.bind("ConversationDataStateMoviePath", [idx](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        return Value::of_string(x ? x->movie_path : std::string());
    });
    auto info_string = [idx](std::vector<std::pair<std::string, std::string>> ConversationIndex::*list) {
        return [idx, list](NativeCall& c) {
            const ConversationIndex* x = idx(c);
            if (x)
                for (const auto& [id, v] : x->*list)
                    if (id == c.s(1)) return Value::of_string(v);
            return Value::of_string("");
        };
    };
    vm.bind("ConversationDataStateUpgrade", info_string(&ConversationIndex::upgrade));
    vm.bind("ConversationDataStateModel", info_string(&ConversationIndex::model));
    vm.bind("ConversationDataStateAbilCmd", [this, idx](NativeCall& c) {
        const ConversationIndex* x = idx(c);
        if (x)
            for (const ConversationIndex::AbilCmd& a : x->abilcmd)
                if (a.id == c.s(1)) {
                    auto o = std::make_unique<script::AbilCmdObj>();
                    o->ability = a.abil;
                    o->index = a.cmd;
                    return Value::of_handle(rt_.vm().add_object(std::move(o)));
                }
        return Value{};
    });
    vm.bind("ConversationDataStateGetValue", [this](NativeCall& c) { return Value::of_int(conversation_value(c.s(0))); });
    vm.bind("ConversationDataStateSetValue", [this](NativeCall& c) {
        const std::string key = c.s(0);
        const int v = int(c.i(1));
        const int before = conversation_value(key);
        conv_values_[key] = v;
        if (before != v) {
            script::EventContext ev;
            rt_.fire("ConversationStateChanged",
                     [key](const script::EventReg& r) {
                         return r.args.size() < 2 || r.args[1].str().empty() || r.args[1].str() == key;
                     },
                     ev);
        }
        return Value{};
    });
    vm.bind("ConversationDataSaveNodeState", [](NativeCall&) { return Value{}; });
}

static std::string script_set_mark(int player) { return "S|" + std::to_string(player) + "|"; }

void MissionScript::open_suppressed(int player) {
    if (!cat_ || rules::suppressed_commands_old() || player < 0 || world_.restrictions_off(player)) return;
    if (!suppressed_) suppressed_ = std::make_unique<std::vector<rules::SuppressedCommand>>(rules::suppressed_commands(*cat_));
    const std::string mark = script_set_mark(player);
    std::set<std::string> by_script;
    for (auto it = tech_disallowed_.lower_bound(mark); it != tech_disallowed_.end() && it->compare(0, mark.size(), mark) == 0; ++it)
        by_script.insert(it->substr(mark.size()));
    rules::open_needed_commands(world_, *suppressed_, player, by_script);
}

void MissionScript::bind_tech_tree() {
    script::Vm& vm = rt_.vm();
    auto ability_key = [this](NativeCall& c) {
        const script::AbilCmdObj* a = rt_.vm().as<script::AbilCmdObj>(c.i(1));
        return std::to_string(c.i(0)) + "|" + (a ? a->ability : std::string()) + "|" +
               std::to_string(a ? a->index : 0);
    };
    vm.bind("TechTreeAbilityAllow", [this, ability_key](NativeCall& c) {
        const std::string k = ability_key(c);
        if (c.b(2)) tech_disallowed_.erase(k);
        else tech_disallowed_.insert(k);
        if (const script::AbilCmdObj* a = rt_.vm().as<script::AbilCmdObj>(c.i(1)))
        {
            const int player = world_player(int(c.i(0)));
            rules::set_command_allowed(world_, player, a->ability, int(a->index), c.b(2));
            if (!rules::suppressed_commands_old()) {
                tech_disallowed_.insert(script_set_mark(player) + rules::gated_command(a->ability, int(a->index)));
                open_suppressed(player);
            }
        }
        return Value{};
    });
    vm.bind("TechTreeAbilityIsAllowed", [this, ability_key](NativeCall& c) {
        const script::AbilCmdObj* a = rt_.vm().as<script::AbilCmdObj>(c.i(1));
        if (a && !rules::suppressed_commands_old() && !world_.unit_allowed(world_player(int(c.i(0))), rules::gated_command(a->ability, int(a->index)))) return Value::of_bool(false);
        return Value::of_bool(tech_disallowed_.count(ability_key(c)) == 0);
    });
    vm.bind("TechTreeAbilityCount", [this, ability_key](NativeCall& c) {
        const script::AbilCmdObj* a = rt_.vm().as<script::AbilCmdObj>(c.i(1));
        note_unsupported("TechTreeAbilityCount " + (a ? a->ability + "," + std::to_string(a->index) : std::string("-")) +
                         " count type " + std::to_string(c.argc > 2 ? c.i(2) : 0));
        static const bool old = [] {
            const char* e = std::getenv("OMC_SCRIPT_ABILITY_COUNT_OLD");
            return e && *e && *e != '0';
        }();
        if (!old && !rt_.vm().first_run_version()) return Value::of_int(a && tech_disallowed_.count(ability_key(c)) == 0 ? 1 : 0);
        return Value::of_int(0);
    });
    static const bool tech_unit_old = [] {
        const char* e = std::getenv("OMC_TECH_UNIT_OLD");
        return e && *e && *e != '0';
    }();
    if (!tech_unit_old) {
        vm.bind("TechTreeUnitAllow", [this](NativeCall& c) {
            world_.set_unit_allowed(world_player(int(c.i(0))), c.s(1), c.b(2));
            return Value{};
        });
        vm.bind("TechTreeBehaviorAllow", [this](NativeCall& c) {
            const std::string k = "B|" + std::to_string(world_player(int(c.i(0)))) + "|" + c.s(1);
            if (c.b(2)) tech_disallowed_.erase(k);
            else tech_disallowed_.insert(k);
            return Value{};
        });
        vm.bind("TechTreeUnitCount", [this](NativeCall& c) {
            const int wp = world_player(int(c.i(0)));
            const std::string type = c.s(1);
            const std::int64_t mode = c.i(2);
            std::int64_t complete = 0, building = 0, queued = 0;
            for (const sim::Unit& u : world_.units()) {
                if (!u.alive || u.player != wp || u.catalog_id != type) continue;
                if (u.constructing) ++building;
                else ++complete;
            }
            std::unordered_map<std::string, int> pending;
            world_.pending_by_type(wp, pending);
            if (auto it = pending.find(type); it != pending.end()) queued = it->second;
            switch (mode) {
                case 0: return Value::of_int(queued);
                case 1: return Value::of_int(queued + building + complete);
                case 2: return Value::of_int(building);
                case 3: return Value::of_int(building + complete);
                case 4: return Value::of_int(complete);
                case 5: return Value::of_int(queued + building);
                default: return Value::of_int(0);
            }
        });
        vm.bind("PlayerPauseAllCharges", [this](NativeCall& c) {
            world_.set_charges_paused(world_player(int(c.i(0))), c.b(1));
            return Value{};
        });
        vm.bind("PlayerPauseAllCooldowns", [this](NativeCall& c) {
            world_.set_cooldowns_paused(world_player(int(c.i(0))), c.b(1));
            return Value{};
        });
    }
    vm.bind("TechTreeUpgradeAddLevel", [this](NativeCall& c) {
        const int level = upgrade_levels_[std::to_string(c.i(0)) + "|" + c.s(1)] += int(c.i(2));
        const int owner = world_player(int(c.i(0)));
        static const bool old = std::getenv("OMC_SCRIPT_UPGRADE_OLD") != nullptr;
        if (old || owner < 0 || c.s(1).empty()) return Value{};
        if (!native_switch("OMC_UPGRADE_LEVELS_OLD")) {
            for (std::int64_t n = c.i(2); n > 0; --n) sim::RuleAccess::add_upgrade_level(world_, owner, c.s(1));
            for (std::int64_t n = c.i(2); n < 0 && sim::RuleAccess::take_upgrade_level(world_, owner, c.s(1)); ++n) {}
            return Value{};
        }
        if (level > 0) world_.grant_upgrade(owner, c.s(1));
        return Value{};
    });
    vm.bind("TechTreeUpgradeCount", [this](NativeCall& c) {
        auto it = upgrade_levels_.find(std::to_string(c.i(0)) + "|" + c.s(1));
        return Value::of_int(it == upgrade_levels_.end() ? 0 : it->second);
    });
}

void MissionScript::bind_vision() {
    script::Vm& vm = rt_.vm();
    vm.bind("VisRevealerCreate", [this](NativeCall& c) {
        revealers_.push_back({int(c.i(0)), c.i(1), true, false});
        return Value::of_int(std::int64_t(revealers_.size()));
    });
    vm.bind("VisRevealerLastCreated", [this](NativeCall&) { return Value::of_int(std::int64_t(revealers_.size())); });
    vm.bind("VisRevealerEnable", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id >= 1 && id <= std::int64_t(revealers_.size())) revealers_[std::size_t(id - 1)].enabled = c.b(1);
        return Value{};
    });
    vm.bind("VisRevealerDestroy", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id >= 1 && id <= std::int64_t(revealers_.size())) revealers_[std::size_t(id - 1)].destroyed = true;
        return Value{};
    });
    vm.bind("VisRevealerUpdate", [](NativeCall&) { return Value{}; });
}

void MissionScript::bind_small_values() {
    script::Vm& vm = rt_.vm();
    vm.bind("GameMapIsBlizzard", [this](NativeCall&) { return Value::of_bool(map_from_install_); });

    vm.bind("Color", [](NativeCall& c) { return Value::of_handle(pack_color(c.f(0), c.f(1), c.f(2), 0)); });
    if (!native_switch("OMC_COLOR_INDEX_OLD"))
        vm.bind_since(script::kRunVersion, "ColorFromIndex", [this](NativeCall& c) {
            const std::int64_t slot = c.i(0), kind = c.i(1);
            if (kind < 0 || kind > 1) {
                note_unsupported("ColorFromIndex type " + std::to_string(kind));
                return Value{};
            }
            if (cat_)
                for (const data::TeamColor& t : data::team_colors(*cat_))
                    if (t.slot == slot) {
                        const float* rgb = kind == 0 ? t.diffuse : t.emissive;
                        return Value::of_handle(pack_color(rgb[0] * 100.0, rgb[1] * 100.0, rgb[2] * 100.0, 0));
                    }
            return Value{};
        });
    vm.bind("ColorWithAlpha", [](NativeCall& c) {
        return Value::of_handle(pack_color(c.f(0), c.f(1), c.f(2), c.f(3)));
    });
    vm.bind("ColorGetComponent", [](NativeCall& c) { return Value::of_fixed(color_part(c.i(0), int(c.i(1)))); });

    vm.bind("DataTableInstanceSetInt", [this](NativeCall& c) {
        table_instance_[{c.i(0), c.s(1)}] = c.i(2);
        return Value{};
    });
    vm.bind("DataTableInstanceGetInt", [this](NativeCall& c) {
        auto it = table_instance_.find({c.i(0), c.s(1)});
        return Value::of_int(it == table_instance_.end() ? 0 : it->second);
    });
    vm.bind("UnitLootDropPoint", [this](NativeCall& c) {
        rt_.log("loot", c.s(2));
        return Value{};
    });
    vm.bind("UnitSetInfoButtonTooltip", [](NativeCall&) { return Value{}; });
    vm.bind("UnitClearInfoButtonTooltip", [](NativeCall&) { return Value{}; });
    vm.bind("StringToDateTime", [](NativeCall& c) { return Value::of_handle(parse_date_time(c.s(0))); });
}

void MissionScript::bind_regions() {
    script::Vm& vm = rt_.vm();
    auto new_region = [this](formats::MapRegion r) {
        auto o = std::make_unique<RegionObj>();
        o->region = std::move(r);
        return Value::of_handle(rt_.vm().add_object(std::move(o)));
    };
    auto circle = [](double x, double y, double radius, bool negative) {
        formats::RegionShape s;
        s.kind = formats::RegionShape::Kind::Circle;
        s.cx = float(x);
        s.cy = float(y);
        s.radius = float(radius);
        s.negative = negative;
        return s;
    };
    auto rect = [](double x0, double y0, double x1, double y1, bool negative) {
        formats::RegionShape s;
        s.kind = formats::RegionShape::Kind::Rect;
        s.x0 = float(std::min(x0, x1));
        s.y0 = float(std::min(y0, y1));
        s.x1 = float(std::max(x0, x1));
        s.y1 = float(std::max(y0, y1));
        s.negative = negative;
        return s;
    };
    vm.bind("RegionEmpty", [new_region](NativeCall&) { return new_region(formats::MapRegion{}); });
    vm.bind("RegionCircle", [this, new_region, circle](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(0));
        formats::MapRegion r;
        if (p) r.shapes.push_back(circle(p->x, p->y, c.f(1), false));
        return new_region(std::move(r));
    });
    vm.bind("RegionRect", [new_region, rect](NativeCall& c) {
        formats::MapRegion r;
        r.shapes.push_back(rect(c.f(0), c.f(1), c.f(2), c.f(3), false));
        return new_region(std::move(r));
    });
    vm.bind("RegionAddRect", [this, rect](NativeCall& c) {
        if (RegionObj* o = rt_.vm().as<RegionObj>(c.i(0)))
            o->region.shapes.push_back(rect(c.f(2), c.f(3), c.f(4), c.f(5), !c.b(1)));
        return Value{};
    });
    vm.bind("RegionAddCircle", [this, circle](NativeCall& c) {
        RegionObj* o = rt_.vm().as<RegionObj>(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(2));
        if (o && p) o->region.shapes.push_back(circle(p->x, p->y, c.f(3), !c.b(1)));
        return Value{};
    });
    vm.bind("RegionAddRegion", [this](NativeCall& c) {
        RegionObj* o = rt_.vm().as<RegionObj>(c.i(0));
        const RegionObj* add = rt_.vm().as<RegionObj>(c.i(1));
        if (o && add)
            for (const formats::RegionShape& s : add->region.shapes) o->region.shapes.push_back(s);
        return Value{};
    });
    auto bound = [this](bool max) {
        return [this, max](NativeCall& c) {
            const RegionObj* o = rt_.vm().as<RegionObj>(c.i(0));
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            if (o && o->entire_map) {
                x1 = float(world_.nav().width());
                y1 = float(world_.nav().height());
            } else if (o) {
                o->region.bounds(x0, y0, x1, y1);
            }
            return Value::of_handle(max ? rt_.make_point(x1, y1) : rt_.make_point(x0, y0));
        };
    };
    vm.bind("RegionGetBoundsMin", bound(false));
    vm.bind("RegionGetBoundsMax", bound(true));
    vm.bind("RegionRandomPoint", [this](NativeCall& c) {
        const RegionObj* o = rt_.vm().as<RegionObj>(c.i(0));
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (o && o->entire_map) {
            x1 = float(world_.nav().width());
            y1 = float(world_.nav().height());
        } else if (!o || !o->region.bounds(x0, y0, x1, y1)) {
            return Value::of_handle(rt_.make_point(0, 0));
        }
        for (int k = 0; k < 64; ++k) {
            const double fx = double(rt_.random_next() % 100000) / 100000.0;
            const double fy = double(rt_.random_next() % 100000) / 100000.0;
            const double x = x0 + (x1 - x0) * fx, y = y0 + (y1 - y0) * fy;
            if (o->entire_map || o->region.contains(float(x), float(y))) return Value::of_handle(rt_.make_point(x, y));
        }
        return Value::of_handle(rt_.make_point(0.5 * (x0 + x1), 0.5 * (y0 + y1)));
    });
}

void MissionScript::bind_victory_panel() {
    script::Vm& vm = rt_.vm();
    auto players_of = [this](std::int64_t pg) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(pg);
        return g ? g->players : std::vector<int>{};
    };
    auto victory_frame = [this]() -> std::int64_t {
        const script::Value* v = rt_.vm().global("c_syncFrameTypeVictoryPanel");
        return v && v->i > 0 ? v->i : 12;
    };
    vm.bind("UISetFrameVisible", [this, players_of, victory_frame](NativeCall& c) {
        const std::vector<int> ps = players_of(c.i(0));
        const char* old = std::getenv("OMC_VICTORY_PANEL_OLD");
        for (int p : ps) set_ui_frame_visible(p, c.i(1), c.b(2));
        if (c.b(2) && !ps.empty() && c.i(1) == victory_frame() && !(old && *old && *old != '0')) {
            victory_panel_.shown = true;
            if (game_over_player_ < 0) {
                game_over_player_ = ps.front() == 0 && ps.size() > 1 ? ps[1] : ps.front();
                const script::Value* win = rt_.vm().global("c_gameOverVictory");
                game_over_type_ = int(win ? win->i : 1);
                rt_.log("game_over", "victory panel p" + std::to_string(game_over_player_));
            }
        }
        return Value{};
    });
    auto panel_text = [this](const char* native, const char* key) {
        rt_.vm().bind(native, [this, key](NativeCall& c) {
            victory_panel_.text[key] = c.s(0);
            return Value{};
        });
    };
    {
        const char* e = std::getenv("OMC_CAMPAIGN_TRANSITION_OLD");
        if (!(e && *e && *e != '0')) {
            rt_.vm().bind("GameIsTransitionMap", [this](NativeCall&) {
                static const bool old = std::getenv("OMC_TRANSITION_MAP_OLD") != nullptr;
                return Value::of_bool(map_from_install_ && !old);
            });
            rt_.vm().bind("PlayerHasLicense", [this](NativeCall& c) {
                static const bool old = std::getenv("OMC_FULL_CAMPAIGN_OLD") != nullptr;
                const Value* first = rt_.vm().global("c_playerLicenseLibertyFull");
                return Value::of_bool(!old && first && first->i == c.i(1));
            });
            rt_.vm().bind("GameSetNextMap", [this](NativeCall& c) {
                transition_.next_map = c.s(0);
                rt_.log("transition", "next map " + transition_.next_map);
                return Value{};
            });
            rt_.vm().bind("UISetNextLoadingScreen", [this](NativeCall& c) {
                transition_.loading_image = c.s(0);
                transition_.loading_title = c.s(1);
                transition_.loading_subtitle = c.s(2);
                transition_.loading_body = c.s(3);
                transition_.loading_help = c.s(4);
                return Value{};
            });
        }
    }
    panel_text("VictoryPanelSetVictoryText", "VictoryText");
    panel_text("VictoryPanelSetMissionTitle", "MissionTitle");
    panel_text("VictoryPanelSetMissionText", "MissionText");
    panel_text("VictoryPanelSetMissionTimeTitle", "MissionTimeTitle");
    panel_text("VictoryPanelSetMissionTimeText", "MissionTimeText");
    panel_text("VictoryPanelSetRewardTitle", "RewardTitle");
    panel_text("VictoryPanelSetRewardText", "RewardText");
    panel_text("VictoryPanelSetAchievementsTitle", "AchievementsTitle");
    panel_text("VictoryPanelSetStatisticsTitle", "StatisticsTitle");
    panel_text("VictoryPanelSetCustomStatisticText", "CustomStatisticText");
    panel_text("VictoryPanelSetCustomStatisticValue", "CustomStatisticValue");
    panel_text("VictoryPanelSetPlanetModelLink", "PlanetModel");
    panel_text("VictoryPanelSetBackgroundFilePath", "Background");
    panel_text("VictoryPanelSetSummaryBackgroundFilePath", "SummaryBackground");
    vm.bind("VictoryPanelSetRewardCredits", [this](NativeCall& c) {
        victory_panel_.credits = int(c.i(0));
        victory_panel_.text["RewardCredits"] = std::to_string(c.i(0));
        return Value{};
    });
    vm.bind("VictoryPanelAddCustomStatisticLine", [this](NativeCall& c) {
        victory_panel_.stats.emplace_back(c.s(0), c.s(1));
        return Value{};
    });
    vm.bind("VictoryPanelClearCustomStatisticTable", [this](NativeCall&) {
        victory_panel_.stats.clear();
        std::fill(victory_panel_.tracked_at.begin(), victory_panel_.tracked_at.end(), 0);
        return Value{};
    });
    vm.bind("VictoryPanelAddTrackedStatistic", [this](NativeCall& c) {
        victory_panel_.tracked.push_back(c.s(0));
        victory_panel_.tracked_at.push_back(int(victory_panel_.stats.size()));
        return Value{};
    });
    vm.bind("VictoryPanelAddAchievement", [this](NativeCall& c) {
        victory_panel_.achievements.push_back(c.s(0));
        return Value{};
    });
    vm.bind("AchievementAward", [this](NativeCall& c) {
        constexpr int kHuman = 1;
        std::vector<std::string>& got = victory_panel_.awarded;
        if (c.i(0) == kHuman && std::find(got.begin(), got.end(), c.s(1)) == got.end()) got.push_back(c.s(1));
        return Value{};
    });
    if (!native_switch("OMC_AWARD_TERMS_OLD")) {
        vm.bind_since(script::kRunVersion, "AchievementTermQuantitySet", [this](NativeCall& c) {
            if (c.i(0) == 1) natives_.award_counts[c.s(1)] = c.i(2);
            return Value{};
        });
        vm.bind_since(script::kRunVersion, "AchievementTermQuantityAdd", [this](NativeCall& c) {
            if (c.i(0) == 1) natives_.award_counts[c.s(1)] += c.i(2);
            return Value{};
        });
    }
    vm.bind("AchievementErase", [this](NativeCall& c) {
        std::vector<std::string>& got = victory_panel_.awarded;
        got.erase(std::remove(got.begin(), got.end(), c.s(1)), got.end());
        return Value{};
    });
    vm.bind("UIFrameVisible", [this, victory_frame](NativeCall& c) {
        auto it = ui_frames_.find(c.i(0) * 1000 + c.i(1));
        if (it == ui_frames_.end()) {
            const char* old = std::getenv("OMC_VICTORY_PANEL_OLD");
            return Value::of_bool(!(c.i(1) == victory_frame() && !(old && *old && *old != '0')));
        }
        return Value::of_bool(it->second && !(c.i(0) == 1 && window_lost(c.i(1))));
    });
}

void MissionScript::bind_player_states() {
    script::Vm& vm = rt_.vm();
    vm.bind("PlayerType", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p < 0 || p >= 16) return Value::of_int(0);
        const std::int32_t k = player_control_[std::size_t(p)];
        if (k >= 0) return Value::of_int(k);
        return Value::of_int(p == 0 ? 3 : p == 15 ? 4 : 0);
    });
    vm.bind("PlayerStatus", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p < 0 || p >= 16) return Value::of_int(0);
        return Value::of_int(player_control_[std::size_t(p)] > 0 ? 1 : 0);
    });
    vm.bind("PlayerSetAlliance", [this](NativeCall& c) {
        alliances_[(c.i(0) * 64 + c.i(1)) * 64 + c.i(2)] = c.b(3);
        sync_stance(c.i(0), c.i(2));
        return Value{};
    });
    vm.bind("PlayerGetAlliance", [this](NativeCall& c) {
        auto it = alliances_.find((c.i(0) * 64 + c.i(1)) * 64 + c.i(2));
        if (it != alliances_.end()) return Value::of_bool(it->second);
        return Value::of_bool(c.i(0) == c.i(2));
    });
    vm.bind("PlayerSetState", [this](NativeCall& c) {
        player_states_[c.i(0) * 1000 + c.i(1)] = c.b(2);
        return Value{};
    });
    vm.bind("PlayerGetState", [this](NativeCall& c) {
        auto it = player_states_.find(c.i(0) * 1000 + c.i(1));
        return Value::of_bool(it != player_states_.end() && it->second);
    });
}

void MissionScript::bind_unit_values() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitSetCustomValue", [this](NativeCall& c) {
        custom_values_[{c.i(0), c.i(1)}] = c.args[2].i;
        return Value{};
    });
    vm.bind("UnitGetCustomValue", [this](NativeCall& c) {
        auto it = custom_values_.find({c.i(0), c.i(1)});
        return Value::of_fixed_raw(it == custom_values_.end() ? 0 : it->second);
    });
    vm.bind("UnitTypeGetName", [this](NativeCall& c) {
        const std::string* t = rt_.external("Unit/Name/" + c.s(0));
        return Value::of_string(t ? *t : c.s(0));
    });
    vm.bind("UnitTypeFromString", [this](NativeCall& c) {
        return Value::of_string(cat_ && cat_->find("CUnit", c.s(0)) ? c.s(0) : std::string());
    });
}

void MissionScript::bind_transmission_ends() {
    script::Vm& vm = rt_.vm();
    vm.bind("TransmissionClear", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id >= 1 && id <= std::int64_t(transmissions_.size()))
            transmissions_[std::size_t(id - 1)].end_tick = std::min(transmissions_[std::size_t(id - 1)].end_tick, rt_.vm().now());
        return Value{};
    });
    vm.bind("TransmissionClearAll", [this](NativeCall&) {
        for (Transmission& t : transmissions_) t.end_tick = std::min(t.end_tick, rt_.vm().now());
        return Value{};
    });
    vm.bind("TransmissionIsComplete", [this](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id < 1 || id > std::int64_t(transmissions_.size())) return Value::of_bool(true);
        return Value::of_bool(transmissions_[std::size_t(id - 1)].end_tick <= rt_.vm().now());
    });
}

namespace {

struct ScriptedState {
    std::int64_t id;
    sim::ScriptState bit;
    bool set_when;
};

const ScriptedState* scripted_state(std::int64_t id) {
    static const bool old = std::getenv("OMC_SCRIPT_UNIT_STATES_OLD") != nullptr;
    static const ScriptedState kStates[] = {
        {8, sim::kScriptInvulnerable, true},    {16, sim::kScriptNoFidget, false},      {17, sim::kScriptUnselectable, false},
        {18, sim::kScriptUntargetable, false},  {19, sim::kScriptNoStatusBar, false},   {20, sim::kScriptNoTooltip, false},
        {24, sim::kScriptMoveSuppressed, true}, {25, sim::kScriptTurnSuppressed, true}, {26, sim::kScriptHighlighted, true},
        {27, sim::kScriptNoSupply, false},
    };
    if (old) return nullptr;
    for (const ScriptedState& s : kStates)
        if (s.id == id) return &s;
    return nullptr;
}

bool script_states_on() { return scripted_state(8) != nullptr; }

void lift_lasting_mark(sim::Unit& u, sim::ScriptState state) {
    static const bool shield_old = std::getenv("OMC_SCRIPT_LASTING_SHIELD_OLD") != nullptr;
    static const bool mark_old = std::getenv("OMC_SCRIPT_LASTING_MARK_OLD") != nullptr;
    if (state == sim::kScriptInvulnerable && !shield_old) sim::lift_mark(u, sim::kScriptShieldLifted);
    if (state == sim::kScriptUnselectable && !mark_old) sim::lift_mark(u, sim::kScriptSelectLifted);
    if (state == sim::kScriptUntargetable && !mark_old) sim::lift_mark(u, sim::kScriptTargetLifted);
}

}

void MissionScript::bind_unit_states() {
    script::Vm& vm = rt_.vm();
    vm.bind("UnitSetState", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        if (const ScriptedState* s = scripted_state(c.i(1))) {
            if (c.b(2) == s->set_when) u->script_states = std::uint16_t(u->script_states | s->bit);
            else u->script_states = std::uint16_t(u->script_states & ~s->bit);
            if (c.b(2) != s->set_when) lift_lasting_mark(*u, s->bit);
        }
        if (c.i(1) == 9 && !std::getenv("OMC_CINEMATIC_OLD")) pause_alone(*u, c.b(2));
        if (c.i(1) == 10) {
            u->hidden = c.b(2);
            if (!u->hidden && u->script_state(sim::kScriptFreeWhenShown)) pause_alone(*u, false);
            if (u->hidden) hidden_.insert(c.i(0));
            else hidden_.erase(c.i(0));
        }
        if (c.i(1) == 11) {
            if (c.b(2)) unhighlightable_.erase(c.i(0));
            else unhighlightable_.insert(c.i(0));
        }
        static const bool cursorable_old = std::getenv("OMC_STORY_CURSORABLE_OLD") != nullptr;
        if (c.i(1) == 21 && !cursorable_old) {
            if (c.b(2)) uncursorable_.erase(c.i(0));
            else uncursorable_.insert(c.i(0));
        }
        return Value{};
    });
    const auto unit_state = [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value::of_bool(false);
        if (script_states_on()) {
            switch (c.i(1)) {
                case 8: return Value::of_bool(world_.is_invulnerable(*u));
                case 15:
                    return Value::of_bool((u->orders.empty() || (u->orders.size() == 1 && u->orders.front().type == sim::OrderType::Idle)) &&
                                          !world_.is_building_now(u->id));
                case 17: return Value::of_bool(!u->no_select());
                case 18: return Value::of_bool(!world_.untargetable(*u));
                default: break;
            }
            if (const ScriptedState* s = scripted_state(c.i(1))) return Value::of_bool(u->script_state(s->bit) == s->set_when);
        }
        switch (c.i(1)) {
            case 0: return Value::of_bool(u->burrowed);
            case 1: return Value::of_bool(u->cloaked_effective());
            case 9: return Value::of_bool(u->script_paused);
            case 10: return Value::of_bool(u->hidden);
            case 11: return Value::of_bool(unhighlightable_.count(c.i(0)) == 0);
            case 21: return Value::of_bool(uncursorable_.count(c.i(0)) == 0);
            case 14: return Value::of_bool(u->loaded);
            case 22: return Value::of_bool(!u->alive);
            case 17: return Value::of_bool(!u->unselectable);
            case 18:
            case 19:
            case 20:
            case 29:
                note_unsupported("UnitGetState " + std::to_string(c.i(1)) + " answered true");
                return Value::of_bool(true);
            default:
                note_unsupported("UnitGetState " + std::to_string(c.i(1)) + " answered false");
                return Value::of_bool(false);
        }
    };
    vm.bind("UnitGetState", unit_state);
    if (const char* old = std::getenv("OMC_UNIT_TEST_STATE_OLD"); !old || !*old || *old == '0') vm.bind("UnitTestState", unit_state);
}

void MissionScript::bind_data() {
    bind_conversation_data();
    bind_progress();
    bind_panels();
    bind_story_view();
    bind_story_anims();
    bind_talk();
    bind_story_sounds();
    bind_story_overlay();
    bind_story_dialogs();
    bind_hub_natives();
    bind_button_natives();
    bind_story_panels();
    bind_tech_tree();
    bind_vision();
    bind_small_values();
    bind_regions();
    bind_victory_panel();
    bind_player_states();
    bind_unit_values();

    rt_.vm().bind("AIAttackWaveSend", [this](NativeCall& c) {
        ++waves_sent_;
        rt_.log("wave", "player " + std::to_string(c.i(0)) + " in " + std::to_string(c.i(1)) + " s");
        if (c.b(2)) c.wait_ticks(std::max<std::int64_t>(1, c.i(1) * script::Vm::kTicksPerSecond));
        return Value::of_int(std::int64_t(waves_sent_));
    });

    bind_transmission_ends();
    bind_unit_states();
}

}
