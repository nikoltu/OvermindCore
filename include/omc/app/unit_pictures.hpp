#pragma once

#include <functional>

#include "omc/casc/storage.hpp"
#include "omc/formats/m3.hpp"

namespace omc::app {

using UnitPictures = std::function<bool(const formats::Model&, const casc::Storage&)>;

inline UnitPictures& unit_pictures() {
    static UnitPictures ready;
    return ready;
}

}
