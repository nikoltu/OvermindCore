#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omc::data {

struct PointDefense {
    double radius = 0;
    int max = 0;
};

struct BounceSpec {
    double range = 0;
    std::vector<double> amounts;
};

struct SplashFilters {
    std::uint8_t affiliation = 8 | 16;
    std::uint8_t planes = 1 | 2;
    bool excludes_structure = false;
    bool offset_by_radius = false;
    bool same_cliff = false;
};

struct AttackSpawnSpec {
    std::string unit;
    int count = 0;
    double life = 0;
};

struct InterceptorMagSpec {
    std::string unit;
    int count = 0;
    int count_max = 0;
    double leash = 0;
    double build_time = 0;
    double launch_range = 0;
    double launch_scan = 0;
    std::string launch_weapon;
    std::vector<double> launch_periods{};
    int launch_count = 0;
    std::string launch_upgrade;
    std::vector<std::pair<std::string, int>> limit_upgrades;
    std::vector<double> launch_periods_up{};
    std::string ability;
    std::string command;
    std::string queue_ability;
    int queue_size = 0;
    int queue_count = 0;
    int minerals = 0;
    int gas = 0;
    bool auto_build = false;
    bool auto_build_on = false;
    bool show_status = false;
    std::string activity;
    bool external = false;
    std::vector<double> external_angles{};
};

struct NovaLaunchSpec {
    std::string ability;
    std::string unit;
    double speed = 0;
    double radius = 0;
    double damage = 0;
    double shield_bonus = 0;
    double duration = 0;
    std::string expire;
};

struct TurretSpec {
    double yaw_arc = 0, yaw_rate = 0, yaw_idle_rate = 0, yaw_start = 0;
    std::string idle;
    double fidget_delay_min = 0, fidget_delay_max = 0, fidget_turn_angle = 0, fidget_turning_rate = 0, fidget_turn_chance = 0;
};

struct ArcSplash {
    double arc_deg;
    double radius;
    double frac;
};

struct MissileMover {
    double range_lte = 0.0;
    double speed = 0.0;
    double accel = 0.0;
    double max_speed = 0.0;
    double pre_time = 0.0;
    bool phased = false;
    double g_speed = 0.0, g_accel = 0.0, g_max = 0.0;
};

struct MissileAnim {
    std::vector<std::string> props;
    bool forever = false;
    std::vector<std::string> opening;
    std::vector<std::string> content;
};

}
