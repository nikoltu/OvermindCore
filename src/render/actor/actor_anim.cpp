#include "actor_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

#include "omc/data/catalog.hpp"
#include "omc/render/actor_rules.hpp"
#include "omc/render/actor_support.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/anim_select.hpp"
#include "omc/render/audio_sink.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/quality.hpp"

namespace omc::render {

namespace {

const std::vector<std::string>& tokens_for(AnimState s) {
    static const std::vector<std::string> birth{"Birth"}, stand{"Stand"}, walk{"Walk"},
        attack{"Attack"}, death{"Death"},
        gather{"Work", "Stand Gather", "Gather"},
        cast{"Spell", "Spell Channel", "Channel"},
        fly_start{"Fly", "Start"}, fly_stand{"Fly", "Stand"},
        fly_walk{"Fly", "Walk"}, fly_end{"Fly", "End"};
    switch (s) {
        case AnimState::Birth: return birth;
        case AnimState::Walk: return walk;
        case AnimState::Attack: return attack;
        case AnimState::Death: return death;
        case AnimState::Gather: return gather;
        case AnimState::Cast: return cast;
        case AnimState::FlyStart: return fly_start;
        case AnimState::FlyStand: return fly_stand;
        case AnimState::FlyWalk: return fly_walk;
        case AnimState::FlyEnd: return fly_end;
        case AnimState::Stand: default: return stand;
    }
}

}

float clip_len(const formats::Model& m, int seq) {
    if (seq < 0 || seq >= int(m.sequences.size())) return 0;
    float l = float(m.sequences[seq].length_ms());
    return l > 1 ? l : 1000.0f;
}

const std::vector<std::string>& ActorInstance::tokens_of(AnimState s) const {
    if (rules && rules->valid && !rules->tokens(s).empty()) return rules->tokens(s);
    return tokens_for(s);
}

int ActorInstance::sequence_of(AnimState s) {
    int i = int(s);
    if (cached_seq[i] == -2) {
        int r = -1;
        if (model) {
            const std::vector<std::string>& base = tokens_of(s);
            if (s == AnimState::Attack)
                r = select_sequence(*model, swing_tokens(base, swing), seed);
            if (r < 0 && !anim_groups.empty()) {
                std::vector<std::string> grouped = base;
                grouped.insert(grouped.end(), anim_groups.begin(), anim_groups.end());
                r = select_sequence(*model, grouped, seed);
            }
            if (r < 0) r = select_sequence(*model, base, seed);
            static const bool kFlyWalkOld = std::getenv("OMC_FLY_WALK_FALLBACK_OLD") != nullptr;
            if (r < 0 && !kFlyWalkOld && s == AnimState::FlyWalk) r = select_sequence(*model, tokens_of(AnimState::Walk), seed);
            if (r < 0 && (s == AnimState::FlyStart || s == AnimState::FlyWalk ||
                          s == AnimState::FlyEnd))
                r = select_sequence(*model, tokens_of(AnimState::FlyStand), seed);
        }
        if (r < 0 && model)
            r = select_sequence(*model, tokens_of(AnimState::Stand), seed);
        if (r < 0 && model && !model->sequences.empty()) r = 0;
        if (r >= 0 && model && idle_loops > 0 && (s == AnimState::Stand || s == AnimState::FlyStand)) r = select_take(*model, r, seed, idle_loops);
        if (r >= 0 && model && walk_loops > 0 && (s == AnimState::Walk || s == AnimState::FlyWalk)) r = select_take(*model, r, seed, walk_loops);
        static const bool kOneshotTakes = std::getenv("OMC_NO_ONESHOT_TAKES") == nullptr;
        if (kOneshotTakes && r >= 0 && model && oneshot_plays > 0 && (s == AnimState::Attack || s == AnimState::Death || s == AnimState::Cast))
            r = select_take(*model, r, seed, oneshot_plays);
        cached_seq[i] = r;
    }
    return cached_seq[i];
}

static bool is_global_set(const std::vector<std::string>& props) {
    static const bool kOff = std::getenv("OMC_NO_GLOBAL_LAYER") != nullptr;
    return !kOff && !props.empty() && props[0].size() > 2 && props[0].compare(0, 2, "GL") == 0;
}

static bool drives_lamps_over_body(const formats::Model& m, int seq) {
    static const bool kOld = std::getenv("OMC_LAMP_LAYER_OLD") != nullptr;
    constexpr std::uint32_t kOverBody = 0x4;
    if (kOld || seq < 0 || std::size_t(seq) >= m.sequences.size() || !(m.sequences[std::size_t(seq)].flags & kOverBody)) return false;
    if (std::any_of(m.particles.begin(), m.particles.end(), [&](const auto& pt) {
            return pt.burst_flags && find_track(m, std::uint32_t(seq), pt.burst_id);
        }))
        return false;
    return std::any_of(m.lights.begin(), m.lights.end(), [&](const formats::M3Light& lamp) {
        return lamp.intensity_flags && find_track(m, std::uint32_t(seq), lamp.intensity_id);
    });
}

void ActorInstance::fit_slot_to_event(const std::string& slot, const ActorEvent& ev) {
    static const bool kOld = std::getenv("OMC_MORPH_ANIM_FIT_OLD") != nullptr;
    if (kOld || !model) return;
    float fit = -1.0f;
    for (const auto& kv : ev.ctx)
        if (kv.first == "FitMs") fit = float(std::atof(kv.second.c_str()));
    if (!(fit > 0.0f)) return;
    for (AnimSlot& sl : slots) {
        if (sl.name != slot || sl.looping || sl.sequence < 0 || std::size_t(sl.sequence) >= model->sequences.size()) continue;
        const float len = float(model->sequences[std::size_t(sl.sequence)].length_ms());
        if (len > 0.0f) sl.rate = len / fit;
    }
}

static bool same_clip_set(const formats::Model& m, int seq, const std::vector<std::string>& want) {
    if (seq < 0 || std::size_t(seq) >= m.sequences.size()) return false;
    std::istringstream words(m.sequences[std::size_t(seq)].name);
    for (std::string w; words >> w;)
        if (w.find_first_not_of("0123456789") != std::string::npos && std::find(want.begin(), want.end(), w) == want.end()) return false;
    return true;
}

static std::vector<std::string> with_groups(std::vector<std::string> props, const std::vector<std::string>& groups) {
    props.insert(props.end(), groups.begin(), groups.end());
    return props;
}

void ActorInstance::report_missing_clip(const std::string& name) {
    static const bool kOld = std::getenv("OMC_ANIM_MISSING_OLD") != nullptr;
    if (kOld || dead || !model) return;
    for (const AnimSlot& s : slots)
        if (s.name == name && s.sequence < 0) {
            raise("AnimDone", std::string(), "Missing", {{"AnimName", name}});
            return;
        }
}

int ActorInstance::clip_of(const std::vector<std::string>& props, bool full_match, std::uint32_t take) const {
    if (!model) return -1;
    int seq = -1;
    if (!anim_groups.empty()) {
        std::vector<std::string> grouped = props;
        grouped.insert(grouped.end(), anim_groups.begin(), anim_groups.end());
        seq = select_sequence(*model, grouped, seed);
        if (full_match && !same_clip_set(*model, seq, grouped)) seq = -1;
    }
    if (seq < 0) seq = select_sequence(*model, props, seed);
    if (full_match && !same_clip_set(*model, seq, props) && !same_clip_set(*model, seq, with_groups(props, anim_groups))) seq = -1;
    if (seq < 0 && !full_match) {
        std::vector<std::string> plain;
        for (const std::string& p : props)
            if (!(p.size() == 1 && p[0] >= 'A' && p[0] <= 'Z')) plain.push_back(p);
        if (!plain.empty() && plain.size() < props.size()) seq = select_sequence(*model, plain, seed);
    }
    static const bool kPropDropOld = std::getenv("OMC_ANIM_PROP_DROP_OLD") != nullptr;
    if (seq < 0 && !kPropDropOld && !full_match)
        for (std::size_t keep = props.size(); keep > 1 && seq < 0;) {
            --keep;
            seq = select_sequence(*model, std::vector<std::string>(props.begin(), props.begin() + long(keep)), seed);
        }
    if (std::any_of(props.begin(), props.end(), names_clip_number)) return seq;
    static const bool kSlotTakes = std::getenv("OMC_NO_SLOT_TAKES") == nullptr;
    if (kSlotTakes && seq >= 0) seq = select_take(*model, seq, seed, take);
    return seq;
}

static bool late_clip_old() {
    static const bool old = std::getenv("OMC_LATE_CLIP_OLD") != nullptr;
    return old;
}

void ActorInstance::late_clips() {
    if (!model || late_clip_old()) return;
    for (AnimSlot& s : slots) {
        if (s.sequence < 0 && !s.props.empty()) s.sequence = clip_of(s.props, s.full_match, s.take);
        if (s.sequence < 0) continue;
        const float len = clip_len(*model, s.sequence);
        if (s.time_ms >= len) s.time_ms = s.looping ? std::fmod(s.time_ms, len) : std::nextafter(len, 0.0f);
    }
}

void ActorInstance::regroup_loops(const std::vector<std::string>& before) {
    static const bool kOld = std::getenv("OMC_ANIM_REGROUP_OLD") != nullptr;
    if (kOld || !model) return;
    for (AnimSlot& s : slots) {
        if (!s.looping || s.global || s.timed || s.closing_phase || s.content_playing || !s.group.empty() || s.sequence < 0 || s.props.empty()) continue;
        const int now = clip_of(s.props, s.full_match, s.take);
        std::vector<std::string> after = before;
        anim_groups.swap(after);
        const int was = clip_of(s.props, s.full_match, s.take);
        anim_groups.swap(after);
        if (now < 0 || now == was) continue;
        s.sequence = now;
        s.time_ms = 0.0f;
    }
}

void ActorInstance::anim_play(const std::string& name, const std::vector<std::string>& props,
                              bool looping, int priority, bool full_match) {
    if (dead) return;
    for (size_t i = 0; i < slots.size();) {
        if (slots[i].name == name)
            slots.erase(slots.begin() + long(i));
        else
            ++i;
    }
    AnimSlot s;
    s.name = name;
    s.props = props;
    s.looping = looping;
    s.priority = priority;
    s.time_ms = 0;
    s.play = ++play_count;
    s.full_match = full_match;
    s.take = slot_plays + 1;
    s.sequence = clip_of(props, full_match, s.take);
    if (s.sequence >= 0) ++slot_plays;
    s.global = is_global_set(props) || (model && drives_lamps_over_body(*model, s.sequence));
    if (fit_next_ms > 0.0f && model && s.sequence >= 0) {
        const float len = clip_len(*model, s.sequence);
        if (len > fit_next_ms) s.rate = len / fit_next_ms;
    }
    slots.push_back(s);
}

void ActorInstance::time_slot(const std::string& name, const AnimArgs& how) {
    if (dead) return;
    for (AnimSlot& s : slots) {
        if (s.name != name || s.closing_phase) continue;
        s.blend_in_ms = how.blend_in_ms;
        s.blend_out_ms = how.blend_out_ms;
        if (!model || s.sequence < 0) continue;
        const float len = clip_len(*model, s.sequence);
        if (how.duration_ms > 0.0f) s.rate = len / how.duration_ms;
        else if (how.time_scale > 0.0f) s.rate = how.time_scale;
        s.timed = how.duration_ms > 0.0f || how.time_scale > 0.0f;
        if (how.random_start) s.time_ms = len * presentation_random(std::uint32_t(seed), s.play, 0x4444ull);
    }
}

void ActorInstance::complete_slot(const std::string& name, float share) {
    if (!model) return;
    for (AnimSlot& s : slots) {
        if (s.name != name || s.sequence < 0) continue;
        const float len = clip_len(*model, s.sequence);
        const bool goes_on = s.closing_phase || !s.content.empty() || (s.content_once && s.content_playing);
        s.time_ms = len * std::clamp(share, 0.0f, 1.0f);
        if (goes_on && s.time_ms >= len) s.time_ms = std::nextafter(len, 0.0f);
    }
}

float ActorInstance::play_blend_ms() {
    const AnimSlot* ts = top_slot();
    const std::uint32_t play = ts ? ts->play : 0;
    float ms = -1.0f;
    if (play != noted_play) ms = ts && ts->blend_in_ms >= 0.0f && play > noted_play ? ts->blend_in_ms : noted_blend_out_ms;
    noted_play = play;
    noted_blend_out_ms = ts ? ts->blend_out_ms : -1.0f;
    return ms;
}

void ActorInstance::anim_clear(const std::string& name) {
    for (size_t i = 0; i < slots.size(); ++i) {
        if (slots[i].name == name && !slots[i].closing_phase) {
            slots.erase(slots.begin() + long(i));
            return;
        }
    }
}

void ActorInstance::anim_clear_all_but(const std::string& name) {
    slots.erase(std::remove_if(slots.begin(), slots.end(), [&](const AnimSlot& s) { return s.name != name && !s.closing_phase; }), slots.end());
}

void ActorInstance::set_clear_blend(const std::vector<std::string>& args) {
    if (anim_clear_old() || args.size() < 2) return;
    char* end = nullptr;
    const float v = std::strtof(args[1].c_str(), &end);
    if (end == args[1].c_str() || *end != '\0' || v < 0.0f) return;
    for (const AnimSlot& s : slots)
        if (s.name == args[0] && s.play == noted_play) noted_blend_out_ms = v * 1000.0f;
}

bool ActorInstance::anim_playing(const std::string& name) const {
    for (const AnimSlot& s : slots)
        if (s.name == name) return true;
    return false;
}

const AnimSlot* ActorInstance::top_slot() const {
    const AnimSlot* best = nullptr;
    for (const AnimSlot& s : slots) {
        if (s.sequence < 0) continue;
        if (s.global) continue;
        if (!best || s.priority >= best->priority) best = &s;
    }
    return best;
}

AnimSlot* ActorInstance::top_slot() {
    return const_cast<AnimSlot*>(static_cast<const ActorInstance*>(this)->top_slot());
}

int ActorInstance::current_sequence() {
    if (const AnimSlot* s = top_slot()) return s->sequence;
    return sequence_of(current());
}

bool ActorInstance::anim_paused(const std::string& slot) const {
    return paused_all || std::find(paused_names.begin(), paused_names.end(), slot) != paused_names.end();
}

ClipLayers ActorInstance::global_layers() const {
    ClipLayers out;
    for (const AnimSlot& s : slots)
        if (s.global && s.sequence >= 0) out.push_back({uint32_t(s.sequence), s.time_ms});
    return out;
}

bool ActorInstance::looped() const {
    const AnimSlot* s = top_slot();
    return s && s->looped;
}

float ActorInstance::current_time() const {
    if (const AnimSlot* s = top_slot()) return s->time_ms;
    return clock;
}

float ActorInstance::current_rate() const {
    const AnimSlot* s = top_slot();
    if (!s) return current() == AnimState::Walk && walk_scale > 0.0f ? walk_scale : 1.0f;
    const auto told = anim_time_scales.find(s->name);
    const float rate = s->rate * (told == anim_time_scales.end() ? 1.0f : told->second);
    return rate > 0.0f ? rate : 1.0f;
}

static bool same_layer_clips(const ClipLayers& a, const ClipLayers& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].seq != b[i].seq || (a[i].weight > 0.0f) != (b[i].weight > 0.0f)) return false;
    return true;
}

