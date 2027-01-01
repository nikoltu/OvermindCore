#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace omc::casc { class Storage; }
namespace omc::data { class ActorCatalog; class Catalog; }

namespace omc::app {

class MeleeModels;
enum class ModelUse : std::uint8_t;

class EffectModelsAhead {
public:
    struct Want {
        ModelUse kind{};
        std::string id;
        unsigned pick = 0;
        std::chrono::steady_clock::time_point since{};
    };

    static bool old();
    void plan(const data::Catalog& cat, const data::ActorCatalog* actors, const std::vector<std::string>& units);
    void step(MeleeModels& models, casc::Storage& store);
    void clear() { wants_.clear(); }
    const std::deque<Want>& left() const { return wants_; }

private:
    std::deque<Want> wants_;
};

}
