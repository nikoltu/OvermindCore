#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

class World;
struct Order;
struct Unit;

struct RallyRows {
    bool parted = false, main = false, workers = false;
    uint32_t ability = 0;
    Fixed x, y, worker_x, worker_y;
    std::vector<Order> path, worker_path;
};

struct SetDown {
    static void place(const World& world, uint32_t transport, Unit& u, Fixed dx, Fixed dy);
    static uint32_t field_at(const World& world, Fixed x, Fixed y);
    static void send_on(World& world, uint32_t transport, uint32_t unit);
    static void trained(World& world, uint32_t hall, uint32_t unit);
    static RallyRows rows(const Unit& u);
    static void keep_rows(const RallyRows& was, Unit& u);
    static void rally(World& world, uint32_t id, uint32_t target, Fixed x, Fixed y, bool queued, int32_t row = 0);
    static uint32_t rally_ore(const World& world, uint32_t id, Fixed x, Fixed y);
    static bool rally_queue_old();
    struct Leg {
        Fixed x0, y0, x1, y1;
    };
    static std::vector<Leg> rally_legs(const Unit& u);

private:
    static void walk(World& world, uint32_t holder, uint32_t unit, const std::vector<Order>& path, std::size_t from);
};

}
