#include "omc/ui/layout_anim.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "omc/core/xml.hpp"

namespace omc::ui {

namespace {

using core::XmlNode;

constexpr std::size_t kNone = static_cast<std::size_t>(-1);
constexpr double kSameMs = 1.0e-6;
constexpr int kMostPasses = 16, kMostEvents = 4096;

bool truthy(const std::string& v) { return v == "true" || v == "True" || v == "1"; }

int side_index(const std::string& side) {
    constexpr const char* kSides[] = {"Left", "Right", "Top", "Bottom"};
    for (int i = 0; i < 4; ++i)
        if (side == kSides[i]) return i;
    return -1;
}

AnimChannel nth(AnimChannel first, int i) { return AnimChannel(int(first) + i); }

int layer_of(const XmlNode& c) { return std::clamp(std::atoi(c.attr_or("layer", "0").c_str()), 0, PaintProps::kLayers - 1); }

bool sizes(AnimChannel c) { return c >= AnimChannel::LeftAt && c <= AnimChannel::Height; }

std::uint8_t byte_of(float v) { return std::uint8_t(std::lround(std::clamp(v, 0.0f, 255.0f))); }

bool same_look(const PaintProps& a, const PaintProps& b) {
    if (a.has_color != b.has_color || a.r != b.r || a.g != b.g || a.b != b.b || a.style != b.style || a.grey != b.grey || a.style_to != b.style_to || a.style_mix != b.style_mix || a.turn != b.turn || a.disabled != b.disabled) return false;
    for (int l = 0; l < PaintProps::kLayers; ++l) {
        const PaintLayer &x = a.layer[l], &y = b.layer[l];
        if (x.texture != y.texture || x.v_off != y.v_off || x.turn != y.turn || x.left != y.left || x.right != y.right || x.top != y.top || x.bottom != y.bottom) return false;
    }
    return true;
}

struct Edge {
    float lo = 0.0f, hi = 0.0f;
};

struct Side {
    bool held = false;
    float at = 0.0f, move = 0.0f;
};

Edge carried(const Side& lo, const Side& hi, const Edge& parent, bool sized, bool grows, float grow) {
    if (lo.held && hi.held) {
        if ((sized || grows) && hi.at - lo.at < 1.0f) {
            const float mid = 0.5f * (lo.move + hi.move);
            return {mid - 0.5f * grow, mid + 0.5f * grow};
        }
        return {lo.move, hi.move};
    }
    const bool own = sized || grows;
    if (lo.held) return {lo.move, own ? lo.move + grow : parent.hi};
    if (hi.held) return {own ? hi.move - grow : parent.lo, hi.move};
    if (!own) return parent;
    const float mid = 0.5f * (parent.lo + parent.hi);
    return {mid - 0.5f * grow, mid + 0.5f * grow};
}

double pace_at(const AnimTrack& tr, double t) { return std::max(0.0f, curve_value(tr.keys, t, tr.loop)); }

double pace_piece(const AnimTrack& tr, double a, double b) {
    double sum = 0.0;
    const auto part = [&](double from, double to) {
        if (to <= from) return;
        const double inset = (to - from) * 1.0e-9;
        sum += (to - from) / 6.0 * (pace_at(tr, from + inset) + 4.0 * pace_at(tr, 0.5 * (from + to)) + pace_at(tr, to - inset));
    };
    double at = a;
    for (const LoopKey& k : tr.keys) {
        if (k.t <= at || k.t >= b) continue;
        part(at, k.t);
        at = k.t;
    }
    part(at, b);
    return sum;
}

double pace_sum(const AnimTrack& tr, double a, double b) {
    const double round = double(tr.keys.back().t);
    if (!tr.loop) return pace_piece(tr, a, b);
    const double from = std::floor(a / round), to = std::floor(b / round);
    if (from == to) return pace_piece(tr, a - from * round, b - to * round);
    return pace_piece(tr, a - from * round, round) + (to - from - 1.0) * pace_piece(tr, 0.0, round) + pace_piece(tr, 0.0, b - to * round);
}

}

bool controllers_old() {
    static const bool old = std::getenv("OMC_LAYOUT_CONTROLLERS_OLD") != nullptr;
    return old;
}

bool steps(AnimChannel c) {
    return c == AnimChannel::Visible || c == AnimChannel::Grey || c == AnimChannel::Texture || c == AnimChannel::Event || c == AnimChannel::Text || c == AnimChannel::Enabled || c == AnimChannel::Sound;
}

bool read_more_channel(const XmlNode& c, AnimTrack& tr) {
    if (controllers_old()) return false;
    const std::string type = c.attr_or("type", "");
    const int side = side_index(c.attr_or("side", ""));
    if (type == "Anchor") {
        if (side < 0) return false;
        tr.channel = nth(AnimChannel::LeftAt, side);
        return true;
    }
    if (type == "LayerUV") {
        if (side < 0) return false;
        tr.layer = layer_of(c);
        const bool lock = truthy(c.attr_or("sidelock", ""));
        if (lock && side < 2) return false;
        tr.channel = lock ? AnimChannel::LayerV : nth(AnimChannel::LayerLeft, side);
        tr.base = lock && side == 3 ? 1.0f : 0.0f;
        return true;
    }
    if (type == "Dimension") {
        const std::string which = c.attr_or("dimension", "");
        if (which != "Width" && which != "Height") return false;
        tr.channel = which == "Width" ? AnimChannel::Width : AnimChannel::Height;
        tr.percent = truthy(c.attr_or("percentage", ""));
        tr.added = truthy(c.attr_or("relative", ""));
        return true;
    }
    if (type == "Color") tr.channel = AnimChannel::Red;
    else if (type == "Desaturation") tr.channel = AnimChannel::Grey;
    else if (type == "Texture") tr.channel = AnimChannel::Texture;
    else if (type == "Event") tr.channel = AnimChannel::Event;
    else if (type == "Text") tr.channel = AnimChannel::Text;
    else if (type == "Enabled") tr.channel = AnimChannel::Enabled;
    else if (type == "Sound") tr.channel = AnimChannel::Sound;
    else if (type == "Rotation") tr.channel = c.attr_or("layer", "").empty() ? AnimChannel::Turn : AnimChannel::LayerTurn;
    else if (type == "AnimationSpeed") {
        tr.channel = AnimChannel::Speed;
        tr.other = c.attr_or("animation", "");
        if (tr.other.empty()) return false;
    } else if (type == "Style") {
        tr.channel = AnimChannel::Style;
        tr.style[0] = c.attr_or("style1", "");
        tr.style[1] = c.attr_or("style2", "");
        if (tr.style[0].empty() && tr.style[1].empty()) return false;
    }
    else return false;
    if (tr.channel == AnimChannel::Texture || tr.channel == AnimChannel::LayerTurn) tr.layer = layer_of(c);
    return true;
}

bool read_key_word(const XmlNode& key, const AnimTrack& tr, std::string& word) {
    const char* name = tr.channel == AnimChannel::Event ? "event" : tr.channel == AnimChannel::Sound ? "sound" : tr.channel == AnimChannel::Text ? "text" : "image";
    word = key.attr_or(name, "");
    return !word.empty() || tr.channel == AnimChannel::Text;
}

bool sizes_move(const std::vector<PaintProps>& props) {
    for (const PaintProps& p : props)
        if (p.clips)
            for (const AnimClip& c : *p.clips)
                for (const AnimTrack& tr : c.tracks)
                    if (sizes(tr.channel)) return true;
    return false;
}

std::shared_ptr<const SizeRule> size_rule_of(const Frame& f) {
    auto rule = std::make_shared<SizeRule>();
    for (const XmlNode& n : f.props) {
        if (n.name == "Width") rule->wide = std::atof(n.attr_or("val", "0").c_str()) > 0.0;
        if (n.name == "Height") rule->tall = std::atof(n.attr_or("val", "0").c_str()) > 0.0;
        if (n.name == "Text" && f.type == "Label" && !n.attr_or("val", "").empty()) rule->wide = rule->tall = true;
        if (n.name != "Anchor") continue;
        std::string to = n.attr_or("relative", "");
        std::replace(to.begin(), to.end(), '\\', '/');
        const std::string side = n.attr_or("side", "");
        const float offset = float(std::atof(n.attr_or("offset", "0").c_str()));
        if (side.empty() && (to.empty() || to == "$parent" || to == "$this")) continue;
        if (to.empty() || to == "$this") to = "$parent";
        else if (to[0] != '$') to = "$parent/" + to;
        const std::string pos = n.attr_or("pos", "Min");
        const float at = pos == "Max" ? 1.0f : pos == "Mid" ? 0.5f : 0.0f;
        for (int i = 0; i < 4; ++i) {
            if (!side.empty() && side_index(side) != i) continue;
            const float whole = float(i % 2);
            rule->pulls.push_back({1u << i, side.empty() ? whole : at, side.empty() && i % 2 ? -offset : offset, to});
        }
    }
    return rule;
}

std::vector<Rect> LayoutAnimator::resized(const Extras& extras) const {
    const std::size_t n = frames_.size();
    std::vector<Rect> out(n);
    for (std::size_t i = 0; i < n; ++i) out[i] = base_[i].rect;
    const bool any = std::any_of(extras.begin(), extras.end(), [](const auto& e) {
        return std::any_of(e.second.begin(), e.second.end(), [](const Extra& x) { return sizes(x.track->channel); });
    });
    if (!any) return out;
    struct Pull {
        unsigned side;
        std::size_t to;
        float at, offset;
    };
    std::vector<std::vector<Pull>> pulls(n);
    for (std::size_t i = 0; i < n; ++i)
        if (props_[i].size_rule)
            for (const AnchorPull& p : props_[i].size_rule->pulls) pulls[i].push_back({p.side, resolve(i, p.frame), p.at, p.offset});
    std::vector<Edge> across(n), down(n);
    for (int pass = 0; pass < kMostPasses; ++pass) {
        bool moved = false;
        for (std::size_t i = 0; i < n; ++i) {
            const auto own = extras.find(i);
            const Rect& r = base_[i].rect;
            for (int axis = 0; axis < 2; ++axis) {
                std::vector<Edge>& edges = axis ? down : across;
                Side side[2];
                bool grows = false;
                float grow = 0.0f;
                for (const Pull& p : pulls[i]) {
                    const int k = p.side == kAnchorLeft ? 0 : p.side == kAnchorRight ? 1 : p.side == kAnchorTop ? 2 : 3;
                    if (k / 2 != axis) continue;
                    Side& s = side[k % 2];
                    const Rect to = p.to == kNone ? r : base_[p.to].rect;
                    const Edge e = p.to == kNone ? Edge{} : edges[p.to];
                    s = {true, (axis ? to.y : to.x) + (axis ? to.h : to.w) * p.at + p.offset, e.lo + (e.hi - e.lo) * p.at};
                    if (own == extras.end()) continue;
                    for (const Extra& x : own->second)
                        if (x.track->channel == nth(AnimChannel::LeftAt, k)) s.move += x.v - p.offset;
                }
                if (own != extras.end())
                    for (const Extra& x : own->second) {
                        if (x.track->channel != (axis ? AnimChannel::Height : AnimChannel::Width)) continue;
                        const float laid = axis ? r.h : r.w, v = x.track->percent ? laid * x.v / 100.0f : x.v;
                        grows = true;
                        grow = std::max(0.0f, x.track->added ? laid + v : v) - laid;
                    }
                const Edge above = parent_[i] == kNone ? Edge{} : edges[parent_[i]];
                const bool sized = props_[i].size_rule && (axis ? props_[i].size_rule->tall : props_[i].size_rule->wide);
                const Edge now = carried(side[0], side[1], above, sized, grows, grow);
                moved = moved || std::fabs(now.lo - edges[i].lo) > 1.0e-4f || std::fabs(now.hi - edges[i].hi) > 1.0e-4f;
                edges[i] = now;
            }
        }
        if (!moved) break;
    }
    for (std::size_t i = 0; i < n; ++i) {
        Rect& r = out[i];
        r.x += across[i].lo;
        r.w = std::max(0.0f, r.w + across[i].hi - across[i].lo);
        r.y += down[i].lo;
        r.h = std::max(0.0f, r.h + down[i].hi - down[i].lo);
    }
    return out;
}

bool LayoutAnimator::dress(std::size_t frame, const std::vector<Extra>* extras) {
    const auto plain = plain_.find(frame);
    PaintProps& out = props_[frame];
    if (plain == plain_.end()) {
        const bool grey = parent_[frame] != kNone && props_[parent_[frame]].grey, stopped = parent_[frame] != kNone && props_[parent_[frame]].disabled;
        const bool same = out.grey == grey && out.disabled == stopped;
        out.grey = grey;
        out.disabled = stopped;
        return !same;
    }
    const PaintProps was = out;
    const PaintProps& own = plain->second;
    out.has_color = own.has_color;
    out.r = own.r;
    out.g = own.g;
    out.b = own.b;
    out.style = own.style;
    out.style_to.clear();
    out.style_mix = out.turn = 0.0f;
    out.has_text = base_[frame].worded;
    out.disabled = parent_[frame] != kNone && props_[parent_[frame]].disabled;
    std::string text = base_[frame].text;
    out.grey = parent_[frame] != kNone && props_[parent_[frame]].grey;
    for (int l = 0; l < PaintProps::kLayers; ++l) {
        const float u = out.layer[l].u_off;
        out.layer[l] = own.layer[l];
        out.layer[l].u_off = u;
    }
    const bool tinted = frames_[frame].type == "Image" || !own.layer[0].texture.empty();
    if (extras)
        for (const Extra& x : *extras) {
            const AnimTrack& tr = *x.track;
            PaintLayer& l = out.layer[tr.layer];
            switch (tr.channel) {
                case AnimChannel::Red: out.r = byte_of(x.v); break;
                case AnimChannel::Green: out.g = byte_of(x.v); break;
                case AnimChannel::Blue: out.b = byte_of(x.v); break;
                case AnimChannel::Grey: out.grey = out.grey || x.v >= 0.5f; break;
                case AnimChannel::LayerV: l.v_off = x.v - tr.base; break;
                case AnimChannel::LayerLeft: l.left = x.v; break;
                case AnimChannel::LayerRight: l.right = x.v; break;
                case AnimChannel::LayerTop: l.top = x.v; break;
                case AnimChannel::LayerBottom: l.bottom = x.v; break;
                case AnimChannel::Texture: l.texture = tr.words[std::size_t(x.v)]; break;
                case AnimChannel::Style:
                    out.style = tr.style[0].empty() ? own.style : tr.style[0];
                    out.style_to = tr.style[1].empty() ? own.style : tr.style[1];
                    out.style_mix = std::clamp(x.v, 0.0f, 1.0f);
                    if (out.style_mix >= 1.0f) out.style = out.style_to;
                    if (out.style_mix >= 1.0f || out.style_mix <= 0.0f) out.style_to.clear();
                    break;
                case AnimChannel::Turn: out.turn = x.v; break;
                case AnimChannel::LayerTurn: l.turn = x.v; break;
                case AnimChannel::Enabled: out.disabled = out.disabled || x.v < 0.5f; break;
                case AnimChannel::Text:
                    text = tr.words[std::size_t(x.v)];
                    if (words) text = words(text);
                    out.has_text = !text.empty();
                    break;
                default: break;
            }
            if (tr.channel == AnimChannel::Blue && tinted) out.has_color = true;
        }
    out.turns = out.turn != 0.0f || was.turn != 0.0f;
    for (int l = 0; l < PaintProps::kLayers; ++l) out.turns = out.turns || out.layer[l].turn != 0.0f || was.layer[l].turn != 0.0f;
    const bool said = frames_[frame].text != text || was.has_text != out.has_text;
    frames_[frame].text = std::move(text);
    return said || !same_look(was, out);
}

double LayoutAnimator::gone(const Playback& p, double until) const {
    double run = (until - p.since) / 1000.0;
    for (const Pace& x : p.paces) {
        const Playback& q = plays_[x.play];
        if (!q.touched) continue;
        const AnimTrack& tr = clip_of(q).tracks[x.track];
        const double from = tr.loop ? q.phase[x.track] : q.at;
        const auto at = [&](double t_ms) { return q.playing ? from + q.dir * (t_ms - q.since) / 1000.0 : from; };
        if (!q.playing || reduced_motion()) {
            run = pace_at(tr, q.playing && !tr.loop ? (q.dir > 0 ? q.length : 0.0) : from) * (until - p.since) / 1000.0;
            continue;
        }
        const double a = at(p.since), b = at(until);
        run = b >= a ? pace_sum(tr, a, b) : pace_sum(tr, b, a);
    }
    return std::max(0.0, run);
}

double LayoutAnimator::when(const Playback& p, double seconds, double until) const {
    if (p.paces.empty()) return p.since + seconds * 1000.0;
    if (gone(p, until) < seconds) return std::numeric_limits<double>::infinity();
    double lo = p.since, hi = until;
    for (int i = 0; i < 60 && hi - lo > 1.0e-7; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (gone(p, mid) < seconds) lo = mid;
        else hi = mid;
    }
    return hi;
}

void LayoutAnimator::pair_paces() {
    for (std::size_t q = 0; q < plays_.size(); ++q) {
        const AnimClip& clip = clip_of(plays_[q]);
        for (std::size_t k = 0; k < clip.tracks.size(); ++k) {
            const AnimTrack& tr = clip.tracks[k];
            if (tr.channel != AnimChannel::Speed || plays_[q].targets[k] == kNone) continue;
            bool found = false;
            for (std::size_t p = 0; p < plays_.size(); ++p) {
                if (p == q || plays_[p].frame != plays_[q].targets[k] || clip_of(plays_[p]).name != tr.other) continue;
                plays_[p].paces = {Pace{q, k}};
                found = true;
            }
            const std::string what = "animation " + tr.other;
            if (!found && std::find(unresolved_.begin(), unresolved_.end(), what) == unresolved_.end()) unresolved_.push_back(what);
        }
    }
}

double LayoutAnimator::next_event(const Playback& p, double until, std::vector<std::pair<std::size_t, std::size_t>>& due) const {
    double first = std::numeric_limits<double>::infinity();
    due.clear();
    if (!p.playing || p.dir < 0) return first;
    const AnimClip& clip = clip_of(p);
    for (std::size_t k = 0; k < clip.tracks.size(); ++k) {
        const AnimTrack& tr = clip.tracks[k];
        if ((tr.channel != AnimChannel::Event && tr.channel != AnimChannel::Sound) || p.targets[k] == kNone || (tr.loop && reduced_motion())) continue;
        for (std::size_t j = 0; j < tr.keys.size(); ++j) {
            double at = p.since + (tr.keys[j].t - (tr.loop ? p.phase[k] : p.at)) * 1000.0;
            if (!p.paces.empty()) {
                constexpr double kSameSeconds = 1.0e-9;
                const double heard = p.heard < p.since ? -1.0e-6 : gone(p, p.heard);
                double need = tr.keys[j].t - (tr.loop ? p.phase[k] : p.at);
                if (tr.loop && need <= heard + kSameSeconds) need += (std::floor((heard + kSameSeconds - need) / tr.keys.back().t) + 1.0) * tr.keys.back().t;
                if (need <= heard + kSameSeconds) continue;
                at = when(p, need, until);
            } else if (tr.loop) {
                const double round = double(tr.keys.back().t) * 1000.0;
                if (at <= p.heard + kSameMs) at += (std::floor((p.heard + kSameMs - at) / round) + 1.0) * round;
            } else if (reduced_motion() && at > p.since) {
                at = p.since;
            }
            if (at <= p.heard + kSameMs || at > first + kSameMs) continue;
            if (at < first - kSameMs) {
                first = at;
                due.clear();
            }
            due.push_back({k, j});
        }
    }
    return first;
}

void LayoutAnimator::hear(double until) {
    struct Said {
        std::size_t play, track, key;
    };
    std::vector<std::pair<std::size_t, std::size_t>> due;
    for (int guard = 0; guard < kMostEvents; ++guard) {
        double first = std::numeric_limits<double>::infinity();
        std::vector<Said> said;
        for (std::size_t p = 0; p < plays_.size(); ++p) {
            const double at = next_event(plays_[p], until, due);
            if (at > until || at > first + kSameMs) continue;
            if (at < first - kSameMs) said.clear();
            first = std::min(first, at);
            for (const auto& [track, key] : due) said.push_back({p, track, key});
        }
        if (said.empty()) break;
        now_ = std::max(now_, first);
        for (const Said& s : said) plays_[s.play].heard = std::max(plays_[s.play].heard, now_);
        for (const Said& s : said) {
            const AnimTrack& tr = clip_of(plays_[s.play]).tracks[s.track];
            const std::string word = tr.words[std::size_t(tr.keys[s.key].v)];
            if (tr.channel == AnimChannel::Sound) sounds_.push_back(word);
            else deliver(plays_[s.play].targets[s.track], word);
        }
    }
    now_ = std::max(now_, until);
}

}
