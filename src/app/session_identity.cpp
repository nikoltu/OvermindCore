#include "omc/app/session_identity.hpp"

#include <cstdio>

#include "omc/core/build_id.hpp"
#include "omc/core/version.hpp"
#include "omc/sim/ruleset.hpp"

namespace omc::app {

namespace {

std::string hex64(uint64_t v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

std::string dirty_text(const SessionIdentity& s) {
    return s.dirty ? "local changes " + s.diff_hash : "clean";
}

}

bool SessionIdentity::operator==(const SessionIdentity& o) const {
    return protocol == o.protocol && engine_version == o.engine_version && commit == o.commit &&
           dirty == o.dirty && diff_hash == o.diff_hash && install_build == o.install_build &&
           data_hash == o.data_hash && ruleset_hash == o.ruleset_hash && map_id == o.map_id &&
           map_sha256 == o.map_sha256 && platform == o.platform && slots == o.slots &&
           turn_ticks == o.turn_ticks && network == o.network && start_time == o.start_time &&
           local_slot == o.local_slot;
}

std::string platform_tag() {
    std::string arch;
#if defined(__x86_64__) || defined(_M_X64)
    arch = "x86-64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    arch = "arm64";
#elif defined(__i386__) || defined(_M_IX86)
    arch = "x86";
#else
    arch = "other";
#endif
#if defined(__clang__)
    arch += " clang " + std::to_string(__clang_major__);
#elif defined(__GNUC__)
    arch += " g++ " + std::to_string(__GNUC__);
#endif
    return arch;
}

SessionIdentity local_session_identity() {
    SessionIdentity s;
    s.engine_version = kVersion;
    s.commit = git_commit();
    s.dirty = git_dirty();
    s.diff_hash = git_diff_hash();
    s.ruleset_hash = sim::SimulationRuleset::from_environment().hash();
    s.platform = platform_tag();
    return s;
}

const char* identity_field_name(IdentityField f) {
    switch (f) {
        case IdentityField::Protocol: return "protocol version";
        case IdentityField::EngineVersion: return "engine version";
        case IdentityField::Commit: return "engine build";
        case IdentityField::LocalChanges: return "local changes";
        case IdentityField::InstallBuild: return "game install build";
        case IdentityField::DataHash: return "game data";
        case IdentityField::RulesetHash: return "game rules";
        case IdentityField::Map: return "map";
    }
    return "unknown";
}

std::vector<IdentityRefusal> compare_session_identity(const SessionIdentity& host, const SessionIdentity& joiner,
                                                      bool check_map) {
    std::vector<IdentityRefusal> out;
    auto refuse = [&](IdentityField f, std::string h, std::string j) {
        out.push_back(IdentityRefusal{f, std::move(h), std::move(j)});
    };
    if (host.protocol != joiner.protocol)
        refuse(IdentityField::Protocol, std::to_string(host.protocol), std::to_string(joiner.protocol));
    if (host.engine_version != joiner.engine_version)
        refuse(IdentityField::EngineVersion, host.engine_version, joiner.engine_version);
    if (host.commit != joiner.commit) refuse(IdentityField::Commit, host.commit, joiner.commit);
    if (host.dirty != joiner.dirty || (host.dirty && host.diff_hash != joiner.diff_hash))
        refuse(IdentityField::LocalChanges, dirty_text(host), dirty_text(joiner));
    if (host.install_build != joiner.install_build)
        refuse(IdentityField::InstallBuild, host.install_build, joiner.install_build);
    if (host.data_hash != joiner.data_hash)
        refuse(IdentityField::DataHash, hex64(host.data_hash), hex64(joiner.data_hash));
    if (host.ruleset_hash != joiner.ruleset_hash)
        refuse(IdentityField::RulesetHash, hex64(host.ruleset_hash), hex64(joiner.ruleset_hash));
    if (check_map && (host.map_id != joiner.map_id || host.map_sha256 != joiner.map_sha256))
        refuse(IdentityField::Map, host.map_id + " " + core::to_hex(host.map_sha256).substr(0, 16),
               joiner.map_id + " " + core::to_hex(joiner.map_sha256).substr(0, 16));
    return out;
}

std::string describe_refusal(const IdentityRefusal& r) {
    return std::string("Different ") + identity_field_name(r.field) + ": host " + r.host_value + ", yours " +
           r.joiner_value;
}

}
