#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "omc/app/screen_router.hpp"
#include "omc/casc/storage.hpp"

namespace omc::app {

class RetailGlue;
struct CampaignFlow;

struct MenuPending {};

bool window_whole_old();
bool window_wait_old();

struct AheadScene {
    std::string path;
    std::vector<std::string> show;
};

const std::vector<AheadScene>& ahead_scenes();
std::vector<AheadScene> ahead_scenes_of(ScreenId id);
const std::vector<AheadScene>& ahead_room_scenes();

class MenuAhead {
public:
    using Adopt = std::function<void()>;
    using Work = std::function<Adopt(RetailGlue&)>;
    using MakeGlue = std::function<std::unique_ptr<RetailGlue>()>;
    enum Channel { kInput, kPaint, kComing, kChannels };

    static int workers_for(unsigned cores);

    explicit MenuAhead(casc::Storage& store, int workers = 0);
    ~MenuAhead();
    MenuAhead(const MenuAhead&) = delete;
    MenuAhead& operator=(const MenuAhead&) = delete;

    bool on = false;
    bool waiting = false;

    void set_glue(MakeGlue make) { make_glue_ = std::move(make); }
    void ask(const std::string& key, Work work, bool wanted = true);
    void ask_next(const std::string& key, Work work);
    bool asked(const std::string& key) const { return asked_.count(key) != 0; }
    void forget_next();
    std::uint64_t next_round() const { return next_round_; }
    void collect();
    static constexpr double kCollectMs = 2.0;
    void let_go(Channel channel);
    int workers() const { return limit_; }

    struct Pass {
        MenuAhead* ahead;
        Channel channel;
        Pass(MenuAhead* a, bool run, Channel c = kInput) : ahead(a), channel(c) {
            if (!ahead) return;
            ahead->begin(channel);
            ahead->on = run;
            ahead->waiting = false;
        }
        ~Pass() {
            if (!ahead) return;
            ahead->on = false;
            ahead->drop_unasked(channel);
        }
        Pass(const Pass&) = delete;
        Pass& operator=(const Pass&) = delete;
        bool held() const { return ahead && ahead->waiting; }
    };

private:
    struct Job {
        std::string key;
        Work work;
    };
    struct Asked {
        std::uint64_t pass[kChannels] = {};
        bool wanted = false, later = false, next = false;
    };
    void begin(Channel channel);
    void drop_unasked(Channel channel);
    void loop();

    casc::Storage& store_;
    MakeGlue make_glue_;
    int limit_;
    std::map<std::string, Asked> asked_;
    Channel channel_ = kInput;
    std::uint64_t pass_ = 0, next_round_ = 0;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> wanted_, later_;
    int later_running_ = 0;
    std::deque<std::pair<std::string, Adopt>> done_;
    bool stop_ = false;
    std::vector<std::thread> threads_;
};

bool ask_challenges(MenuAhead* ahead, CampaignFlow& flow, casc::Storage& store, bool wanted);

}
