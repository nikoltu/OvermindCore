#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/ui/layout.hpp"

namespace omc::ui {

inline constexpr char kActiveStateProp[] = "ActiveState";

bool layout_anim_old();
bool reduced_motion();
void set_reduced_motion(bool on);
float still_loop_value(const std::vector<LoopKey>& keys);

float track_value(const AnimTrack& track, double seconds);
AnimClip read_clip(const core::XmlNode& animation);
bool read_more_channel(const core::XmlNode& controller, AnimTrack& track);
bool read_key_word(const core::XmlNode& key, const AnimTrack& track, std::string& word);
bool steps(AnimChannel channel);
bool sizes_move(const std::vector<PaintProps>& props);
std::shared_ptr<const SizeRule> size_rule_of(const Frame& frame);
unsigned anchor_sides(const core::XmlNode& anchor);
core::XmlNode active_state_node(const FrameStateGroup& group, const FrameState& state);
ActiveState active_state_of(const core::XmlNode& node);
bool choose_state(Frame& root, const StateChoice& choice);

class LayoutAnimator {
public:
    void clear();
    void bind(const std::vector<SolvedFrame>& frames, const std::vector<PaintProps>& props, double t_ms);
    void step(double t_ms);

    void raise(std::size_t frame, const std::string& event);
    void hover(const std::string& owner, bool on);

    const std::vector<SolvedFrame>& frames() const { return frames_; }
    const std::vector<PaintProps>& props() const { return props_; }
    const std::vector<Rect>& changed() const { return changed_; }
    bool active() const;
    double clock_ms() const { return now_; }
    std::vector<std::string> unread() const;
    std::vector<std::string> take_sounds() { return std::exchange(sounds_, {}); }
    std::function<std::string(const std::string&)> words;

private:
    struct Extra {
        const AnimTrack* track = nullptr;
        float v = 0.0f;
    };
    using Extras = std::map<std::size_t, std::vector<Extra>>;
    struct Base {
        Rect rect;
        float alpha = 1.0f;
        bool hidden = false;
        float blur = 0.0f;
        std::string text;
        bool worded = false;
    };
    struct Pace {
        std::size_t play, track;
    };
    struct Playback {
        std::size_t frame = 0;
        std::size_t clip = 0;
        std::vector<std::size_t> sources;
        std::vector<std::size_t> targets;
        std::vector<double> phase;
        std::vector<Pace> paces;
        double length = 0.0;
        double at = 0.0;
        double since = 0.0;
        double heard = 0.0;
        unsigned long long serial = 0;
        int dir = 1;
        bool looping = false;
        bool playing = false;
        bool touched = false;
    };

    const AnimClip& clip_of(const Playback& p) const { return (*props_[p.frame].clips)[p.clip]; }
    double position(const Playback& p) const;
    double phase_of(const Playback& p, std::size_t track) const;
    bool running(const Playback& p) const;
    void anchor(Playback& p);
    double gone(const Playback& p, double until) const;
    double when(const Playback& p, double seconds, double until) const;
    void pair_paces();
    void act(std::size_t play, const AnimCue& cue);
    void deliver(std::size_t frame, const std::string& event);
    std::size_t resolve(std::size_t from, const std::string& path) const;
    void pose();
    void hear(double until);
    double next_event(const Playback& p, double until, std::vector<std::pair<std::size_t, std::size_t>>& due) const;
    std::vector<Rect> resized(const Extras& extras) const;
    bool dress(std::size_t frame, const std::vector<Extra>* extras);

    std::vector<SolvedFrame> frames_;
    std::vector<PaintProps> props_;
    std::vector<Base> base_;
    std::map<std::size_t, PaintProps> plain_;
    std::vector<std::size_t> parent_;
    std::vector<std::size_t> owner_;
    std::vector<std::string> path_;
    std::vector<char> shown_;
    std::vector<char> unseen_;
    std::vector<Playback> plays_;
    std::vector<Rect> changed_;
    std::map<std::string, bool> hover_;
    std::vector<std::string> unresolved_;
    std::vector<std::string> sounds_;
    double now_ = 0.0;
    unsigned long long serial_ = 0;
};

}
