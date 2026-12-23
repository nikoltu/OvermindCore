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

std::map<std::string, UnitTally> tally_units(const sim::World& w) {
    std::map<std::string, UnitTally> out;
    for (const sim::Unit& u : w.units()) {
        if (u.player < 0 || u.player > 1 || u.catalog_id.empty()) continue;
        UnitTally& t = out[u.catalog_id];
        ++t.made[u.player];
        if (!u.alive) ++t.lost[u.player];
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
    std::string path = watched_match_ ? watched_match_->replay : last.replay;
    const std::string before = path;
    if (!rename_recording(path, name)) return false;
    if (watched_match_) watched_match_->replay = path;
    if (last_recorded_replay_ == before) last_recorded_replay_ = path;
    if (last.valid() && last.replay == before) {
        last.replay = path;
        settings_.set_last_match(last);
    }
    replays_scanned_ = false;
    return true;
}

namespace shell {

ScorePage ShellCtx::score_page() const { return fe.score_page_; }
void ShellCtx::set_score_page(ScorePage p) { fe.score_page_ = p; }
const std::map<std::string, UnitTally>& ShellCtx::score_units() const { return fe.last_units_; }
bool ShellCtx::rename_last_replay(const std::string& name) { return fe.rename_last_replay(name); }
std::string ShellCtx::unit_name(const std::string& id) const {
    const std::string* s = fe.cat_.strings().find("Unit/Name/" + id);
    return s && !s->empty() ? *s : id;
}

}

}
