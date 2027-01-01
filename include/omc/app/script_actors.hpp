#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/render/actor.hpp"

namespace omc::app {

struct MatchContext;
struct MatchScene;

struct ScriptActors {
    struct ScriptActorMessage {
        std::uint32_t unit = 0;
        std::string actor;
        std::vector<std::string> words;
    };
    struct ScriptPoint {
        std::uint64_t host = 0;
        std::string model;
        std::vector<std::string> pending;
    };
    struct ScriptDoodad {
        render::ActorInstance inst;
        const formats::Model* base = nullptr;
        const formats::Model* swapped = nullptr;
        std::string swapped_name;
    };

    struct Said {
        enum class To : std::uint8_t { Unit, NewPoint, Point, Doodads };
        To to = To::Unit;
        std::uint64_t id = 0;
        std::string actor, text;
        std::vector<int> doodads;
    };

    std::vector<Said> said;
    std::size_t said_limit = 4096;
    std::set<std::string> anim_types;
    std::vector<ScriptActorMessage> pending;
    std::size_t messages_applied = 0;
    std::vector<ScriptPoint> points;
    std::unordered_map<int, ScriptDoodad> doodads;
    std::unordered_map<int, std::size_t> doodad_index;
    std::vector<std::pair<std::vector<int>, std::string>> doodad_pending;
    std::size_t doodad_applied = 0;
    std::size_t point_applied = 0;
    std::size_t point_drawn = 0;
    std::size_t doodad_drawn = 0;
    std::set<std::pair<std::uint32_t, std::string>> attach_keys;
    std::size_t attach_scaled = 0;
    std::size_t attach_hidden = 0;

    void keep(const MatchContext& ctx, Said one);
    std::vector<Said> said_to_the_living(const MatchContext& ctx) const;
    void say_again(const MatchContext& ctx, MatchScene& scene, const std::vector<Said>& all);
    bool message(const MatchContext& ctx, std::uint32_t id, const std::string& actor, const std::string& message);
    bool type_anims(const MatchContext& ctx, MatchScene& scene, const std::map<std::string,
        std::vector<std::pair<std::string, bool>>>& all);
    void reset_type_anims(const MatchContext& ctx);
    void flush_messages(const MatchContext& ctx, MatchScene& scene);
    std::uint64_t point_create(const MatchContext& ctx, MatchScene& scene, const std::string& model);
    bool point_send(const MatchContext& ctx, MatchScene& scene, std::uint64_t id, const std::string& message);
    void advance_doodads(float fx_dt_ms);
    void flush_points(const MatchContext& ctx, MatchScene& scene);
    std::size_t doodad_message(const MatchContext& ctx, MatchScene& scene, const std::vector<int>& ids,
        const std::string& message);
    std::size_t apply_doodad_message(const MatchContext& ctx, MatchScene& scene, const std::vector<int>& ids,
        const std::string& message);
};

}
