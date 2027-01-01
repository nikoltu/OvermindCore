#include "omc/ui/layout_anim.hpp"
#include "omc/core/xml.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace omc::ui {

namespace {

using core::XmlNode;

constexpr std::size_t kNone = static_cast<std::size_t>(-1);

bool truthy(const std::string& v) { return v == "true" || v == "True" || v == "1"; }

bool number(const std::string& v, float& out) {
    if (v.empty()) return false;
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(d)) return false;
    out = float(d);
    return true;
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i <= s.size();) {
        const std::size_t e = std::min(s.find(sep, i), s.size());
        const std::size_t a = s.find_first_not_of(" \t", i);
        if (a < e) out.push_back(s.substr(a, s.find_last_not_of(" \t", e - 1) + 1 - a));
        i = e + 1;
    }
    return out;
}

void note(std::vector<std::string>& list, std::string what) {
    if (std::find(list.begin(), list.end(), what) == list.end()) list.push_back(std::move(what));
}

bool read_channel(const XmlNode& c, AnimTrack& tr) {
    const std::string type = c.attr_or("type", "");
    const std::string side = c.attr_or("side", "");
    if (type == "Fade") {
        tr.channel = AnimChannel::Fade;
        return true;
    }
    if (type == "Visibility") {
        tr.channel = AnimChannel::Visible;
        return true;
    }
    if (type == "Blur") {
        tr.channel = AnimChannel::Blur;
        return true;
    }
    if (type == "LayerUV") {
        if (side != "Left" && side != "Right") return false;
        if (!truthy(c.attr_or("sidelock", ""))) return false;
        tr.channel = AnimChannel::LayerU;
        tr.layer = std::clamp(std::atoi(c.attr_or("layer", "0").c_str()), 0, PaintProps::kLayers - 1);
        tr.base = side == "Right" ? 1.0f : 0.0f;
        return true;
    }
    if (type == "Anchor") {
        if (!truthy(c.attr_or("relative", ""))) return false;
        if (side == "Left") tr.channel = AnimChannel::Left;
        else if (side == "Right") tr.channel = AnimChannel::Right;
        else if (side == "Top") tr.channel = AnimChannel::Top;
        else if (side == "Bottom") tr.channel = AnimChannel::Bottom;
        else return false;
        return true;
    }
    return false;
}

