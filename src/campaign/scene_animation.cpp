#include "omc/campaign/scene_animation.hpp"

#include <algorithm>
#include <limits>
#include <tuple>

#include "omc/campaign/state_io.hpp"

namespace omc::campaign {

namespace {

constexpr std::uint32_t kStateVersion = 1;
constexpr std::int64_t kShortest = 1000;
constexpr std::int64_t kLongest = std::int64_t(1800) * kSceneSecond;
constexpr std::int32_t kFull = sim::Fixed::kOne;
constexpr std::int32_t kMostRate = 64 * kFull;

sim::Fixed fair(sim::Fixed rate) { return sim::Fixed::from_raw(std::clamp(rate.raw(), 0, kMostRate)); }

std::int64_t scaled(std::int64_t t, sim::Fixed by) { return t * by.raw() / kFull; }

std::int32_t ramp(std::int64_t age, std::int64_t over) { return over <= 0 || age >= over ? kFull : std::int32_t(std::max<std::int64_t>(0, age) * kFull / over); }

std::int32_t weight_of(const SceneAnimation::Track& t) {
    const std::int32_t in = ramp(t.age, t.how.blend_in);
    return t.out < 0 ? in : std::int32_t(std::int64_t(in) * (kFull - ramp(t.out_age, t.out)) / kFull);
}

sim::Fixed turn(sim::Fixed a) {
    std::int32_t v = a.raw() % sim::trig_detail::kTwoPi;
    if (v > sim::trig_detail::kPi) v -= sim::trig_detail::kTwoPi;
    if (v < -sim::trig_detail::kPi) v += sim::trig_detail::kTwoPi;
    return sim::Fixed::from_raw(v);
}

sim::Fixed toward(sim::Fixed from, sim::Fixed to, std::int32_t most) {
    if (most <= 0) return to;
    return sim::Fixed::from_raw(from.raw() + std::clamp(to.raw() - from.raw(), -most, most));
}

sim::Fixed flat_distance(sim::Fixed x, sim::Fixed y) {
    const std::uint64_t n = std::uint64_t(std::int64_t(x.raw()) * x.raw()) + std::uint64_t(std::int64_t(y.raw()) * y.raw());
    std::uint64_t left = n, root = 0, bit = std::uint64_t(1) << 62;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (left >= root + bit) {
            left -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return sim::Fixed::from_raw(std::int32_t(std::min<std::uint64_t>(root, 1u << 30)));
}

}

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, SceneTarget>) return std::tie(o.kind, o.id);
    else if constexpr (std::is_same_v<T, ScenePoint>) return std::tie(o.x, o.y, o.z);
    else if constexpr (std::is_same_v<T, ScenePlay>)
        return std::tie(o.group, o.variation, o.layer, o.priority, o.loop, o.blend_in, o.blend_out, o.duration, o.rate, o.queue);
    else if constexpr (std::is_same_v<T, SceneLook>) return std::tie(o.part, o.at_unit, o.unit, o.point, o.yaw_limit, o.pitch_limit, o.speed);
    else if constexpr (std::is_same_v<T, SceneEvent>) return std::tie(o.play, o.target, o.layer, o.group, o.how);
    else if constexpr (std::is_same_v<T, SceneAnimation::Track>)
        return std::tie(o.id, o.how, o.clip, o.clip_length, o.length, o.elapsed, o.age, o.out_age, o.out, o.idle, o.reported);
    else if constexpr (std::is_same_v<T, SceneAnimation::Waiting>) return std::tie(o.id, o.how);
    else if constexpr (std::is_same_v<T, SceneAnimation::Layer>) return std::tie(o.name, o.priority, o.tracks, o.queue);
    else if constexpr (std::is_same_v<T, SceneAnimation::Look>) return std::tie(o.how, o.yaw, o.pitch, o.leaving);
    else
        return std::tie(o.target, o.scale, o.idle, o.idle_blend, o.layers, o.looks);
}
static int state_most(SceneKind) { return int(SceneKind::Object); }
static int state_most(SceneLoop) { return int(SceneLoop::Hold); }
static int state_most(SceneFinish) { return int(SceneFinish::Missing); }

