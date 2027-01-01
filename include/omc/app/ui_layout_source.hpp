#pragma once

#include <functional>
#include <string>

#include "omc/app/ui_icons.hpp"
#include "omc/ui/layout.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class Catalog;
}
namespace omc::ui {
struct LayoutSet;
struct ConstScope;
struct StyleSet;
}

namespace omc::app {

inline constexpr char kCoreLayoutRoot[] = "mods/core.sc2mod/base.sc2data/";

std::vector<std::string> layout_parts(const ui::Layout& layout, const std::string& file);
const ui::LayoutSet* layout_namespace(casc::Storage& store,
                                      const std::string& mod_prefix = kCoreLayoutRoot);

using LayoutTick = std::function<void(int done, int total)>;
const ui::LayoutSet* layout_namespace(casc::Storage& store, const std::string& mod_prefix,
                                      const ui::ConstScope& scope, const LayoutTick& tick = LayoutTick{});

const ui::StyleSet* style_namespace(casc::Storage& store);
ui::StyleHeight layout_line_heights(casc::Storage& store);

ui::TextureFetcher layout_texture_fetcher(casc::Storage& store, const data::Catalog& cat,
                                          IconAtlas& atlas);

}
