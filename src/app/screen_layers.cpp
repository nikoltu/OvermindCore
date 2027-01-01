#include "omc/app/screen_layers.hpp"

#include <algorithm>

namespace omc::app {

ScreenLayer OpenLayers::front() const {
    ScreenLayer last = ScreenLayer::Room;
    for (const LayerRule& r : kLayerRules)
        if (is_open(r.layer)) last = r.layer;
    return last;
}

bool OpenLayers::hears(ScreenLayer layer) const {
    return std::none_of(kLayerRules.begin(), kLayerRules.end(), [&](const LayerRule& r) { return r.layer > layer && r.takes_all && is_open(r.layer); });
}

bool OpenLayers::match_stands() const {
    return std::any_of(kLayerRules.begin(), kLayerRules.end(), [&](const LayerRule& r) { return r.match_stands && is_open(r.layer); });
}

}