SceneAnimation::Actor& SceneAnimation::actor(const SceneTarget& target) {
    Actor& a = actors_[target];
    a.target = target;
    return a;
}

SceneAnimation::Actor* SceneAnimation::find(const SceneTarget& target) {
    const auto it = actors_.find(target);
    return it == actors_.end() ? nullptr : &it->second;
}

SceneAnimation::Layer* SceneAnimation::layer_of(Actor& a, const std::string& name) {
    for (Layer& l : a.layers)
        if (l.name == name) return &l;
    return nullptr;
}

bool SceneAnimation::pick(const SceneTarget& target, Track& t) {
    const std::vector<SceneClip> all = source_.clips(target, t.how.group);
    if (all.empty() || t.how.variation >= std::int32_t(all.size())) return false;
    std::size_t at = 0;
    if (t.how.variation >= 0) {
        at = std::size_t(t.how.variation);
    } else if (all.size() > 1) {
        std::uint64_t sum = 0;
        for (const SceneClip& c : all) sum += c.frequency;
        if (sum == 0) {
            at = std::size_t(rng_.next() % all.size());
        } else {
            std::uint64_t roll = rng_.next() % sum;
            while (roll >= all[at].frequency) roll -= all[at++].frequency;
        }
    }
    t.clip = all[at].name;
    t.clip_length = std::clamp(all[at].length, kShortest, kLongest);
    t.length = t.how.duration > 0 ? std::clamp(t.how.duration, kShortest, kLongest) : t.clip_length;
    return true;
}

void SceneAnimation::report(const Actor& a, const Layer& l, Track& t, SceneFinish how) {
    if (!t.reported && !t.idle) events_.push_back({t.id, a.target, l.name, t.how.group, how});
    t.reported = true;
}

void SceneAnimation::drop_queue(const Actor& a, Layer& l, SceneFinish how) {
    for (const Waiting& w : l.queue) events_.push_back({w.id, a.target, l.name, w.how.group, how});
    l.queue.clear();
}

bool SceneAnimation::start(Actor& a, Layer& l, std::int32_t id, const ScenePlay& how, bool idle, std::int64_t carry, bool closing) {
    Track t;
    t.id = id;
    t.how = how;
    t.idle = idle;
    if (!pick(a.target, t)) return false;
    t.elapsed = scaled(scaled(carry, a.scale), how.rate);
    t.age = carry;
    if (!l.tracks.empty() && !closing) report(a, l, l.tracks.back(), SceneFinish::Replaced);
    l.tracks.push_back(std::move(t));
    if (!idle) l.priority = how.priority;
    return true;
}

bool SceneAnimation::start_idle(Actor& a, Layer& l, std::int64_t blend_in, bool closing) {
    if (a.idle.empty() || !l.name.empty()) return false;
    ScenePlay how;
    how.group = a.idle;
    how.loop = SceneLoop::LoopVariation;
    how.blend_in = std::max<std::int64_t>(0, blend_in);
    return start(a, l, 0, how, true, 0, closing);
}

std::int32_t SceneAnimation::play(const SceneTarget& target, const ScenePlay& given) {
    if (next_id_ == std::numeric_limits<std::int32_t>::max()) return 0;
    const std::vector<SceneClip> known = source_.clips(target, given.group);
    if (known.empty() || given.variation >= std::int32_t(known.size())) return 0;
    ScenePlay how = given;
    how.rate = fair(how.rate);
    how.blend_in = std::clamp<std::int64_t>(how.blend_in, 0, kLongest);
    how.blend_out = std::clamp<std::int64_t>(how.blend_out, 0, kLongest);
    Actor& a = actor(target);
    Layer* l = layer_of(a, how.layer);
    if (!l) {
        a.layers.push_back({how.layer, how.priority, {}, {}});
        l = &a.layers.back();
    }
    const std::int32_t id = next_id_++;
    const bool busy = !l->tracks.empty() && !l->tracks.back().idle && !l->tracks.back().reported;
    if (how.queue && (busy || !l->queue.empty())) {
        l->queue.push_back({id, how});
        return id;
    }
    drop_queue(a, *l, SceneFinish::Replaced);
    start(a, *l, id, how, false, 0);
    return id;
}

