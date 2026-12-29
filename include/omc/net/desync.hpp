#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "omc/session/replay.hpp"
#include "omc/net/turn_scheduler.hpp"

namespace omc::sim {
class World;
}

namespace omc::net {

std::vector<uint8_t> encode_desync(const DesyncNotice& d);
bool decode_desync(const std::vector<uint8_t>& body, DesyncNotice& out);

struct DesyncDetail {
    uint32_t turn = 0;
    int32_t slot = -1;
    std::vector<sim::HashMark> sections;
};

std::vector<uint8_t> encode_desync_detail(const DesyncDetail& d);
bool decode_desync_detail(const std::vector<uint8_t>& body, DesyncDetail& out);

struct SectionDiff {
    bool found = false;
    uint32_t section = 0;
    uint32_t unit = sim::kNoTarget;
};

SectionDiff first_section_difference(const std::vector<sim::HashMark>& a, const std::vector<sim::HashMark>& b);
const char* hash_section_name(uint32_t section);

class HashRing {
public:
    explicit HashRing(std::size_t capacity = 512) : cap_(capacity) {}
    void push(int64_t tick, uint64_t hash) {
        ring_.emplace_back(tick, hash);
        while (ring_.size() > cap_) ring_.pop_front();
    }
    const std::deque<std::pair<int64_t, uint64_t>>& entries() const { return ring_; }

private:
    std::size_t cap_;
    std::deque<std::pair<int64_t, uint64_t>> ring_;
};

struct DesyncReport {
    uint32_t turn = 0;
    int64_t tick = 0;
    int32_t slot = -1;
    uint64_t local_hash = 0;
    DesyncNotice notice;
    std::vector<sim::HashMark> sections;
    const HashRing* ring = nullptr;
    std::vector<std::pair<uint32_t, std::string>> unit_dumps;
    std::string ruleset;
    const app::OrderLog* orders = nullptr;
};

std::string dump_unit(const sim::World& w, uint32_t id);
DesyncReport build_desync_report(const sim::World& w, const DesyncNotice& notice, int32_t slot, const HashRing* ring,
                                 const std::vector<sim::HashMark>* other_sections, const app::OrderLog* orders);
bool write_desync_report(const std::string& dir, const DesyncReport& r);
bool read_section_file(const std::string& path, std::vector<sim::HashMark>& out);

}