void ActorInstance::reset_blend() {
    prev_seq = -1;
    prev_time_ms = 0.0f;
    blend_left_ms = 0.0f;
    blend_total_ms = 0.0f;
    noted_seq = -1;
    noted_time_ms = 0.0f;
    noted_loops = false;
    prev_loops = false;
    noted_layers.clear();
    prev_layers.clear();
    prev2_seq = -1;
    prev2_time_ms = 0.0f;
    prev2_loops = false;
    prev2_share = 0.0f;
    prev2_layers.clear();
}

void ActorInstance::note_pose(int seq, float time_ms, const ClipLayers* layers) {
    static const bool kBlendFromOld = std::getenv("OMC_ANIM_BLEND_FROM_OLD") != nullptr;
    const float own = play_blend_ms();
    const float bt = own >= 0.0f ? own : latched_blend_ms >= 0.0f ? latched_blend_ms : bus_blend_ms >= 0.0f ? bus_blend_ms : blend_time_ms;
    static const ClipLayers kNone;
    const ClipLayers& now_layers = layers ? *layers : kNone;
    const bool seq_changed = seq != noted_seq;
    const bool restarted = !kBlendFromOld && !seq_changed && !noted_loops && time_ms + 1.0f < noted_time_ms;
    const bool layers_changed = !kBlendFromOld && !same_layer_clips(now_layers, noted_layers);
    if (noted_seq >= 0 && seq >= 0 && (seq_changed || restarted || layers_changed)) {
        const bool bus_set = own >= 0.0f || latched_blend_ms >= 0.0f || bus_blend_ms >= 0.0f;
        latched_blend_ms = -1.0f;
        if (bt > 0.0f) {
            const float w1 = blend_weight(), w2 = blend2_weight();
            if (!kBlendFromOld && w2 > w1) {
                prev2_share = std::min(1.0f, std::max(0.0f, w2 / std::max(1e-6f, 1.0f - w1)));
            } else if (!kBlendFromOld && w1 > 0.0f) {
                prev2_seq = prev_seq;
                prev2_time_ms = prev_time_ms;
                prev2_loops = prev_loops;
                prev2_layers = prev_layers;
                prev2_share = std::min(1.0f, std::max(0.0f, w1 / std::max(1e-6f, 1.0f - w2)));
            } else {
                prev2_seq = -1;
                prev2_layers.clear();
            }
            prev_seq = noted_seq;
            prev_time_ms = kBlendFromOld ? clock : noted_time_ms;
            prev_loops = !kBlendFromOld && noted_loops;
            if (!kBlendFromOld) prev_layers = noted_layers;
            blend_total_ms = bt;
            blend_left_ms = bt;
        } else if (bus_set) {
            blend_left_ms = 0.0f;
        }
    }
    noted_seq = seq;
    noted_time_ms = time_ms;
    if (!kBlendFromOld) noted_layers = now_layers;
    const AnimSlot* ts = top_slot();
    noted_loops = ts ? ts->looping : !has_oneshot;
}