void SceneAnimation::cut(Actor& a, Layer& l, std::int64_t blend_out) {
    drop_queue(a, l, SceneFinish::Stopped);
    if (l.tracks.empty() || l.tracks.back().idle) return;
    Track& t = l.tracks.back();
    report(a, l, t, SceneFinish::Stopped);
    if (start_idle(a, l, blend_out)) return;
    if (t.out < 0) {
        t.out = std::max<std::int64_t>(0, blend_out);
        t.out_age = 0;
    }
}

bool SceneAnimation::stop(std::int32_t play, std::int64_t blend_out) {
    for (auto& [target, a] : actors_)
        for (Layer& l : a.layers) {
            if (!l.tracks.empty() && l.tracks.back().id == play && play > 0 && !l.tracks.back().reported) {
                if (l.queue.empty()) {
                    cut(a, l, blend_out);
                    return true;
                }
                report(a, l, l.tracks.back(), SceneFinish::Stopped);
                Waiting next = l.queue.front();
                l.queue.erase(l.queue.begin());
                next.how.blend_in = std::max(next.how.blend_in, blend_out);
                if (!start(a, l, next.id, next.how, false, 0)) events_.push_back({next.id, a.target, l.name, next.how.group, SceneFinish::Missing});
                return true;
            }
            for (Track& t : l.tracks)
                if (play > 0 && t.id == play && !t.reported) {
                    report(a, l, t, SceneFinish::Stopped);
                    return true;
                }
            for (std::size_t i = 0; i < l.queue.size(); ++i) {
                if (l.queue[i].id != play) continue;
                events_.push_back({play, a.target, l.name, l.queue[i].how.group, SceneFinish::Stopped});
                l.queue.erase(l.queue.begin() + std::ptrdiff_t(i));
                return true;
            }
        }
    return false;
}

bool SceneAnimation::stop_layer(const SceneTarget& target, const std::string& layer, std::int64_t blend_out) {
    Actor* a = find(target);
    Layer* l = a ? layer_of(*a, layer) : nullptr;
    if (l) cut(*a, *l, blend_out);
    return l != nullptr;
}

bool SceneAnimation::stop_all(const SceneTarget& target, std::int64_t blend_out) {
    Actor* a = find(target);
    if (!a) return false;
    for (Layer& l : a->layers) cut(*a, l, blend_out);
    return true;
}

bool SceneAnimation::set_time_scale(const SceneTarget& target, sim::Fixed scale) {
    if (scale.raw() < 0) return false;
    actor(target).scale = fair(scale);
    return true;
}

bool SceneAnimation::set_rate(std::int32_t play, sim::Fixed rate) {
    if (play <= 0 || rate.raw() < 0) return false;
    for (auto& [target, a] : actors_)
        for (Layer& l : a.layers) {
            for (Track& t : l.tracks)
                if (t.id == play && !t.reported) {
                    t.how.rate = fair(rate);
                    return true;
                }
            for (Waiting& w : l.queue)
                if (w.id == play) {
                    w.how.rate = fair(rate);
                    return true;
                }
        }
    return false;
}

bool SceneAnimation::set_idle(const SceneTarget& target, const std::string& group, std::int64_t blend_in) {
    if (!group.empty() && source_.clips(target, group).empty()) return false;
    Actor& a = actor(target);
    a.idle = group;
    a.idle_blend = std::clamp<std::int64_t>(blend_in, 0, kLongest);
    Layer* l = layer_of(a, {});
    if (!l) {
        a.layers.insert(a.layers.begin(), Layer{});
        l = &a.layers.front();
    }
    if (l->tracks.empty() || l->tracks.back().idle) {
        if (group.empty()) l->tracks.clear();
        else start_idle(a, *l, a.idle_blend);
    }
    return true;
}

