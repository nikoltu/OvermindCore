#pragma once

#include <array>
#include <cstdint>
#include <initializer_list>

namespace omc::app {

enum class ScreenLayer : std::uint8_t { Room, Dialogs, Window, Question, Film, Panel, Log, Menu, Page };

inline constexpr std::size_t kScreenLayers = 9;

struct LayerRule {
    ScreenLayer layer;
    bool takes_all;
    bool match_stands;
};

inline constexpr std::array<LayerRule, kScreenLayers> kLayerRules{{{ScreenLayer::Room, false, false},
                                                                  {ScreenLayer::Dialogs, false, false},
                                                                  {ScreenLayer::Window, true, false},
                                                                  {ScreenLayer::Question, true, false},
                                                                  {ScreenLayer::Film, false, false},
                                                                  {ScreenLayer::Panel, true, false},
                                                                  {ScreenLayer::Log, true, true},
                                                                  {ScreenLayer::Menu, true, true},
                                                                  {ScreenLayer::Page, true, true}}};

class OpenLayers {
public:
    void open(ScreenLayer layer, bool on = true) { open_ |= std::uint32_t(on) << std::uint32_t(layer); }
    bool is_open(ScreenLayer layer) const { return open_ >> std::uint32_t(layer) & 1u; }
    ScreenLayer front() const;
    bool hears(ScreenLayer layer) const;
    bool match_stands() const;

private:
    std::uint32_t open_ = 1;
};

}
