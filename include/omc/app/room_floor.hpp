#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "omc/app/match_scene.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

class RoomFloor {
public:
    float height(const data::Catalog& cat, const sim::Unit& unit, const std::vector<sim::Unit>& units, const std::vector<MatchScene::PickPose>& drawn, float x, float y, float ground);

private:
    struct Triangle {
        float p[3][3];
    };

    struct Set {
        const formats::Model* model;
        render::Mat4 world;
    };

    void follow(const std::vector<MatchScene::PickPose>& drawn, const std::vector<sim::Unit>& units);
    float top_at(float x, float y) const;

    std::vector<Set> sets_;
    std::vector<Triangle> ground_;
    std::unordered_map<std::string, bool> on_floor_;
};

}