bool SceneAnimation::play_idle(const SceneTarget& target, std::int64_t blend_in) {
    Actor* a = find(target);
    if (!a || a->idle.empty()) return false;
    return stop_layer(target, {}, blend_in);
}

bool SceneAnimation::look_at(const SceneTarget& target, const SceneLook& how) {
    if (how.yaw_limit.raw() < 0 || how.pitch_limit.raw() < 0 || how.speed.raw() < 0) return false;
    Actor& a = actor(target);
    for (Look& k : a.looks)
        if (k.how.part == how.part) {
            k.how = how;
            k.leaving = false;
            return true;
        }
    a.looks.push_back({how, {}, {}, false});
    return true;
}

bool SceneAnimation::look_away(const SceneTarget& target, const std::string& part) {
    Actor* a = find(target);
    if (!a) return false;
    for (Look& k : a->looks)
        if (k.how.part == part && !k.leaving) {
            k.leaving = true;
            return true;
        }
    return false;
}

void SceneAnimation::forget(const SceneTarget& target) {
    Actor* a = find(target);
    if (!a) return;
    for (Layer& l : a->layers) {
        for (Track& t : l.tracks) report(*a, l, t, SceneFinish::Stopped);
        drop_queue(*a, l, SceneFinish::Stopped);
    }
    actors_.erase(target);
}

void SceneAnimation::clear() {
    while (!actors_.empty()) forget(SceneTarget(actors_.begin()->first));
}

void SceneAnimation::step(Actor& a, Layer& l) {
    for (Track& t : l.tracks) {
        t.age += kSceneTick;
        if (t.out >= 0) t.out_age += kSceneTick;
        t.elapsed += scaled(scaled(kSceneTick, a.scale), t.how.rate);
    }
    for (std::size_t i = 0; i + 1 < l.tracks.size(); ++i) {
        Track& t = l.tracks[i];
        if (t.elapsed < t.length) continue;
        if (t.how.loop == SceneLoop::Loop || t.how.loop == SceneLoop::LoopVariation) t.elapsed %= t.length;
        else t.elapsed = t.length;
        if (!t.reported) report(a, l, t, SceneFinish::Completed);
    }
    while (!l.tracks.empty()) {
        Track& t = l.tracks.back();
        const bool loops = t.how.loop == SceneLoop::Loop || t.how.loop == SceneLoop::LoopVariation;
        const bool done = t.reported && !t.idle;
        if (t.elapsed < t.length) {
            const std::int64_t rate = std::int64_t(a.scale.raw()) * t.how.rate.raw() / kFull;
            if (done || loops || t.how.loop == SceneLoop::Hold || !l.queue.empty() || t.how.blend_out <= 0 || rate <= 0) break;
            if ((t.length - t.elapsed) * kFull / rate > t.how.blend_out || t.out >= 0) break;
            if (t.idle || start_idle(a, l, t.how.blend_out, true)) break;
            t.out = t.how.blend_out;
            t.out_age = 0;
            break;
        }
        if (done) {
            if (loops) t.elapsed %= t.length;
            else t.elapsed = t.length;
            break;
        }
        if (l.queue.empty() && loops) {
            t.elapsed -= t.length;
            if (t.how.loop == SceneLoop::LoopVariation) pick(a.target, t);
            else t.elapsed %= t.length;
            continue;
        }
        const std::int64_t rate = std::int64_t(a.scale.raw()) * t.how.rate.raw() / kFull;
        const std::int64_t over = rate > 0 ? std::min((t.elapsed - t.length) * kFull / rate, kSceneTick) : 0;
        t.elapsed = t.length;
        if (!l.queue.empty()) {
            report(a, l, t, SceneFinish::Completed);
            const Waiting next = l.queue.front();
            l.queue.erase(l.queue.begin());
            if (!start(a, l, next.id, next.how, false, over)) events_.push_back({next.id, a.target, l.name, next.how.group, SceneFinish::Missing});
            continue;
        }
        report(a, l, t, SceneFinish::Completed);
        if (t.how.loop == SceneLoop::Hold) break;
        if (!start_idle(a, l, a.idle_blend)) l.tracks.clear();
        break;
    }
    std::size_t covered = 0;
    for (std::size_t i = 0; i < l.tracks.size(); ++i)
        if (l.tracks[i].out < 0 && ramp(l.tracks[i].age, l.tracks[i].how.blend_in) == kFull) covered = i;
    for (std::size_t i = 0; i < covered;) {
        if (!l.tracks[i].reported && !l.tracks[i].idle) {
            ++i;
            continue;
        }
        l.tracks.erase(l.tracks.begin() + std::ptrdiff_t(i));
        --covered;
    }
    if (!l.tracks.empty() && l.tracks.back().reported && l.tracks.back().out >= 0 && l.tracks.back().out_age >= l.tracks.back().out) l.tracks.clear();
}