void read_controller(const XmlNode& c, AnimClip& clip) {
    const std::string label = "controller " + c.attr_or("type", "");
    AnimTrack tr;
    if (!read_channel(c, tr) && !read_more_channel(c, tr)) {
        note(clip.unread, label);
        return;
    }
    const std::string end = c.attr_or("end", "");
    tr.loop = end == "Loop";
    if (!tr.loop && !end.empty() && end != "Pause") note(clip.unread, "end " + end);
    tr.frame = c.attr_or("frame", "");
    const bool words = tr.channel == AnimChannel::Texture || tr.channel == AnimChannel::Event || tr.channel == AnimChannel::Text || tr.channel == AnimChannel::Sound;
    const bool flags = tr.channel == AnimChannel::Visible || tr.channel == AnimChannel::Grey || tr.channel == AnimChannel::Enabled;
    AnimTrack green, blue;
    for (const XmlNode& k : c.children) {
        if (k.name != "Key") {
            note(clip.unread, label + "/" + k.name);
            continue;
        }
        const std::string type = k.attr_or("type", "");
        if (!type.empty() && type != "Linear" && type != "Curve" && type != "Bool" && type != c.attr_or("type", "") && !(type == "Image" && tr.channel == AnimChannel::Texture)) note(clip.unread, "key " + type);
        LoopKey key;
        std::string unknown;
        if (!read_curve_words(k, key, &unknown)) note(clip.unread, "key " + unknown);
        const std::string value = k.attr_or("value", "");
        bool ok = number(k.attr_or("time", "0"), key.t);
        if (const std::string more = k.attr_or("timeinc", ""); !more.empty() && !controllers_old()) {
            ok = number(more, key.t);
            if (!tr.keys.empty()) key.t += tr.keys.back().t;
        }
        if (words) {
            std::string word;
            ok = ok && read_key_word(k, tr, word);
            key.v = float(tr.words.size());
            tr.words.push_back(std::move(word));
        } else if (tr.channel == AnimChannel::Red) {
            const std::vector<std::string> part = split(value, ',');
            LoopKey g = key, b = key;
            ok = ok && part.size() == 3 && number(part[0], key.v) && number(part[1], g.v) && number(part[2], b.v);
            g.t = b.t = key.t;
            green.keys.push_back(g);
            blue.keys.push_back(b);
        } else if (flags && (truthy(value) || value == "false" || value == "False" || value == "0")) {
            key.v = truthy(value) ? 1.0f : 0.0f;
        } else {
            ok = ok && !flags && number(value, key.v);
        }
        if (!ok || key.t < 0.0f || (!tr.keys.empty() && key.t < tr.keys.back().t)) {
            note(clip.unread, label + " keys");
            return;
        }
        tr.keys.push_back(key);
    }
    if (tr.keys.empty() || (tr.loop && (tr.keys.size() < 2 || tr.keys.back().t <= 0.0f))) {
        note(clip.unread, label + " keys");
        return;
    }
    clip.tracks.push_back(tr);
    if (tr.channel != AnimChannel::Red) return;
    tr.channel = AnimChannel::Green;
    tr.keys = std::move(green.keys);
    clip.tracks.push_back(tr);
    tr.channel = AnimChannel::Blue;
    tr.keys = std::move(blue.keys);
    clip.tracks.push_back(std::move(tr));
}

float value_at(const AnimTrack& tr, double t) {
    if (!steps(tr.channel)) return curve_value(tr.keys, t, tr.loop);
    std::size_t i = tr.keys.size() - 1;
    while (i > 0 && t < tr.keys[i].t) --i;
    return tr.keys[i].v;
}

Rect join(const Rect& a, const Rect& b) {
    const float x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const float x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Rect turned_box(const Rect& r, const PaintProps& p) {
    if (!p.turns) return r;
    const float span = std::sqrt(r.w * r.w + r.h * r.h);
    return Rect{r.x + 0.5f * (r.w - span), r.y + 0.5f * (r.h - span), span, span};
}

bool draws_itself(const PaintProps& p) {
    if (p.has_color || p.has_text) return true;
    for (const PaintLayer& l : p.layer)
        if (!l.texture.empty()) return true;
    return false;
}

const std::vector<AnimClip>& clips_of(const PaintProps& p) {
    static const std::vector<AnimClip> none;
    return p.clips ? *p.clips : none;
}

std::atomic<bool>& motion_flag() {
    static std::atomic<bool> flag{[] {
        const char* e = std::getenv("OMC_UI_REDUCED_MOTION");
        return e && *e && *e != '0';
    }()};
    return flag;
}

bool choose_at(Frame& f, const std::vector<std::string>& want, const StateChoice& choice, std::vector<std::string>& chain) {
    chain.push_back(f.name);
    bool any = false;
    if (!want.empty() && want.size() <= chain.size() && std::equal(want.rbegin(), want.rend(), chain.rbegin())) {
        for (XmlNode& p : f.props) {
            if (p.name != "StateGroup" || p.attr_or("name", "") != choice.group) continue;
            const bool known = std::any_of(p.children.begin(), p.children.end(), [&choice](const XmlNode& c) {
                return c.name == "State" && c.attr_or("name", "") == choice.state;
            });
            if (!known) continue;
            p.children.erase(std::remove_if(p.children.begin(), p.children.end(), [](const XmlNode& c) { return c.name == "DefaultState"; }),
                             p.children.end());
            for (XmlNode& s : p.children)
                s.children.erase(std::remove_if(s.children.begin(), s.children.end(), [](const XmlNode& c) { return c.name == "When"; }),
                                 s.children.end());
            p.children.push_back(XmlNode{"DefaultState", {{"val", choice.state}}, {}, {}});
            any = true;
        }
    }
    for (Frame& c : f.children) any = choose_at(c, want, choice, chain) || any;
    chain.pop_back();
    return any;
}

}

