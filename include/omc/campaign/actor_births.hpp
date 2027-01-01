#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/script/state.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::campaign {

inline constexpr char kGlobalScope[] = "::global.";

std::string global_actor(const std::string& name);
bool scope_actor(const std::string& name);
bool global_refs_old();
bool noise_target_old();

inline constexpr std::int64_t kLooseHost = -(std::int64_t(1) << 40);
inline std::int64_t loose_host(std::int64_t handle) { return kLooseHost - handle; }

struct ActorRef {
    std::int64_t host = 0;
    std::string actor;
    std::uint64_t point = 0;
    bool set() const { return host != 0 || point != 0; }
};

struct ActorRefs {
    std::map<std::string, ActorRef> names;
    std::size_t units = 0;
    bool begun = false, made = false;
    std::map<std::int64_t, std::array<double, 3>> places;

    const ActorRef* find(const std::string& actor_name) const;
    bool kept() const { return made || !names.empty() || !places.empty(); }
    void save(script::StateWriter& w) const;
    void restore(script::StateReader& r);
};

struct BirthStep {
    enum class Kind { Make, Refer, Forget, Tell };
    Kind kind = Kind::Make;
    std::string actor;
    std::string family;
    std::string text;
    std::array<double, 2> offset{};
};

struct ActorBirths {
    std::vector<BirthStep> steps;
    std::vector<std::string> unread;
};

const ActorBirths& unit_births(const data::Catalog& cat, const std::string& unit_type);
const ActorBirths& doodad_births(const data::Catalog& cat, const std::string& doodad_type);
const ActorBirths& actor_births(const data::Catalog& cat, const std::string& actor);
bool scoped_child(const data::Catalog& cat, const std::string& unit_type, const std::string& name, std::string& actor);

}
