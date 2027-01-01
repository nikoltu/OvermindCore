#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}

namespace omc::app {

class MeleeModels;

struct FlyerHelper {
    enum class Show : std::int32_t { None, Selected, Always };

    struct Look {
        bool read = false;
        const formats::Model* splat = nullptr;
        const formats::Model* beam = nullptr;
        formats::Model quad;
        float splat_scale = 1.0f, splat_reach = 0.0f, beam_scale = 1.0f;
        int splat_seq = -1, beam_seq = -1, beam_bone = -1;
    };

    struct Mark {
        bool placed = false, aimed = false;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        double aimed_ms = 0.0, left_ms = -1.0e9;
        std::array<float, 3> last{1.0f, 1.0f, 1.0f};
    };

    static bool old();
    static const std::vector<const char*>& names();
    static bool wanted(Show show, bool under_cursor, bool selected);

    Show now(std::int32_t script, bool scene) const;
    void read(MeleeModels& models, casc::Storage& store, const data::Catalog& cat);
    Mark& mark(std::uint32_t unit);
    std::array<float, 3> tint(Mark& m, bool aimed, double clock_ms, const std::array<float, 3>& own) const;

    Show option = Show::Selected;
    Look look;
    std::vector<Mark> marks;
    std::size_t placed = 0;
};

}
