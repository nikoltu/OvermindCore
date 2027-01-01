#include "omc/app/menu_ahead.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <utility>

#include "omc/app/shell_retail.hpp"
#include "omc/core/frame_prof.hpp"

namespace omc::app {

bool window_whole_old() {
    static const bool old = std::getenv("OMC_WINDOW_WHOLE_OLD") != nullptr;
    return old;
}

const std::vector<AheadScene>& ahead_scenes() {
    static const std::vector<AheadScene> list = {
        {"ScreenNavigationSC2/ScreenNavigationSC2", {}},
        {"ScreenForegroundSC2/ScreenForegroundSC2", {}},
        {"ScreenSingle/ScreenSingle", {}},
        {"ScreenSingle/ScreenSingle", {"CampaignPanel"}},
        {"LoadGameDialog/LoadGameDialog", {}},
        {"ScreenUserProfile/ScreenUserProfile", {}},
        {"ScreenReplay/ScreenReplay", {}},
        {"HelpMenuDialog/HelpMenuDialogGlue", {}},
    };
    return list;
}

std::vector<AheadScene> ahead_scenes_of(ScreenId id) {
    std::vector<AheadScene> out;
    const std::string root = screen_root_template(id);
    if (!root.empty()) out.push_back({root, {}});
    switch (id) {
        case ScreenId::GlueRoot: out.push_back({"ScreenHome/ScreenHome", {"LandingScreen", "HomeLogo"}}); break;
        case ScreenId::Campaign: out.push_back({"ScreenSingle/ScreenSingle", {"CampaignPanel"}}); break;
        case ScreenId::LoadGame: out.push_back({"LoadGameDialog/LoadGameDialog", {}}); break;
        case ScreenId::Profile: out.push_back({"ScreenUserProfile/ScreenUserProfile", {}}); break;
        case ScreenId::Help: out.push_back({"HelpMenuDialog/HelpMenuDialogGlue", {}}); break;
        case ScreenId::Hotkeys: out.push_back({"HotkeyDialog/HotkeyDialogGlue", {}}); break;
        case ScreenId::Archives: out.push_back({"BattleReportPanel/BattleReportPanelTemplate", {"BattleReportPanelTemplate"}}); break;
        default: break;
    }
    return out;
}

const std::vector<AheadScene>& ahead_room_scenes() {
    static const std::vector<AheadScene> list = {
        {"PlanetPanel/PlanetPanelTemplate", {}},     {"PurchasePanel/PurchasePanelTemplate", {}},     {"BattleReportPanel/BattleReportPanelTemplate", {}},
        {"ResearchPanel/ResearchPanelTemplate", {}}, {"MercenaryPanel/MercenaryPanelTemplate", {}}, {"ResearchPanel/ResearchConfirmationDialogTemplate", {}},
    };
    return list;
}

int MenuAhead::workers_for(unsigned cores) { return window_whole_old() ? 1 : std::clamp(int(cores) - 2, 1, 4); }

MenuAhead::MenuAhead(casc::Storage& store, int workers) : store_(store), limit_(workers > 0 ? workers : workers_for(std::thread::hardware_concurrency())) {}

MenuAhead::~MenuAhead() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    for (std::thread& t : threads_) t.join();
}

void MenuAhead::ask(const std::string& key, Work work, bool wanted) {
    if (wanted) waiting = true;
    const auto [it, fresh] = asked_.try_emplace(key);
    Asked& a = it->second;
    if (wanted) a.pass[channel_] = pass_;
    else a.later = true;
    if (!fresh && (!wanted || a.wanted)) return;
    a.wanted = wanted;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (fresh) {
            (wanted ? wanted_ : later_).push_back(Job{key, std::move(work)});
        } else {
            const auto at = std::find_if(later_.begin(), later_.end(), [&key](const Job& j) { return j.key == key; });
            if (at == later_.end()) return;
            wanted_.push_back(std::move(*at));
            later_.erase(at);
        }
    }
    while (int(threads_.size()) < limit_) threads_.emplace_back([this] { loop(); });
    cv_.notify_all();
}

void MenuAhead::ask_next(const std::string& key, Work work) {
    if (asked_.count(key)) return;
    ask(key, std::move(work), false);
    asked_[key].next = true;
}

void MenuAhead::forget_next() {
    ++next_round_;
    std::lock_guard<std::mutex> lk(mu_);
    const auto from = std::remove_if(later_.begin(), later_.end(), [this](const Job& j) {
        const auto at = asked_.find(j.key);
        if (at == asked_.end() || !at->second.next) return false;
        asked_.erase(at);
        return true;
    });
    later_.erase(from, later_.end());
}

void MenuAhead::begin(Channel channel) {
    channel_ = channel;
    ++pass_;
}

void MenuAhead::let_go(Channel channel) {
    begin(channel);
    drop_unasked(channel);
}

void MenuAhead::drop_unasked(Channel channel) {
    if (window_whole_old()) return;
    std::lock_guard<std::mutex> lk(mu_);
    for (auto it = asked_.begin(); it != asked_.end();) {
        Asked& a = it->second;
        if (a.pass[channel] != pass_) a.pass[channel] = 0;
        const bool still = std::any_of(std::begin(a.pass), std::end(a.pass), [](std::uint64_t p) { return p != 0; });
        const auto at = !a.wanted || still ? wanted_.end() : std::find_if(wanted_.begin(), wanted_.end(), [&it](const Job& j) { return j.key == it->first; });
        if (at == wanted_.end()) {
            ++it;
            continue;
        }
        if (a.later) {
            a.wanted = false;
            later_.push_front(std::move(*at));
            ++it;
        } else {
            it = asked_.erase(it);
        }
        wanted_.erase(at);
    }
}

void MenuAhead::collect() {
    const auto from = std::chrono::steady_clock::now();
    for (;;) {
        std::pair<std::string, Adopt> got;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (done_.empty()) return;
            got = std::move(done_.front());
            done_.pop_front();
        }
        asked_.erase(got.first);
        if (got.second) got.second();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
        if (ms >= kCollectMs && !window_whole_old()) return;
    }
}

void MenuAhead::loop() {
    render::frame_prof_muted() = true;
    std::unique_ptr<RetailGlue> glue;
    const int most_later = std::max(1, limit_ - 1);
    for (;;) {
        Job job;
        bool later = false;
        {
            std::unique_lock<std::mutex> lk(mu_);
            const auto work = [this, most_later] { return stop_ || !wanted_.empty() || (!later_.empty() && later_running_ < most_later); };
            if (glue && !cv_.wait_for(lk, std::chrono::seconds(3), work)) glue.reset();
            cv_.wait(lk, work);
            if (stop_) return;
            later = wanted_.empty();
            std::deque<Job>& from = later ? later_ : wanted_;
            job = std::move(from.front());
            from.pop_front();
            later_running_ += later;
        }
        Adopt adopt;
        try {
            if (!glue) glue = make_glue_ ? make_glue_() : std::make_unique<RetailGlue>(store_);
            adopt = job.work(*glue);
        } catch (const std::exception&) {
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            later_running_ -= later;
            done_.emplace_back(std::move(job.key), std::move(adopt));
        }
        if (later) cv_.notify_one();
    }
}

}
