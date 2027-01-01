#include "omc/render/clip_memory.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>

#include "omc/render/clip_clock.hpp"

namespace omc::render {

namespace {

bool runs_once(const formats::Model& m, int seq) {
    return seq >= 0 && std::size_t(seq) < m.sequences.size() && (m.sequences[std::size_t(seq)].flags & 0x1u) != 0;
}

bool came_round(const formats::Model& m, int seq, float before_ms, float now_ms) {
    return now_ms + 1e-3f < before_ms && !runs_once(m, seq);
}

}

void ClipMemory::turn(SceneInstance& inst, Seen& s, bool same) {
    static const bool kOld = std::getenv("OMC_CLIP_TURNS_OLD") != nullptr;
    if (kOld) return;
    if (!same) s.turns = std::max(0, int(inst.looped));
    else if (came_round(*inst.model, inst.seq, s.time_ms, inst.time_ms)) ++s.turns;
    if (inst.looped < clip_turns(s.turns)) inst.looped = clip_turns(s.turns);
    s.layers.resize(inst.global_layers.size());
    for (std::size_t i = 0; i < s.layers.size(); ++i) {
        ClipLayer& now = inst.global_layers[i];
        Turning& was = s.layers[i];
        if (was.seq != now.seq) was = Turning{now.seq, now.time_ms, 0};
        else if (came_round(*inst.model, int(now.seq), was.time_ms, now.time_ms)) ++was.turns;
        was.time_ms = now.time_ms;
        now.turns = clip_turns(was.turns);
    }
}

static float longest_life_ms(const formats::Model& m) {
    float s = 0.0f;
    for (const formats::M3Particle& p : m.particles) s = std::max({s, p.lifetime, p.rand_life2 ? p.lifetime2 : 0.0f});
    return s * 1000.0f;
}

void ClipMemory::change(SceneInstance& inst, Seen& s, double step_ms) {
    const formats::Model& m = *inst.model;
    const bool once = runs_once(m, inst.seq);
    const bool anew = once && s.seq == inst.seq && inst.time_ms + 1.0f < s.time_ms;
    if (s.seq == inst.seq && !anew) {
        if (s.since_ms >= 0.0f) s.since_ms += float(step_ms * double(inst.clip_rate));
        return;
    }
    const float into = float(std::min(step_ms, double(std::max(inst.time_ms, 0.0f)) / double(std::max(inst.clip_rate, 1e-3f))));
    const float before = float(step_ms) - into;
    const bool split = once || runs_once(m, s.seq);
    Spent old;
    old.seq = s.seq;
    old.turns = s.turns;
    old.end_ms = s.time_ms + before * s.rate;
    old.since_ms = s.since_ms;
    old.rate = s.rate;
    old.fx_ms = s.run_ms;
    old.scaled_ms = s.scaled_ms;
    old.gone_ms = -double(before);
    old.split = s.split;
    old.tail_split = split;
    if (old.seq >= 0) s.spent.push_back(old);
    s.since_ms = into * inst.clip_rate;
    s.split = split;
}

void ClipMemory::add_tails(const SceneInstance& inst, Seen& s, double step_ms) {
    const float life = longest_life_ms(*inst.model);
    for (std::size_t i = 0; i < s.spent.size();) {
        Spent& t = s.spent[i];
        t.gone_ms += step_ms;
        if (t.gone_ms * double(std::min(t.rate, 1.0f)) > double(life) || s.spent.size() > 8) {
            s.spent.erase(s.spent.begin() + std::ptrdiff_t(i));
            continue;
        }
        SceneInstance tail = inst;
        const double left = std::max(t.gone_ms, 0.0);
        tail.seq = t.seq;
        tail.emit_end_ms = t.end_ms;
        tail.time_ms = t.end_ms + float(left) * t.rate;
        tail.looped = clip_turns(t.turns);
        tail.clip_rate = t.rate;
        t.fx_ms += step_ms;
        t.scaled_ms += step_ms * double(t.rate);
        tail.fx_clock_ms = t.fx_ms;
        tail.fx_scaled_ms = t.scaled_ms;
        tail.clip_since_ms = t.since_ms < 0.0f ? -1.0f : t.since_ms + (tail.time_ms - t.end_ms);
        tail.clip_split = t.split;
        tail.tail_split = t.tail_split;
        tail.clip_tail = true;
        tail.blend_seq = tail.blend2_seq = -1;
        tail.blend_weight = tail.blend2_weight = 0.0f;
        tails_.push_back(std::move(tail));
        ++i;
    }
}

void ClipMemory::follow(std::vector<SceneInstance>& scene, double clock_ms) {
    ++frame_;
    tails_.clear();
    static const bool kTailOld = std::getenv("OMC_CLIP_TAIL_OLD") != nullptr;
    static const bool kRateOld = std::getenv("OMC_PARTICLE_RATE_STEP_OLD") != nullptr;
    for (SceneInstance& inst : scene) {
        if (!inst.model || !inst.source_id || inst.clip_tail || inst.model->particles.empty()) continue;
        const double run_ms = inst.fx_clock_ms >= 0.0 ? inst.fx_clock_ms : clock_ms;
        const double rate = inst.clip_rate > 0.0f ? double(inst.clip_rate) : 1.0;
        Seen& s = seen_[inst.source_id];
        if (s.frame == frame_ && s.model) continue;
        const bool known = s.model == inst.model && run_ms >= s.run_ms, shown = known && s.frame + 1 == frame_;
        const double step_ms = known ? run_ms - s.run_ms : 0.0;
        if (!known) {
            s = Seen{};
            s.model = inst.model;
            s.scaled_ms = run_ms * rate;
        } else {
            s.scaled_ms += (run_ms - s.run_ms) * rate;
        }
        if (!kRateOld) inst.fx_scaled_ms = s.scaled_ms;
        if (!shown) {
            s.spent.clear();
            s.since_ms = -1.0f;
            s.split = false;
        } else if (!kTailOld) {
            s.scaled_ms -= step_ms * rate;
            change(inst, s, step_ms);
            s.scaled_ms += step_ms * rate;
            add_tails(inst, s, step_ms);
            inst.clip_since_ms = s.since_ms;
            inst.clip_split = s.split;
        }
        turn(inst, s, known && s.seq == inst.seq);
        s.frame = frame_;
        s.run_ms = run_ms;
        s.seq = inst.seq;
        s.time_ms = inst.time_ms;
        s.rate = float(rate);
    }
    scene.insert(scene.end(), std::make_move_iterator(tails_.begin()), std::make_move_iterator(tails_.end()));
    for (auto it = seen_.begin(); it != seen_.end();) it = frame_ - it->second.frame > 600 ? seen_.erase(it) : std::next(it);
}

}