bool SceneAnimation::step(Actor& a, Look& k) {
    ScenePoint from, to = k.how.point;
    sim::Fixed facing, ignored, yaw, pitch;
    const bool sees = !k.leaving && source_.pose(a.target, from, facing) && (!k.how.at_unit || source_.pose(k.how.unit, to, ignored));
    if (sees) {
        const sim::Fixed dx = to.x - from.x, dy = to.y - from.y;
        if (dx.raw() || dy.raw()) yaw = turn(sim::fixed_atan2(dy, dx) - facing);
        pitch = sim::fixed_atan2(to.z - from.z, flat_distance(dx, dy));
        yaw = sim::Fixed::from_raw(std::clamp(yaw.raw(), -k.how.yaw_limit.raw(), k.how.yaw_limit.raw()));
        pitch = sim::Fixed::from_raw(std::clamp(pitch.raw(), -k.how.pitch_limit.raw(), k.how.pitch_limit.raw()));
    }
    const std::int32_t most = k.how.speed.raw() > 0 ? std::max(1, k.how.speed.raw() / 16) : 0;
    if (k.how.yaw_limit.raw() >= sim::trig_detail::kPi) k.yaw = turn(toward(k.yaw, k.yaw + turn(yaw - k.yaw), most));
    else k.yaw = toward(k.yaw, yaw, most);
    k.pitch = toward(k.pitch, pitch, most);
    return !(k.leaving && k.yaw.raw() == 0 && k.pitch.raw() == 0);
}

void SceneAnimation::tidy() {
    for (auto it = actors_.begin(); it != actors_.end();) {
        Actor& a = it->second;
        a.layers.erase(std::remove_if(a.layers.begin(), a.layers.end(), [](const Layer& l) { return l.tracks.empty() && l.queue.empty(); }), a.layers.end());
        const bool idle = a.layers.empty() && a.looks.empty() && a.idle.empty() && a.scale.raw() == kFull;
        it = idle ? actors_.erase(it) : std::next(it);
    }
}

void SceneAnimation::advance() {
    for (auto& [target, a] : actors_) {
        for (Layer& l : a.layers) step(a, l);
        for (std::size_t i = 0; i < a.looks.size();)
            if (step(a, a.looks[i])) ++i;
            else a.looks.erase(a.looks.begin() + std::ptrdiff_t(i));
    }
    tidy();
}

