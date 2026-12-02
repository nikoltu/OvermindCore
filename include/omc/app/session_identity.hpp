#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/core/sha256.hpp"

namespace omc::app {

inline constexpr uint32_t kNetProtocolVersion = 1;

struct SessionSlot {
    std::string name;
    int32_t race = 0;
    int32_t team = -1;
    int32_t controller = 0;

    bool operator==(const SessionSlot& o) const {
        return name == o.name && race == o.race && team == o.team && controller == o.controller;
    }
};

struct SessionIdentity {
    uint32_t protocol = kNetProtocolVersion;
    std::string engine_version;
    std::string commit;
    bool dirty = false;
    std::string diff_hash;
    std::string install_build;
    uint64_t data_hash = 0;
    uint64_t ruleset_hash = 0;
    std::string map_id;
    core::Sha256Digest map_sha256{};
    std::string platform;
    std::vector<SessionSlot> slots;
    int32_t turn_ticks = 0;
    bool network = false;
    int64_t start_time = 0;
    int32_t local_slot = -1;

    bool operator==(const SessionIdentity& o) const;
    bool operator!=(const SessionIdentity& o) const { return !(*this == o); }
};

enum class IdentityField : uint8_t {
    Protocol = 0,
    EngineVersion = 1,
    Commit = 2,
    LocalChanges = 3,
    InstallBuild = 4,
    DataHash = 5,
    RulesetHash = 6,
    Map = 7,
};

struct IdentityRefusal {
    IdentityField field = IdentityField::Protocol;
    std::string host_value;
    std::string joiner_value;
};

std::string platform_tag();
SessionIdentity local_session_identity();
const char* identity_field_name(IdentityField f);
std::vector<IdentityRefusal> compare_session_identity(const SessionIdentity& host, const SessionIdentity& joiner,
                                                      bool check_map);
std::string describe_refusal(const IdentityRefusal& r);

}
