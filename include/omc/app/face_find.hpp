#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "omc/data/catalog.hpp"
#include "omc/render/face_pose.hpp"

namespace omc::app {

class FaceFinder {
public:
    using Open = std::function<std::unique_ptr<data::Catalog>()>;

    FaceFinder(Open mission, Open story) : open_mission_(std::move(mission)), open_story_(std::move(story)) {}
    render::FaceFound find(const render::FaceName& who);

private:
    const data::Catalog& mission();
    const data::Catalog* story();
    const data::Catalog& of_unit(const std::string& unit);
    std::vector<std::uint32_t> looks_of(const std::string& file);
    const data::Catalog* of_model(const std::string& model);

    Open open_mission_, open_story_;
    std::unique_ptr<data::Catalog> mission_, story_;
    std::map<const data::Catalog*, std::map<std::string, std::vector<std::uint32_t>>> looks_;
};

render::FaceStage::Find face_finder(const casc::Storage& store, std::vector<std::string> mission_roots);

}