bool layout_anim_old() {
    static const bool old = std::getenv("OMC_LAYOUT_ANIM_OLD") != nullptr;
    return old;
}

bool reduced_motion() { return motion_flag().load(); }

void set_reduced_motion(bool on) { motion_flag().store(on); }

float still_loop_value(const std::vector<LoopKey>& keys) {
    float peak = 0.0f;
    for (const LoopKey& k : keys) peak = std::max(peak, k.v);
    return peak * 0.5f;
}

float track_value(const AnimTrack& track, double seconds) { return track.keys.empty() ? 0.0f : value_at(track, seconds); }

AnimClip read_clip(const XmlNode& animation) {
    AnimClip clip;
    clip.name = animation.attr_or("name", "");
    for (const XmlNode& c : animation.children) {
        if (c.name == "Event") {
            AnimCue cue;
            cue.event = c.attr_or("event", "");
            cue.frame = c.attr_or("frame", "");
            for (const std::string& a : split(c.attr_or("action", ""), ',')) {
                if (a == "Play") cue.acts.push_back(AnimAct::Play);
                else if (a == "Reset") cue.acts.push_back(AnimAct::Reset);
                else if (a == "DirectionForward") cue.acts.push_back(AnimAct::Forward);
                else if (a == "DirectionReverse") cue.acts.push_back(AnimAct::Reverse);
                else note(clip.unread, "action " + a);
            }
            if (!cue.event.empty() && !cue.acts.empty()) clip.cues.push_back(std::move(cue));
        } else if (c.name == "Controller") {
            read_controller(c, clip);
        } else {
            note(clip.unread, "element " + c.name);
        }
    }
    return clip;
}

unsigned anchor_sides(const XmlNode& anchor) {
    const std::string side = anchor.attr_or("side", "");
    if (side.empty()) return kAnchorAll;
    if (side == "Left") return kAnchorLeft;
    if (side == "Right") return kAnchorRight;
    if (side == "Top") return kAnchorTop;
    if (side == "Bottom") return kAnchorBottom;
    return 0;
}

XmlNode active_state_node(const FrameStateGroup& group, const FrameState& state) {
    XmlNode n;
    n.name = kActiveStateProp;
    n.attrs = {{"group", group.name}, {"state", state.name}};
    for (const XmlNode& a : state.actions)
        if (a.attr_or("type", "") == "SendEvent") n.children.push_back(a);
    return n;
}

ActiveState active_state_of(const XmlNode& node) {
    ActiveState s;
    s.group = node.attr_or("group", "");
    s.state = node.attr_or("state", "");
    for (const XmlNode& a : node.children) s.events.push_back({a.attr_or("frame", ""), a.attr_or("event", "")});
    return s;
}

bool choose_state(Frame& root, const StateChoice& choice) {
    std::vector<std::string> chain;
    return choose_at(root, split(choice.frame, '/'), choice, chain);
}

void LayoutAnimator::clear() { *this = LayoutAnimator{}; }

std::size_t LayoutAnimator::resolve(std::size_t from, const std::string& path) const {
    std::size_t cur = from;
    for (const std::string& seg : split(path, '/')) {
        if (seg == "$this") continue;
        if (seg == "$parent") {
            cur = parent_[cur];
        } else if (seg[0] == '$') {
            const std::string want = seg.substr(1);
            while (cur != kNone && frames_[cur].name != want) cur = parent_[cur];
        } else {
            std::size_t next = kNone;
            for (std::size_t i = cur + 1; i < frames_.size() && frames_[i].depth > frames_[cur].depth; ++i)
                if (parent_[i] == cur && frames_[i].name == seg) {
                    next = i;
                    break;
                }
            cur = next;
        }
        if (cur == kNone) return kNone;
    }
    return cur;
}

