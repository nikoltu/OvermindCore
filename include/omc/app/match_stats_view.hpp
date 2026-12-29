#pragma once

#include <functional>
#include <string>
#include <vector>

#include "omc/app/match_stats.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_widgets.hpp"

namespace omc::app::shell {

struct ShellCtx;

struct StatViewPlayer {
    int id = 0;
    std::string name;
    theme::Rgb colour{};
    int race = 0;
};

struct StatView {
    const StatLog* log = nullptr;
    std::vector<StatViewPlayer> players;
    std::function<std::string(const std::string&, StatKind)> name;
    std::function<const IconAtlas::Icon*(const std::string&, StatKind)> icon;
    RetailGlue* art = nullptr;
    float unit = 1.0f;
};

double stat_axis_step(double top, int lines);
int stat_time_step(int seconds, int marks);
std::string stat_axis_label(double v);

void score_art(Ui& ui, RetailGlue& rg, const std::string& ref, const Rect& r, float k, ui::SliceKind slice, int state = 0, int states = 1);
const char* score_race_icon(int race);
StatView match_stat_view(ShellCtx& ctx);
StatLine stat_graph_line(Ui& ui);
void set_stat_graph_line(Ui& ui, StatLine line);
void stat_graph(Ui& ui, Rect area, const StatView& v);
void stat_build_order(Ui& ui, Rect area, const StatView& v);

}
