#include "omc/app/menu_ahead.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <utility>

#include "omc/app/shell_retail.hpp"
#include "omc/core/frame_prof.hpp"

namespace omc::app {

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

MenuAhead::MenuAhead(casc::Storage& store) : store_(store) {}

MenuAhead::~MenuAhead() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void MenuAhead::ask(const std::string& key, Work work, bool wanted) {
    if (wanted) waiting = true;
    const bool fresh = asked_.insert(key).second;
    if (!fresh && !wanted) return;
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
    if (!thread_.joinable()) thread_ = std::thread([this] { loop(); });
    cv_.notify_one();
}

void MenuAhead::collect() {
    std::vector<std::pair<std::string, Adopt>> got;
    {
        std::lock_guard<std::mutex> lk(mu_);
        got.swap(done_);
    }
    for (auto& g : got) {
        asked_.erase(g.first);
        if (g.second) g.second();
    }
}

void MenuAhead::loop() {
    render::frame_prof_muted() = true;
    std::unique_ptr<RetailGlue> glue;
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mu_);
            const auto work = [this] { return stop_ || !wanted_.empty() || !later_.empty(); };
            if (glue && !cv_.wait_for(lk, std::chrono::seconds(3), work)) glue.reset();
            cv_.wait(lk, work);
            if (stop_) return;
            std::deque<Job>& from = wanted_.empty() ? later_ : wanted_;
            job = std::move(from.front());
            from.pop_front();
        }
        Adopt adopt;
        try {
            if (!glue) glue = std::make_unique<RetailGlue>(store_);
            adopt = job.work(*glue);
        } catch (const std::exception&) {
        }
        std::lock_guard<std::mutex> lk(mu_);
        done_.emplace_back(std::move(job.key), std::move(adopt));
    }
}

}
