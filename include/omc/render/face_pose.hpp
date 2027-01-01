#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "omc/formats/face.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/mat4.hpp"

namespace omc::render {

struct VoicePlace {
    virtual ~VoicePlace() = default;
    virtual double played_seconds(int voice) const = 0;
};

struct VoiceLoudness {
    static constexpr float kStep = 0.01f;
    std::vector<float> levels;
    float at(double seconds) const;
    float seconds() const { return float(levels.size()) * kStep; }
};

VoiceLoudness voice_loudness(const std::int16_t* samples, std::size_t frames, int channels, std::uint32_t rate);

struct FaceLine {
    std::shared_ptr<const formats::FaceActor> actor;
    const formats::FaceClip* clip = nullptr;
    std::vector<int> node_channel;
    VoiceLoudness loudness;
    int open = -1;
    std::vector<float> beside_open;

    void values(double seconds, std::vector<float>& channels) const;
    float weight(double seconds) const;
};

std::shared_ptr<const FaceLine> face_line(std::shared_ptr<const formats::FaceActor> actor, std::string_view line);

bool face_old();
bool face_loudness_on();
std::shared_ptr<const FaceLine> face_line(std::shared_ptr<const formats::FaceActor> actor, VoiceLoudness loudness);

struct FaceOver {
    std::shared_ptr<const formats::FaceActor> actor;
    std::vector<float> channels;
    float weight = 0.0f;
    bool any() const { return actor && weight > 0.0f; }
};

class FaceTalk {
public:
    static constexpr double kCloseMs = 80.0;
    static constexpr double kLeaveMs = 80.0;

    void start(std::shared_ptr<const FaceLine> line, int voice);
    void stop() { start(nullptr, -1); }
    void step(const VoicePlace& place, double now_ms);
    const FaceOver& over() const { return over_; }
    bool idle() const { return !line_ && !over_.any(); }

private:
    void leave();

    std::shared_ptr<const FaceLine> line_;
    int voice_ = -1;
    bool heard_ = false;
    double step_ms_ = 0.0, left_ms_ = 0.0;
    float left_weight_ = 0.0f;
    std::vector<float> left_;
    FaceOver over_;
};

struct SceneFace {
    std::uint32_t unit = 0;
    std::string who;
    const formats::Model* model = nullptr;
    FaceOver over;
    std::vector<std::uint32_t> looks{};
};

inline std::vector<SceneFace>& scene_faces() {
    static thread_local std::vector<SceneFace> faces;
    return faces;
}

struct FaceWorn {
    const FaceOver* over = nullptr;
    std::shared_ptr<const std::vector<int>> bones;
    explicit operator bool() const { return over != nullptr; }
};

FaceWorn face_worn(const formats::Model& model, std::uint32_t unit);
std::vector<int> face_bones(const formats::Model& model, const formats::FaceActor& actor);
formats::FacePlace face_on_body(const formats::FacePlace& body, const formats::FaceBone& bone, const std::vector<float>& values, float weight);
void face_apply(const formats::Model& model, const std::vector<int>& bones, const FaceOver& over, std::vector<Mat4>& world);

struct FaceName {
    std::string unit, model;
    bool window = false;
    bool none() const { return unit.empty() && model.empty(); }
    bool operator<(const FaceName& o) const { return std::tie(unit, model, window) < std::tie(o.unit, o.model, o.window); }
    bool operator==(const FaceName& o) const { return std::tie(unit, model, window) == std::tie(o.unit, o.model, o.window); }
};

struct FaceFound {
    std::string file;
    std::vector<std::uint32_t> looks{};
};

struct FaceSpeaker {
    std::uint32_t unit = 0;
    std::string who;
    FaceName name;
};

struct FaceVoice {
    std::string line;
    std::function<std::vector<std::uint8_t>()> sound;
};

class FaceStage {
public:
    using Find = std::function<FaceFound(const FaceName& who)>;
    using Load = std::function<std::vector<std::uint8_t>(const std::string& file)>;

    FaceStage(Find find, Load load) : find_(std::move(find)), load_(std::move(load)) {}
    ~FaceStage();
    FaceStage(const FaceStage&) = delete;
    FaceStage& operator=(const FaceStage&) = delete;

    void warm();
    void prepare(const FaceName& who, const FaceVoice& voice) { ask(who, voice, false); }
    void speak(const std::vector<FaceSpeaker>& who, const FaceVoice& line, int voice);
    void step(const VoicePlace& place, double now_ms, std::vector<SceneFace>& out);
    bool ready();

private:
    using Key = std::pair<FaceName, std::string>;
    struct Job {
        Key key;
        FaceVoice voice;
    };
    struct Line {
        std::shared_ptr<const FaceLine> line;
        std::vector<std::uint32_t> looks{};
    };
    struct Talk {
        FaceTalk talk;
        std::vector<std::uint32_t> looks{};
        Key waits;
        int voice = -1;
        bool waiting = false;
    };
    struct Known {
        std::map<FaceName, FaceFound> found;
        std::map<std::string, std::shared_ptr<const formats::FaceActor>> actors;
        std::map<std::pair<std::string, std::string>, std::shared_ptr<const FaceLine>> lines;
    };
    void ask(const FaceName& who, const FaceVoice& voice, bool now);
    void put(Job job, bool now);
    void work();
    Line make(const Job& job, Known& known) const;
    std::shared_ptr<const FaceLine> read(const std::string& file, const FaceVoice& voice, Known& known) const;

    Find find_;
    Load load_;
    std::map<std::pair<std::uint32_t, std::string>, Talk> talks_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::map<Key, Line> lines_;
    bool busy_ = false, over_ = false;
    std::thread worker_;
};

}
