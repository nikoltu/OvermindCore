#pragma once
#include <cstdint>
#include <functional>
#include <set>
#include <string>

namespace omc::sim {
struct Unit;
class NavGrid;
class World;
}

namespace omc::campaign {

using AbilityOrder = std::function<bool(std::uint32_t unit, const std::string& abil, int cmd, std::uint32_t target, bool has_point, double x,
                                       double y, bool queued)>;

void take_ground(const sim::World& world, sim::Unit& u);

class OrderRefusals {
public:
    struct Asked {
        const sim::Unit* unit = nullptr;
        const sim::Unit* target = nullptr;
        int player = 0;
        std::string ability;
        int command = 0;
        bool at_unit = false, at_point = false, autocast = false, carried = true, thought = false;
        double x = 0.0, y = 0.0;
    };
    using Reason = std::function<std::string(const Asked&)>;

    using Lacks = std::function<bool(std::uint32_t unit, const std::string& abil, int cmd)>;

    static bool off();
    void set_lacks(Lacks f) { lacks_ = std::move(f); }
    bool knows_lacks() const { return bool(lacks_); }
    bool lacks(std::uint32_t unit, const std::string& abil, int cmd) const { return lacks_ && lacks_(unit, abil, cmd); }
    void set_reason(Reason f) { reason_ = std::move(f); }
    void note(const Asked& a);
    void note_far_center(const sim::NavGrid& nav, const sim::Unit& center, double range);
    void note_flag(const std::string& type, std::int64_t flags) { put("unit made with a flag the engine does not read", type + " " + std::to_string(flags)); }
    const std::set<std::string>& lines() const { return lines_; }

private:
    void put(const char* head, const std::string& line);

    Reason reason_;
    Lacks lacks_;
    std::set<std::string> lines_;
};

}
