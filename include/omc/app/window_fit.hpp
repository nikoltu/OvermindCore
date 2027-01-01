#pragma once

#include "omc/app/shell_retail.hpp"

namespace omc::app {

bool fill_sides(RetailGlue::Scene& scene);
float backdrop_fovy(float across, int w, int h);

}
