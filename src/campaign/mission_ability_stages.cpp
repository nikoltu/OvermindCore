#include <algorithm>
#include <optional>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/custom_resource.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

constexpr int kMorphRuns = -3;

void MissionScript::raise_morph_stages(std::vector<sim::TapStage>& taps, bool fire) {
    const auto first = std::stable_partition(taps.begin(), taps.end(), [](const sim::TapStage& t) { return t.command != sim::kMorphCommand; });
    const std::vector<sim::TapStage> morphs(first, taps.end());
    taps.erase(first, taps.end());
    if (sim::morph_stages_old() || !cat_) return;
    const auto guessed = [this](const sim::TapStage& t) {
        if (!t.to.empty())
            for (const std::string& ability : cat_->array_links("CUnit", t.from, "AbilArray")) {
                const auto spec = ability.empty() ? std::nullopt : cat_->morph_spec(ability);
                if (spec && (spec->target == t.to || (!spec->stages.empty() && spec->stages.back().unit == t.to))) return ability;
            }
        return std::string();
    };
    for (const sim::TapStage& t : morphs) {
        std::string ability = t.name;
        if (t.stage == sim::kStageMorphStart) {
            if (ability.empty()) natives_.forms.erase(t.id);
            else natives_.forms[t.id] = ability;
        } else if (const auto known = natives_.forms.find(t.id); known != natives_.forms.end()) {
            ability = known->second;
            natives_.forms.erase(known);
        }
        if (!fire) continue;
        if (ability.empty()) ability = guessed(t);
        if (ability.empty()) continue;
        fire_ability_event(unit_handle(t.id), ability, 0, t.stage, 0);
        if (t.stage == sim::kStageMorphStart) fire_ability_event(unit_handle(t.id), ability, 0, kMorphRuns, 0);
    }
    const std::vector<sim::Unit>& units = world_.units();
    for (auto it = natives_.forms.begin(); it != natives_.forms.end();)
        it = it->first < units.size() && units[it->first].alive ? std::next(it) : natives_.forms.erase(it);
}

void MissionScript::scan_ability_stages(std::vector<sim::TapStage> taps, bool fire) {
    if (sim::harvest_stages_old()) return;
    std::stable_sort(taps.begin(), taps.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    auto tap = taps.cbegin();
    for (std::uint32_t id = 0; id < world_.units().size(); ++id) {
        const sim::Unit& u = world_.units()[id];
        const sim::Order* cast = u.alive && !u.orders.empty() && u.orders.front().type == sim::OrderType::Cast ? &u.orders.front() : nullptr;
        const auto known = natives_.stages.find(id);
        const bool tapped = tap != taps.cend() && tap->id == id;
        if (!cast && !tapped && known == natives_.stages.end()) continue;
        StageWatch w = known != natives_.stages.end() ? known->second : StageWatch{};
        const auto raise = [&](int ability, int stage, std::uint32_t target) {
            if (fire && ability_namer_)
                fire_ability_event(unit_handle(id), ability_namer_(std::uint32_t(ability)), -1, stage, target != sim::kNoTarget ? unit_handle(target) : 0);
        };
        const auto wait_for = [&](int ability) {
            if (w.waiting == ability) return;
            if (w.waiting >= 0) raise(w.waiting, sim::kStageBail, sim::kNoTarget);
            w.waiting = ability;
            w.walked = false;
        };
        for (; tap != taps.cend() && tap->id == id; ++tap) {
            const int ability = int(tap->ability);
            if (tap->command >= 0) {
                sim::Order gather;
                gather.type = sim::OrderType::Gather;
                if (fire) fire_ability_event(unit_handle(id), order_ability(u, gather), tap->command, tap->stage, tap->target != sim::kNoTarget ? unit_handle(tap->target) : 0);
            } else if (tap->stage == sim::kStageApproach) {
                wait_for(ability);
                if (!w.walked) raise(ability, tap->stage, tap->target);
                w.walked = true;
            } else if (tap->stage == sim::kStageCast) {
                if (w.waiting == ability) w.waiting = -1;
                raise(ability, tap->stage, tap->target);
                w.running = ability;
                w.channel = false;
            } else if (tap->stage == sim::kStageFinish) {
                raise(ability, tap->stage, tap->target);
                if (w.running == ability) w.running = -1;
            } else if (w.running >= 0) {
                raise(w.running, tap->stage, tap->target);
                w.running = -1;
            }
        }
        if (w.running >= 0) {
            const bool channel = u.alive && (world_.is_channelling(id) || u.channel_lock.raw() > 0);
            const bool outro = u.alive && std::any_of(u.orders.begin(), u.orders.end(), [&w](const sim::Order& o) {
                return o.type == sim::OrderType::Cast && int(o.ability) == w.running && o.phase == 2;
            });
            if (channel) w.channel = true;
            else if (!outro) {
                raise(w.running, u.alive && w.channel ? sim::kStageFinish : sim::kStageBail, sim::kNoTarget);
                w.running = -1;
            }
        }
        wait_for(cast && cast->phase < 2 ? int(cast->ability) : -1);
        if (w.waiting < 0 && w.running < 0) natives_.stages.erase(id);
        else natives_.stages[id] = w;
    }
}

}