double LayoutAnimator::position(const Playback& p) const {
    if (!p.playing) return p.at;
    if (reduced_motion()) return p.dir > 0 ? p.length : 0.0;
    return std::clamp(p.at + p.dir * gone(p, now_), 0.0, p.length);
}

double LayoutAnimator::phase_of(const Playback& p, std::size_t track) const {
    if (!p.playing) return p.phase[track];
    const double run = gone(p, now_);
    if (p.dir < 0) return reduced_motion() ? 0.0 : std::max(0.0, p.phase[track] - run);
    return std::fmod(p.phase[track] + run, double(clip_of(p).tracks[track].keys.back().t));
}

bool LayoutAnimator::running(const Playback& p) const {
    if (!p.playing || reduced_motion()) return false;
    if (p.dir > 0) return p.looping || position(p) < p.length;
    if (position(p) > 0.0) return true;
    for (std::size_t k = 0; k < p.phase.size(); ++k)
        if (phase_of(p, k) > 0.0) return true;
    return false;
}

void LayoutAnimator::anchor(Playback& p) {
    const double at = position(p);
    const AnimClip& clip = clip_of(p);
    for (std::size_t k = 0; k < p.phase.size(); ++k)
        if (clip.tracks[k].loop) p.phase[k] = phase_of(p, k);
    p.at = at;
    p.since = now_;
}

void LayoutAnimator::act(std::size_t play, const AnimCue& cue) {
    Playback& p = plays_[play];
    for (Playback& q : plays_)
        if (std::any_of(q.paces.begin(), q.paces.end(), [play](const Pace& x) { return x.play == play; })) anchor(q);
    bool directed = false;
    for (AnimAct a : cue.acts) {
        anchor(p);
        const bool ran = p.playing;
        if (a == AnimAct::Reset) {
            p.at = 0.0;
            std::fill(p.phase.begin(), p.phase.end(), 0.0);
            p.dir = 1;
            p.playing = false;
        } else if (a == AnimAct::Play) {
            if (!directed && !p.looping && p.dir > 0 && p.at >= p.length) {
                p.at = 0.0;
                p.playing = false;
            }
            if (!p.playing) p.heard = now_ - 1.0e-3;
            p.playing = true;
        } else {
            directed = true;
            p.dir = a == AnimAct::Forward ? 1 : -1;
            if (!ran) p.heard = now_ - 1.0e-3;
            p.playing = true;
        }
    }
    p.touched = true;
    p.serial = ++serial_;
}

void LayoutAnimator::deliver(std::size_t frame, const std::string& event) {
    for (std::size_t p = 0; p < plays_.size(); ++p) {
        const AnimClip& clip = clip_of(plays_[p]);
        for (std::size_t c = 0; c < clip.cues.size(); ++c)
            if (plays_[p].sources[c] == frame && clip.cues[c].event == event) act(p, clip.cues[c]);
    }
}

void LayoutAnimator::raise(std::size_t frame, const std::string& event) {
    if (frame >= frames_.size()) return;
    deliver(frame, event);
}

void LayoutAnimator::hover(const std::string& owner, bool on) {
    bool& was = hover_[owner];
    if (was == on) return;
    was = on;
    for (std::size_t i = 0; i < frames_.size(); ++i)
        if (owner_[i] == i && frames_[i].name == owner) deliver(i, on ? "OnMouseEnter" : "OnMouseLeave");
}

