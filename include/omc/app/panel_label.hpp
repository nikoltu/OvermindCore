#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"

namespace omc::app {

struct PanelCanvas {
    std::vector<std::uint8_t>& out;
    std::uint32_t w = 0, h = 0;
    float k = 1.0f;
};

std::string panel_text(const std::string& marked);
std::vector<std::string> panel_lines(RetailGlue& glue, const std::string& text, const std::string& style, float k, float room);

struct PanelRun {
    std::string style, text;
};
std::vector<PanelRun> panel_runs(const std::string& marked, const std::string& style);
float panel_flow(RetailGlue& glue, const PanelCanvas* canvas, const std::vector<PanelRun>& runs, const ui::Rect& box, float k);
float panel_flow_fit(RetailGlue& glue, const std::vector<PanelRun>& runs, const ui::SolvedFrame& f, const ui::Rect& box, float k);
void panel_need(RetailGlue& glue, const std::vector<PanelRun>& runs);
float panel_line_units(RetailGlue& glue, const std::string& style);
bool font_line_old();
float font_line(RetailGlue& glue, const ui::FontStyle& st, float old_factor);
ui::SolveOptions panel_solve_options(RetailGlue* glue, const ui::SolveOptions& own, float px_per_unit);
void panel_label(RetailGlue& glue, const PanelCanvas& canvas, const ui::SolvedFrame& f, const ui::PaintProps& p, const ui::Rect& box,
                 const ui::FrameLook& look, float alpha, int hot, const std::uint32_t* ink = nullptr, float line = 0.0f);

std::string panel_grey(const std::string& ref);
ui::PaintImage panel_image(RetailGlue& glue, const std::string& ref);
void panel_grey_buttons(RetailGlue::Scene& scene, const std::function<bool(const std::string& button)>& disabled);

ui::Frame* panel_child(ui::Frame& f, const std::string& name);
void panel_drop(ui::Frame& f, const std::string& name);
void panel_put(ui::Frame& f, const char* name, const std::string& value);
void panel_put_layer(ui::Frame& f, const char* name, const std::string& value);
void panel_native_size(RetailGlue& glue, ui::Frame& f, const std::string& ref, int states);
void panel_say(ui::Frame& root, const char* name, const std::string& text);

}