void ActorInstance::close_bracket_now(const std::string& name) {
    std::vector<std::string> closing;
    bool release = false;
    float close_rate = 1.0f;
    for (const AnimSlot& s : slots)
        if (s.name == name) {
            closing = s.closing;
            release = s.release_on_close;
            close_rate = s.phase_rate;
        }
    for (std::size_t k = 0; k < slots.size();)
        if (slots[k].name == name) slots.erase(slots.begin() + long(k));
        else ++k;
    bool closed = closing.empty();
    if (!closing.empty()) {
        anim_play(name, closing,   false,   1);
        for (std::size_t k = 0; k < slots.size();) {
            AnimSlot& s2 = slots[k];
            if (s2.name != name) { ++k; continue; }
            s2.group = name;
            s2.closing_phase = true;
            s2.release_on_close = release;
            s2.rate = close_rate;
            s2.phase_rate = close_rate;
            if (s2.sequence < 0) {
                closed = true;
                slots.erase(slots.begin() + long(k));
            } else {
                ++k;
            }
        }
    }
    if (closed) bracket_closed(name);
}

void ActorInstance::settle_brackets() {
    for (int guard = 0; guard < 4; ++guard) {
        bool changed = false;
        for (std::size_t k = 0; k < slots.size(); ++k) {
            AnimSlot& s = slots[k];
            if (s.global || s.sequence >= 0) continue;
            const std::string name = s.name;
            if (s.closing_phase) {
                slots.erase(slots.begin() + long(k));
                bracket_closed(name);
                changed = true;
                break;
            }
            if (!s.content.empty()) {
                const int cseq = model ? select_sequence(*model, s.content, seed) : -1;
                const std::vector<std::string> content = s.content;
                s.content.clear();
                if (cseq >= 0) {
                    s.props = content;
                    s.sequence = cseq;
                    s.looping = !s.content_once;
                    s.time_ms = 0.0f;
                    s.content_playing = true;
                } else if (s.content_once) {
                    close_bracket_now(name);
                }
                changed = true;
                break;
            }
            if (s.content_once) {
                close_bracket_now(name);
                changed = true;
                break;
            }
        }
        if (!changed) break;
    }
}