void LayoutAnimator::bind(const std::vector<SolvedFrame>& frames, const std::vector<PaintProps>& props, double t_ms) {
    hear(t_ms);
    const std::vector<std::string> old_path = std::move(path_);
    const std::vector<char> old_shown = std::move(shown_);
    const std::vector<Playback> old_plays = std::move(plays_);
    std::vector<std::vector<ActiveState>> old_states(old_path.size());
    for (std::size_t i = 0; i < old_path.size(); ++i) old_states[i] = std::move(props_[i].states);
    std::vector<std::vector<std::string>> old_clips(old_path.size());
    for (std::size_t i = 0; i < old_path.size(); ++i)
        for (const AnimClip& c : clips_of(props_[i])) old_clips[i].push_back(c.name);

    frames_ = frames;
    props_ = props;
    props_.resize(frames_.size());
    const std::size_t n = frames_.size();
    base_.assign(n, Base{});
    parent_.assign(n, kNone);
    owner_.assign(n, kNone);
    path_.assign(n, std::string());
    shown_.assign(n, 0);
    unseen_.assign(n, 0);
    plays_.clear();
    plain_.clear();
    changed_.clear();
    unresolved_.clear();

    std::map<std::string, std::size_t> old_index;
    for (std::size_t i = 0; i < old_path.size(); ++i) old_index[old_path[i]] = i;
    std::map<std::string, int> twins;
    std::vector<std::size_t> stack;
    for (std::size_t i = 0; i < n; ++i) {
        while (!stack.empty() && frames_[stack.back()].depth >= frames_[i].depth) stack.pop_back();
        const std::size_t up = stack.empty() ? kNone : stack.back();
        stack.push_back(i);
        parent_[i] = up;
        const bool control = frames_[i].type == "Button" || frames_[i].type == "CheckBox";
        owner_[i] = control ? i : (up == kNone ? kNone : owner_[up]);
        std::string path = (up == kNone ? std::string() : path_[up]) + "/" + frames_[i].name;
        const int twin = twins[path]++;
        if (twin > 0) path += "#" + std::to_string(twin);
        path_[i] = std::move(path);
        base_[i] = {frames_[i].rect, props_[i].alpha, props_[i].hidden, props_[i].blur_amount, frames_[i].text, props_[i].has_text};
        props_[i].blur_driven = true;
        shown_[i] = !props_[i].hidden && (up == kNone || shown_[up]);
        unseen_[i] = !shown_[i];
    }
    if (layout_anim_old()) {
        pose();
        return;
    }

    for (std::size_t i = 0; i < n; ++i) {
        props_[i].loops.clear();
        const auto before = old_index.find(path_[i]);
        for (std::size_t c = 0; c < clips_of(props_[i]).size(); ++c) {
            const AnimClip& clip = clips_of(props_[i])[c];
            Playback p;
            p.frame = i;
            p.clip = c;
            bool enter = false, leave = false;
            for (const AnimCue& cue : clip.cues) {
                std::size_t from = i;
                if (!cue.frame.empty()) from = resolve(i, cue.frame);
                else if (cue.event.rfind("OnMouse", 0) == 0 && owner_[i] != kNone) from = owner_[i];
                if (from == kNone) note(unresolved_, "event frame " + cue.frame);
                p.sources.push_back(from);
                enter = enter || (cue.event == "OnMouseEnter" && from != kNone);
                leave = leave || (cue.event == "OnMouseLeave" && from != kNone);
            }
            for (const AnimTrack& tr : clip.tracks) {
                const std::size_t to = resolve(i, tr.frame);
                if (to == kNone) note(unresolved_, "controller frame " + tr.frame);
                p.targets.push_back(to);
                if (to != kNone && tr.channel >= AnimChannel::LeftAt) plain_.try_emplace(to, props_[to]);
                p.phase.push_back(0.0);
                if (tr.loop) p.looping = true;
                else p.length = std::max(p.length, double(tr.keys.back().t));
                if (to != kNone && enter && leave && tr.channel == AnimChannel::Fade) props_[to].hover_driven = true;
            }
            p.since = now_;
            if (before != old_index.end())
                for (const Playback& q : old_plays) {
                    if (q.frame != before->second || q.clip != c || old_clips[q.frame][q.clip] != clip.name) continue;
                    if (q.phase.size() != p.phase.size() || q.length != p.length || q.looping != p.looping) continue;
                    p.phase = q.phase;
                    p.at = q.at;
                    p.since = q.since;
                    p.heard = q.heard;
                    p.serial = q.serial;
                    p.dir = q.dir;
                    p.playing = q.playing;
                    p.touched = q.touched;
                }
            plays_.push_back(std::move(p));
        }
    }
    pair_paces();

    for (std::size_t i = 0; i < n; ++i) {
        const auto before = old_index.find(path_[i]);
        const bool was = before != old_index.end() && old_shown[before->second];
        if (shown_[i] && !was) deliver(i, "OnShown");
        if (!shown_[i] && was) deliver(i, "OnHidden");
    }
    for (std::size_t i = 0; i < n; ++i) {
        const auto before = old_index.find(path_[i]);
        if (before == old_index.end()) continue;
        for (const ActiveState& now : props_[i].states)
            for (const ActiveState& was : old_states[before->second]) {
                if (was.group != now.group || was.state == now.state) continue;
                for (const StateEvent& e : now.events) {
                    const std::size_t to = resolve(i, e.frame);
                    if (to == kNone) note(unresolved_, "state event frame " + e.frame);
                    else deliver(to, e.event);
                }
            }
    }
    pose();
    changed_.clear();
}