bool SceneAnimation::next_event(SceneEvent& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

bool SceneAnimation::playing(std::int32_t play) const {
    if (play <= 0) return false;
    for (const auto& [target, a] : actors_)
        for (const Layer& l : a.layers) {
            for (const Track& t : l.tracks)
                if (t.id == play && !t.reported) return true;
            for (const Waiting& w : l.queue)
                if (w.id == play) return true;
        }
    return false;
}

std::vector<ScenePose> SceneAnimation::poses(const SceneTarget& target) const {
    std::vector<ScenePose> out;
    const auto it = actors_.find(target);
    if (it == actors_.end()) return out;
    std::vector<const Layer*> order;
    for (const Layer& l : it->second.layers) order.push_back(&l);
    std::stable_sort(order.begin(), order.end(), [](const Layer* a, const Layer* b) { return std::tie(a->priority, a->name) < std::tie(b->priority, b->name); });
    for (const Layer* l : order) {
        const std::size_t first = out.size();
        std::int64_t left = kFull;
        for (auto t = l->tracks.rbegin(); t != l->tracks.rend() && left > 0; ++t) {
            const std::int64_t w = weight_of(*t) * left / kFull;
            left = left * (kFull - ramp(t->age, t->how.blend_in)) / kFull;
            if (w <= 0) continue;
            ScenePose p;
            p.target = target;
            p.layer = l->name;
            p.priority = l->priority;
            p.play = t->id;
            p.group = t->how.group;
            p.clip = t->clip;
            p.loops = t->how.loop == SceneLoop::Loop || t->how.loop == SceneLoop::LoopVariation;
            p.time = t->clip_length == t->length ? t->elapsed : t->elapsed * t->clip_length / t->length;
            const bool still = !p.loops && t->elapsed >= t->length;
            p.time_per_second = still ? 0 : scaled(scaled(kSceneSecond, it->second.scale), t->how.rate) * t->clip_length / t->length;
            p.weight = sim::Fixed::from_raw(std::int32_t(w));
            out.push_back(std::move(p));
        }
        std::reverse(out.begin() + std::ptrdiff_t(first), out.end());
    }
    return out;
}

std::vector<ScenePose> SceneAnimation::poses() const {
    std::vector<ScenePose> out;
    for (const auto& [target, a] : actors_)
        for (ScenePose& p : poses(target)) out.push_back(std::move(p));
    return out;
}

std::vector<SceneLookPose> SceneAnimation::looks() const {
    std::vector<SceneLookPose> out;
    for (const auto& [target, a] : actors_)
        for (const Look& k : a.looks) out.push_back({target, k.how.part, k.yaw, k.pitch});
    return out;
}

void SceneAnimation::write(script::StateWriter& w) const {
    w.u32(kStateVersion);
    w.i32(next_id_);
    w.u64(rng_.state());
    w.count(actors_.size());
    for (const auto& [target, a] : actors_) StateIo::put(w, a);
    StateIo::put(w, std::vector<SceneEvent>(events_.begin(), events_.end()));
}

bool SceneAnimation::read(script::StateReader& r) {
    if (r.u32() != kStateVersion) r.reject();
    const std::int32_t next = r.i32();
    const std::uint64_t state = r.u64();
    std::vector<Actor> actors;
    std::vector<SceneEvent> events;
    StateIo::get(r, actors);
    StateIo::get(r, events);
    std::map<SceneTarget, Actor> all;
    for (Actor& a : actors) {
        for (const Layer& l : a.layers)
            for (const Track& t : l.tracks)
                if (t.length < kShortest || t.length > kLongest || t.clip_length < kShortest || t.clip_length > kLongest || t.id < 0 || t.id >= next ||
                    t.elapsed < 0 || t.elapsed > t.length)
                    r.reject();
        const SceneTarget target = a.target;
        if (!all.emplace(target, std::move(a)).second) r.reject();
    }
    if (next < 1 || state == 0) r.reject();
    if (!r.ok()) return false;
    next_id_ = next;
    rng_ = sim::Rng(state);
    actors_ = std::move(all);
    events_.assign(events.begin(), events.end());
    return true;
}

std::vector<std::uint8_t> SceneAnimation::save() const {
    script::StateWriter w;
    write(w);
    return w.finish(script::StateKind::SceneAnimation, {});
}

bool SceneAnimation::restore(const std::vector<std::uint8_t>& bytes, std::string& error) {
    script::StateReader r;
    if (!r.open(bytes, script::StateKind::SceneAnimation, {}, error)) return false;
    if (read(r)) return true;
    error = "scene animation state is damaged";
    return false;
}

}
