#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/campaign/scene_state.hpp"

namespace omc::campaign {

std::string scene_difference(const SceneState& whole, const SceneState& cut);

struct SceneRun {
    std::int64_t ticks = 0;
    SceneState after;
};

class SceneRecord {
public:
    bool load(const std::string& path);
    bool append(const std::string& path, const std::string& name, const SceneRun& run);
    const SceneRun* find(const std::string& name) const;

private:
    std::map<std::string, SceneRun> runs_;
};

struct SceneTraceSettings {
    bool list = false;
    std::string record;
    int skip_percent = -1;
    static SceneTraceSettings from_environment();
};

class SceneStateTrace {
public:
    using Drawn = std::function<void(SceneState&, const std::map<std::size_t, std::string>& names)>;
    using Skip = std::function<bool()>;
    using Say = std::function<void(const std::string&)>;
    explicit SceneStateTrace(SceneTraceSettings settings = SceneTraceSettings::from_environment(), Say say = {});
    void step(const MissionScript& script, const sim::World& world, int player, const Drawn& drawn, const Skip& skip = {});

private:
    void list(const SceneState& after);
    void compare(const SceneRun& run);
    void skip_when_due(const MissionScript& script, std::int64_t now, const Skip& skip);

    SceneTraceSettings settings_;
    Say say_;
    SceneRecord record_;
    SceneState before_;
    std::map<std::string, int> seen_;
    std::string name_, key_;
    std::int64_t due_ = -1, began_ = 0, ended_ = 0, skippable_from_ = -1, skippable_ticks_ = 0;
    std::uint64_t skipped_ = 0;
    std::size_t known_ = kEveryUnit;
    bool scene_ = false, no_length_said_ = false;
    int scenes_ = 0;
};

const char* scene_call_state(const std::string& native, bool bound);
void trace_scene_calls(MissionScript& script, std::function<void(const std::string&)> say = {});

}
