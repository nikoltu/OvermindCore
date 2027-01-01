#include "omc/app/score_pages.hpp"

#include <algorithm>
#include <filesystem>

#include "omc/app/front_end.hpp"
#include "omc/platform/file.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

const ScorePageInfo& score_page_info(ScorePage p) {
    static const ScorePageInfo kPages[int(ScorePage::Count)] = {
        {"LadderButton", "Ladder", true},           {"ExperienceButton", "Experience", true}, {"PerformanceButton", "Performance", false},
        {"ScoreSummaryButton", "Score Summary", false}, {"UnitsButton", "Units", false},      {"BuildOrderButton", "Build Order", false},
        {"GraphsButton", "Graphs", false}};
    return kPages[std::clamp(int(p), 0, int(ScorePage::Count) - 1)];
}

std::map<std::string, UnitTally> tally_units(const sim::World& w, int own, int rival) {
    std::map<std::string, UnitTally> out;
    for (const sim::Unit& u : w.units()) {
        if (u.player < 0 || (u.player != own && u.player != rival) || u.catalog_id.empty()) continue;
        UnitTally& t = out[u.catalog_id];
        const int side = u.player == own ? 0 : 1;
        ++t.made[side];
        if (!u.alive) ++t.lost[side];
    }
    return out;
}

std::string clean_file_name(const std::string& raw) {
    std::string out;
    for (char c : raw)
        if (static_cast<unsigned char>(c) >= 0x20u && c != 0x7F && std::string("<>:\"/\\|?*").find(c) == std::string::npos) out.push_back(c);
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    out.erase(0, std::min(out.find_first_not_of(' '), out.size()));
    return out;
}

bool rename_recording(std::string& path, const std::string& name) {
    const std::string clean = clean_file_name(name);
    if (path.empty() || clean.empty()) return false;
    const std::filesystem::path from = omc::platform::u8path(path);
    const std::filesystem::path to = from.parent_path() / omc::platform::u8path(clean + omc::platform::u8string(from.extension()));
    if (to == from) return true;
    std::error_code ec;
    if (std::filesystem::exists(to, ec) || ec) return false;
    std::filesystem::rename(from, to, ec);
    if (ec) return false;
    path = omc::platform::u8string(to);
    return true;
}

bool FrontEnd::rename_last_replay(const std::string& name) {
    ShellSettings::LastMatch last = settings_.last_match();
    std::string path = recordings_.watched_match ? recordings_.watched_match->replay : last.replay;
    const std::string before = path;
    recordings_.writer.wait();
    if (!rename_recording(path, name)) return false;
    if (recordings_.watched_match) recordings_.watched_match->replay = path;
    if (recordings_.last_recorded_replay == before) recordings_.last_recorded_replay = path;
    if (last.valid() && last.replay == before) {
        last.replay = path;
        settings_.set_last_match(last);
    }
    recordings_.replays_scanned = false;
    return true;
}

namespace shell {

ScorePage ShellCtx::score_page() const { return fe.host_.score_page; }
void ShellCtx::set_score_page(ScorePage p) { fe.host_.score_page = p; }
const std::map<std::string, UnitTally>& ShellCtx::score_units() const { return fe.host_.last_units; }
bool ShellCtx::rename_last_replay(const std::string& name) { return fe.rename_last_replay(name); }
std::string ShellCtx::unit_name(const std::string& id) const {
    const std::string* s = fe.cat_.strings().find("Unit/Name/" + id);
    return s && !s->empty() ? *s : id;
}

}

}