void LayoutAnimator::step(double t_ms) {
    hear(t_ms);
    pose();
}

void LayoutAnimator::pose() {
    changed_.clear();
    const std::size_t n = frames_.size();
    if (layout_anim_old()) {
        for (std::size_t i = 0; i < n; ++i) {
            frames_[i].rect = base_[i].rect;
            props_[i].alpha = base_[i].alpha;
        }
        animate_loops(frames_, props_, now_);
        for (std::size_t i = 0; i < n; ++i)
            if (!props_[i].loops.empty()) changed_.push_back(join(base_[i].rect, frames_[i].rect));
        return;
    }
    if (plays_.empty()) return;

    constexpr std::size_t kChannels = 8;
    struct Pose {
        bool set[kChannels] = {};
        float v[kChannels] = {};
        bool layer_set[PaintProps::kLayers] = {};
        float layer[PaintProps::kLayers] = {};
    };
    std::vector<Pose> poses(n);
    Extras extras;
    std::vector<const Playback*> order;
    for (const Playback& p : plays_)
        if (p.touched) order.push_back(&p);
    std::sort(order.begin(), order.end(), [](const Playback* a, const Playback* b) { return a->serial < b->serial; });
    const bool still = reduced_motion();
    for (const Playback* p : order) {
        const AnimClip& clip = clip_of(*p);
        const double at = position(*p);
        for (std::size_t k = 0; k < clip.tracks.size(); ++k) {
            if (p->targets[k] == kNone) continue;
            const AnimTrack& tr = clip.tracks[k];
            Pose& to = poses[p->targets[k]];
            float v = 0.0f;
            if (tr.channel >= AnimChannel::LeftAt) {
                if (tr.channel == AnimChannel::Event || tr.channel == AnimChannel::Sound || tr.channel == AnimChannel::Speed || (still && tr.loop)) continue;
                v = value_at(tr, tr.loop ? phase_of(*p, k) : at);
                std::vector<Extra>& own = extras[p->targets[k]];
                own.erase(std::remove_if(own.begin(), own.end(), [&tr](const Extra& x) { return x.track->channel == tr.channel && x.track->layer == tr.layer; }), own.end());
                own.push_back({&tr, v});
                continue;
            }
            if (still && tr.loop && p->playing && p->dir > 0) {
                if (tr.channel == AnimChannel::Visible) v = 1.0f;
                else if (tr.channel == AnimChannel::Fade) v = still_loop_value(tr.keys);
                else if (tr.channel == AnimChannel::LayerU) v = tr.base;
            } else {
                v = value_at(tr, tr.loop ? phase_of(*p, k) : at);
            }
            if (tr.channel == AnimChannel::LayerU) {
                to.layer_set[tr.layer] = true;
                to.layer[tr.layer] = v - tr.base;
            } else {
                to.set[std::size_t(tr.channel)] = true;
                to.v[std::size_t(tr.channel)] = v;
            }
        }
    }

    const auto edges = [](const Pose& p, AnimChannel lo, AnimChannel hi, bool lo_held, bool hi_held, float& pos, float& span) {
        const std::size_t a = std::size_t(lo), b = std::size_t(hi);
        if (lo_held && hi_held) {
            pos += p.v[a];
            span = std::max(0.0f, span + p.v[b] - p.v[a]);
            return p.v[a];
        }
        const bool use_hi = p.set[b] && (hi_held || !p.set[a]);
        const float d = use_hi ? p.v[b] : p.v[a];
        pos += d;
        return d;
    };
    const std::vector<Rect> laid = resized(extras);
    std::vector<float> dx(n, 0.0f), dy(n, 0.0f), group(n, 1.0f);
    std::vector<char> unseen(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t up = parent_[i];
        const Pose& p = poses[i];
        PaintProps& out = props_[i];
        if (up != kNone) {
            dx[i] = dx[up];
            dy[i] = dy[up];
            group[i] = group[up];
        }
        const auto own = extras.find(i);
        const bool dressed = !plain_.empty() && dress(i, own == extras.end() ? nullptr : &own->second);
        Rect r = laid[i];
        r.x += dx[i];
        r.y += dy[i];
        dx[i] += edges(p, AnimChannel::Left, AnimChannel::Right, (out.anchored & kAnchorLeft) != 0, (out.anchored & kAnchorRight) != 0, r.x, r.w);
        dy[i] += edges(p, AnimChannel::Top, AnimChannel::Bottom, (out.anchored & kAnchorTop) != 0, (out.anchored & kAnchorBottom) != 0, r.y, r.h);
        float alpha = base_[i].alpha;
        if (p.set[std::size_t(AnimChannel::Fade)]) {
            const float v = std::clamp(p.v[std::size_t(AnimChannel::Fade)] / 255.0f, 0.0f, 1.0f);
            if (draws_itself(out)) alpha = v;
            else group[i] *= v;
        }
        const bool hidden = p.set[std::size_t(AnimChannel::Visible)] ? p.v[std::size_t(AnimChannel::Visible)] < 0.5f : base_[i].hidden;
        unseen[i] = hidden || (up != kNone && unseen[up]);
        const Rect& was = frames_[i].rect;
        bool differs = dressed || r.x != was.x || r.y != was.y || r.w != was.w || r.h != was.h || alpha != out.alpha || group[i] != out.group_alpha ||
                       unseen[i] != unseen_[i];
        for (int l = 0; l < PaintProps::kLayers; ++l) {
            const float u = p.layer_set[l] ? p.layer[l] : 0.0f;
            differs = differs || u != out.layer[l].u_off;
            out.layer[l].u_off = u;
        }
        if (differs && !(unseen[i] && unseen_[i])) changed_.push_back(turned_box(join(was, r), out));
        frames_[i].rect = r;
        out.alpha = alpha;
        out.group_alpha = group[i];
        out.blur_amount = p.set[std::size_t(AnimChannel::Blur)] ? p.v[std::size_t(AnimChannel::Blur)] : base_[i].blur;
        out.hidden = hidden;
    }
    unseen_ = std::move(unseen);
}

bool LayoutAnimator::active() const {
    if (layout_anim_old())
        return !loop_anim_old() && std::any_of(props_.begin(), props_.end(), [](const PaintProps& p) { return !p.loops.empty(); });
    return std::any_of(plays_.begin(), plays_.end(), [this](const Playback& p) { return running(p); });
}

std::vector<std::string> LayoutAnimator::unread() const {
    std::vector<std::string> out = unresolved_;
    for (const PaintProps& p : props_)
        for (const AnimClip& c : clips_of(p))
            for (const std::string& u : c.unread) note(out, u);
    return out;
}

}