void ActorInstance::advance(float dt_ms) {
    for (ActorChild& ch : children) {
        ch.alive_ms += dt_ms;
        if (ch.rig) ch.rig->advance(dt_ms);
    }
    last_events.clear();
    if (!late_clip_old())
        for (AnimSlot& s : slots)
            if (s.sequence < 0) s.time_ms += dt_ms;
    if (!lookats.empty()) advance_lookats(dt_ms);
    if (host_owned) settle_brackets();
    if (turret_bone >= 0 && turret_rate_rad > 0.0f) {
        const float dt = dt_ms / 1000.0f;
        const float two_pi = 6.2831853f;
        auto wrap = [&](float a) { while (a > 3.1415927f) a -= two_pi; while (a < -3.1415927f) a += two_pi; return a; };
        if (!turret_has_goal && turret_spin) {
            turret_yaw = wrap(turret_yaw + turret_idle_rate_rad * dt);
        } else {
            if (turret_has_goal) {
                turret_fidget_offset = 0.0f;
                turret_fidget_turning = false;
                turret_fidget_wait_s = -1.0f;
            } else if (turret_had_goal && turret_hold) {
                turret_fidget_offset = wrap(turret_yaw - turret_start_rad);
                turret_fidget_turning = false;
                turret_fidget_wait_s = -1.0f;
            } else if (turret_fidget_max_s > 0.0f && turret_fidget_rate_rad > 0.0f) {
                auto roll = [&]() {
                    if (turret_fidget_rng == 0) turret_fidget_rng = std::uint32_t(seed * 2654435761ull) | 1u;
                    turret_fidget_rng ^= turret_fidget_rng << 13;
                    turret_fidget_rng ^= turret_fidget_rng >> 17;
                    turret_fidget_rng ^= turret_fidget_rng << 5;
                    return float(turret_fidget_rng >> 8) / 16777216.0f;
                };
                if (turret_fidget_wait_s < 0.0f) turret_fidget_wait_s = turret_fidget_min_s + (turret_fidget_max_s - turret_fidget_min_s) * roll();
                turret_fidget_wait_s -= dt;
                if (turret_fidget_wait_s <= 0.0f) {
                    turret_fidget_wait_s = turret_fidget_min_s + (turret_fidget_max_s - turret_fidget_min_s) * roll();
                    if (roll() < turret_fidget_chance) {
                        turret_fidget_offset = wrap(turret_fidget_offset + (roll() * 2.0f - 1.0f) * turret_fidget_turn_rad);
                        turret_fidget_turning = true;
                    }
                }
            }
            float goal = turret_has_goal ? turret_goal : turret_start_rad + turret_fidget_offset;
            if (turret_arc_rad < two_pi - 1e-3f) {
                const float half = turret_arc_rad * 0.5f;
                const float rel = wrap(goal - turret_start_rad);
                goal = turret_start_rad + std::max(-half, std::min(half, rel));
            }
            const float d = wrap(goal - turret_yaw);
            const float step = (turret_fidget_turning ? turret_fidget_rate_rad : turret_rate_rad) * dt;
            if (std::fabs(d) <= step) turret_fidget_turning = false;
            turret_yaw = wrap(std::fabs(d) <= step ? goal : turret_yaw + (d > 0.0f ? step : -step));
        }
        turret_had_goal = turret_has_goal;
    }
    if (blend_left_ms > 0.0f) {
        blend_left_ms -= dt_ms;
        if (model && prev_seq >= 0 && std::size_t(prev_seq) < model->sequences.size()) {
            const float len = float(model->sequences[std::size_t(prev_seq)].length_ms());
            prev_time_ms += dt_ms;
            if (prev_loops && len > 0.0f && prev_time_ms >= len) prev_time_ms -= len * float(int(prev_time_ms / len));
            if (prev_time_ms > len) prev_time_ms = len;
        }
        if (model)
            for (ClipLayer& pl : prev_layers) {
                const float len = clip_len(*model, int(pl.seq));
                pl.time_ms += dt_ms;
                if (len > 0.0f && pl.time_ms >= len) pl.time_ms -= len * float(int(pl.time_ms / len));
            }
        if (model && prev2_seq >= 0) {
            const float len = clip_len(*model, prev2_seq);
            prev2_time_ms += dt_ms;
            if (prev2_loops && len > 0.0f && prev2_time_ms >= len) prev2_time_ms -= len * float(int(prev2_time_ms / len));
            if (len > 0.0f && prev2_time_ms > len) prev2_time_ms = len;
            for (ClipLayer& pl : prev2_layers) {
                const float ll = clip_len(*model, int(pl.seq));
                pl.time_ms += dt_ms;
                if (ll > 0.0f && pl.time_ms >= ll) pl.time_ms -= ll * float(int(pl.time_ms / ll));
            }
        }
        if (blend_left_ms <= 0.0f) {
            blend_left_ms = 0.0f;
            prev_seq = -1;
            prev_layers.clear();
            prev2_seq = -1;
            prev2_layers.clear();
        }
    }
    if (!model) return;
    for (AnimSlot& gl : slots) {
        if (!gl.global || gl.sequence < 0 || anim_paused(gl.name)) continue;
        const float len = clip_len(*model, gl.sequence);
        float gscale = 1.0f;
        if (!anim_time_scales.empty())
            if (auto ts = anim_time_scales.find(gl.name); ts != anim_time_scales.end()) gscale = ts->second;
        float to = gl.time_ms + dt_ms * gscale * (gl.timed ? gl.rate : 1.0f);
        if (len > 0.0f && to >= len) {
            if (gl.looping) {
                to -= len * float(int(to / len));
            } else {
                to = len;
                if (!gl.closing_phase && !gl.content.empty()) {
                    const int cseq = select_sequence(*model, gl.content, seed);
                    if (cseq >= 0) {
                        gl.props = gl.content;
                        gl.sequence = cseq;
                        gl.looping = true;
                        to = 0.0f;
                    }
                    gl.content.clear();
                }
            }
        }
        gl.time_ms = to;
    }
    if (paused_all) return;
    if (const AnimSlot* ps = top_slot(); ps && anim_paused(ps->name)) return;
    if (AnimSlot* sl = top_slot()) {
        static const bool kBaseClockOld = std::getenv("OMC_ANIM_BASE_CLOCK_OLD") != nullptr;
        if (!kBaseClockOld) advance_base(dt_ms, false);
        const float len = clip_len(*model, sl->sequence);
        const float from = sl->time_ms;
        float scale = 1.0f;
        if (!anim_time_scales.empty())
            if (auto ts = anim_time_scales.find(sl->name); ts != anim_time_scales.end()) scale = ts->second;
        float to = from + dt_ms * sl->rate * scale;
        static const bool kFirstEventOld = std::getenv("OMC_CLIP_FIRST_EVENT_OLD") != nullptr;
        const float ahead = kFirstEventOld ? 0.0f : -1.0f;
        const float since = from <= 0.0f && to > 0.0f ? ahead : from;
        if (to <= len) {
            collect_events(*model, uint32_t(sl->sequence), since, to, last_events);
        } else {
            collect_events(*model, uint32_t(sl->sequence), since, len, last_events);
            if (sl->looping) {
                float rem = to - len;
                if (rem > len) rem = len;
                collect_events(*model, uint32_t(sl->sequence), ahead, rem, last_events);
            }
        }
        const bool just_finished = !sl->looping && from < len && to >= len;
        const std::string finished_slot = just_finished ? sl->name : std::string();
        if (to >= len && len > 0.0f && sl->looping) sl->looped = true;
        if (to >= len) to = sl->looping ? to - len * float(int(to / len)) : len;
        sl->time_ms = to;
        const bool closing_done = just_finished && host_owned && sl->closing_phase;
        bool once_done = just_finished && host_owned && sl->content_once && sl->content_playing && !sl->closing_phase;
        if (just_finished && host_owned && !sl->closing_phase && !sl->content_playing && !sl->content.empty()) {
            raise("AnimBracketState", std::string(), "AfterOpening", {{"AnimName", finished_slot}});
            if (sl->stop_pending) {
                raise("AnimDone", std::string(), "Complete", {{"AnimName", finished_slot}});
                close_bracket_now(finished_slot);
                return;
            }
        }
        if (just_finished && !sl->closing_phase && !sl->content.empty()) {
            int cseq = select_sequence(*model, sl->content, seed);
            static const bool kContentTakes = std::getenv("OMC_NO_SLOT_TAKES") == nullptr;
            if (kContentTakes && cseq >= 0) cseq = select_take(*model, cseq, seed, ++slot_plays);
            if (cseq >= 0) {
                sl->props = sl->content;
                sl->sequence = cseq;
                sl->looping = !(host_owned && sl->content_once);
                sl->time_ms = 0.0f;
                sl->rate = sl->phase_rate;
                sl->content_playing = true;
            } else if (host_owned && sl->content_once) {
                once_done = true;
            }
            sl->content.clear();
        }
        if (just_finished)
            raise("AnimDone", std::string(), "Complete", {{"AnimName", finished_slot}});
        const bool drop_once = just_finished && sl->clip_once && !baseline_stopped && !sl->closing_phase && sl->content.empty();
        if (just_finished && !host_owned && sl->closing_phase && sl->release_on_close) {
            for (std::size_t k = 0; k < slots.size(); ++k)
                if (slots[k].name == finished_slot && slots[k].closing_phase && slots[k].release_on_close) {
                    slots.erase(slots.begin() + long(k));
                    break;
                }
            bracket_closed(finished_slot);
        } else if (closing_done) {
            bracket_closed(finished_slot);
        } else if (once_done) {
            close_bracket_now(sl->name);
        } else if (drop_once) {
            for (std::size_t k = 0; k < slots.size(); ++k)
                if (slots[k].name == finished_slot && slots[k].clip_once) {
                    slots.erase(slots.begin() + long(k));
                    break;
                }
        }
        return;
    }
    advance_base(dt_ms, true);
}

