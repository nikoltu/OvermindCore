#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "omc/core/fixed.hpp"
#include "omc/sim/rng.hpp"

namespace omc::script {
class StateWriter;
class StateReader;
}

namespace omc::campaign {

enum class SceneKind : std::uint8_t { Unit, Object };
enum class SceneLoop : std::uint8_t { Once, Loop, LoopVariation, Hold };
enum class SceneFinish : std::uint8_t { Completed, Replaced, Stopped, Missing };

inline constexpr std::int64_t kSceneSecond = 1000000;
inline constexpr std::int64_t kSceneTick = kSceneSecond / 16;

struct SceneTarget {
    SceneKind kind = SceneKind::Unit;
    std::uint32_t id = 0;
    bool operator==(const SceneTarget& o) const { return kind == o.kind && id == o.id; }
    bool operator<(const SceneTarget& o) const { return kind != o.kind ? kind < o.kind : id < o.id; }
};

struct SceneClip {
    std::string name;
    std::int64_t length = 0;
    std::uint32_t frequency = 1;
};

struct ScenePoint {
    sim::Fixed x, y, z;
};

struct SceneSource {
    virtual ~SceneSource() = default;
    virtual std::vector<SceneClip> clips(const SceneTarget& target, const std::string& group) = 0;
    virtual bool pose(const SceneTarget&, ScenePoint&, sim::Fixed&) { return false; }
};

struct ScenePlay {
    std::string group;
    std::int32_t variation = -1;
    std::string layer;
    std::int32_t priority = 0;
    SceneLoop loop = SceneLoop::Once;
    std::int64_t blend_in = 0, blend_out = 0;
    std::int64_t duration = 0;
    sim::Fixed rate = sim::Fixed::from_int(1);
    bool queue = false;
};

struct SceneLook {
    std::string part;
    bool at_unit = false;
    SceneTarget unit;
    ScenePoint point;
    sim::Fixed yaw_limit = sim::Fixed::from_raw(12868), pitch_limit = sim::Fixed::from_raw(6434);
    sim::Fixed speed;
};

struct ScenePose {
    SceneTarget target;
    std::string layer;
    std::int32_t priority = 0;
    std::int32_t play = 0;
    std::string group, clip;
    std::int64_t time = 0;
    std::int64_t time_per_second = 0;
    sim::Fixed weight;
    bool loops = false;
};

struct SceneLookPose {
    SceneTarget target;
    std::string part;
    sim::Fixed yaw, pitch;
};

struct SceneEvent {
    std::int32_t play = 0;
    SceneTarget target;
    std::string layer, group;
    SceneFinish how = SceneFinish::Completed;
};

class SceneAnimation {
public:
    explicit SceneAnimation(SceneSource& source, std::uint64_t seed = 1) : source_(source), rng_(seed) {}

    std::int32_t play(const SceneTarget& target, const ScenePlay& how);
    bool stop(std::int32_t play, std::int64_t blend_out);
    bool stop_layer(const SceneTarget& target, const std::string& layer, std::int64_t blend_out);
    bool stop_all(const SceneTarget& target, std::int64_t blend_out);
    bool set_time_scale(const SceneTarget& target, sim::Fixed scale);
    bool set_rate(std::int32_t play, sim::Fixed rate);
    bool set_idle(const SceneTarget& target, const std::string& group, std::int64_t blend_in);
    bool play_idle(const SceneTarget& target, std::int64_t blend_in);
    bool look_at(const SceneTarget& target, const SceneLook& how);
    bool look_away(const SceneTarget& target, const std::string& part);
    void forget(const SceneTarget& target);
    void clear();

    void advance();
    bool next_event(SceneEvent& out);

    bool playing(std::int32_t play) const;
    std::vector<ScenePose> poses() const;
    std::vector<ScenePose> poses(const SceneTarget& target) const;
    std::vector<SceneLookPose> looks() const;

    void write(script::StateWriter& w) const;
    bool read(script::StateReader& r);
    std::vector<std::uint8_t> save() const;
    bool restore(const std::vector<std::uint8_t>& bytes, std::string& error);

    struct Track {
        std::int32_t id = 0;
        ScenePlay how;
        std::string clip;
        std::int64_t clip_length = 0;
        std::int64_t length = 0;
        std::int64_t elapsed = 0;
        std::int64_t age = 0;
        std::int64_t out_age = 0, out = -1;
        bool idle = false;
        bool reported = false;
    };
    struct Waiting {
        std::int32_t id = 0;
        ScenePlay how;
    };
    struct Layer {
        std::string name;
        std::int32_t priority = 0;
        std::vector<Track> tracks;
        std::vector<Waiting> queue;
    };
    struct Look {
        SceneLook how;
        sim::Fixed yaw, pitch;
        bool leaving = false;
    };
    struct Actor {
        SceneTarget target;
        sim::Fixed scale = sim::Fixed::from_int(1);
        std::string idle;
        std::int64_t idle_blend = 0;
        std::vector<Layer> layers;
        std::vector<Look> looks;
    };

private:
    Actor& actor(const SceneTarget& target);
    Actor* find(const SceneTarget& target);
    static Layer* layer_of(Actor& a, const std::string& name);
    bool pick(const SceneTarget& target, Track& track);
    bool start(Actor& a, Layer& l, std::int32_t id, const ScenePlay& how, bool idle, std::int64_t carry, bool closing = false);
    bool start_idle(Actor& a, Layer& l, std::int64_t blend_in, bool closing = false);
    void report(const Actor& a, const Layer& l, Track& t, SceneFinish how);
    void drop_queue(const Actor& a, Layer& l, SceneFinish how);
    void cut(Actor& a, Layer& l, std::int64_t blend_out);
    void step(Actor& a, Layer& l);
    bool step(Actor& a, Look& k);
    void tidy();

    SceneSource& source_;
    sim::Rng rng_;
    std::map<SceneTarget, Actor> actors_;
    std::deque<SceneEvent> events_;
    std::int32_t next_id_ = 1;
};

}
