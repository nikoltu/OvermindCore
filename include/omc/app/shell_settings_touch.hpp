#pragma once
#include <string>
#include <vector>

#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

struct FingerGrid {
    Rect area;
    int row_h = 0, gap = 0, note_h = 0;
    int per_page = 1;
    static FingerGrid fit(Rect area, int row_h, int gap, int note_h);
    int pages(int rows) const { return rows <= 0 ? 1 : (rows + per_page - 1) / per_page; }
    Rect row(int slot, bool below_note) const;
};

Rect free_band(Rect area, const std::vector<Rect>& busy, int need);
int finger_row_px(const Ui& ui);

inline constexpr char kMenuSizeKey[] = "display.shell_scale";
int menu_size_choice(const ShellSettings& settings);
bool set_menu_size_choice(ShellSettings& settings, int choice);

int touch_graphics_preset(const ShellSettings& settings);
bool set_touch_graphics_preset(ShellSettings& settings, int preset);

std::vector<std::string> touch_keys();
std::vector<std::string> settings_keys();
std::vector<std::string> graphics_keys();
std::vector<const char*> graphics_names(const std::string& id);
int graphics_level(const ShellSettings& settings, const std::string& id);
bool set_graphics_level(ShellSettings& settings, const std::string& id, int level);
int shadow_choice(const ShellSettings& settings);
std::uint32_t shadow_choice_locks(const ShellSettings& settings);
bool set_shadow_choice(ShellSettings& settings, int choice);
bool graphics_available(const std::string& id);
std::string graphics_hint(const std::string& id);
int graphics_preset(const ShellSettings& settings);
bool set_graphics_preset(ShellSettings& settings, int preset);
void settings_saved(ShellCtx& ctx, bool ok);
void settings_opened(ShellCtx& ctx);
void settings_leave(ShellCtx& ctx, bool cancel);
bool control_mode_choice(Ui& ui, ShellCtx& ctx, Rect r);
bool settings_touch(Ui& ui, ShellCtx& ctx);

}