void ActorInstance::told(const std::string& verb) {
    static const bool kOld = std::getenv("OMC_PROP_CLIP_START_OLD") != nullptr;
    clip_told = clip_told || (!kOld && (verb == "AnimPlay" || verb == "AnimBracketStart"));
}

float ActorInstance::first_step(float dt_ms) {
    const bool fresh = clip_told;
    clip_told = false;
    return fresh ? 0.0f : dt_ms;
}

void ActorInstance::raise_model_events() {
    static const bool kOld = std::getenv("OMC_UNIT_MODEL_EVENT_OLD") != nullptr;
    if (kOld || last_events.empty()) return;
    if (std::none_of(event_rules.begin(), event_rules.end(), [](const ActorEventRule& r) { return r.head == "ModelEvent"; })) return;
    for (const formats::M3Event& e : last_events) raise("ModelEvent", std::string(), std::string(), {{"ModelEventName", e.name}});
}

void ActorInstance::advance_base(float dt_ms, bool collect) {
    if (!model) return;
    const int seq = sequence_of(current());
    const float len = clip_len(*model, seq);
    const float dt = (current() == AnimState::Walk) ? dt_ms * walk_scale : dt_ms;
    const float from = clock;
    const float to = clock + dt;
    if (collect && to <= len) {
        collect_events(*model, uint32_t(seq), from, to, last_events);
    } else if (collect) {
        collect_events(*model, uint32_t(seq), from, len, last_events);
        if (!has_oneshot) {
            float rem = to - len;
            if (rem > len) rem = len;
            collect_events(*model, uint32_t(seq), 0.0f, rem, last_events);
        }
    }
    clock = to;
    if (has_oneshot) {
        if (current() == AnimState::Death) {
            if (clock > len) clock = len;
        } else if (clock >= len) {
            has_oneshot = false;
            clock = 0;
        }
    } else if (clock >= len) {
        clock -= len * float(int(clock / len));
        static const bool kIdleTakes = std::getenv("OMC_NO_IDLE_TAKES") == nullptr;
        const AnimState st = current();
        if (kIdleTakes && (st == AnimState::Stand || st == AnimState::FlyStand)) {
            ++idle_loops;
            const int before = cached_seq[int(st)];
            cached_seq[int(st)] = -2;
            if (sequence_of(st) != before) clock = 0.0f;
        }
        static const bool kWalkTakes = std::getenv("OMC_NO_WALK_TAKES") == nullptr;
        if (kWalkTakes && (st == AnimState::Walk || st == AnimState::FlyWalk)) {
            ++walk_loops;
            const int before = cached_seq[int(st)];
            cached_seq[int(st)] = -2;
            if (sequence_of(st) != before) clock = 0.0f;
        }
    }
}

std::vector<Mat4> ActorInstance::pose_now() {
    if (!model) return {};
    return pose(*model, uint32_t(current_sequence()), current_time());
}

bool ActorInstance::attachment(const std::string& name, Mat4& out) {
    if (!model) return false;
    return attachment_transform(*model, name, uint32_t(current_sequence()), current_time(), out);
}

}
