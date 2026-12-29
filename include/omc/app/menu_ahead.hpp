#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "omc/casc/storage.hpp"

namespace omc::app {

class RetailGlue;

struct MenuPending {};

struct AheadScene {
    const char* path;
    std::vector<std::string> show;
};

const std::vector<AheadScene>& ahead_scenes();

class MenuAhead {
public:
    using Adopt = std::function<void()>;
    using Work = std::function<Adopt(RetailGlue&)>;

    explicit MenuAhead(casc::Storage& store);
    ~MenuAhead();
    MenuAhead(const MenuAhead&) = delete;
    MenuAhead& operator=(const MenuAhead&) = delete;

    bool on = false;
    bool waiting = false;

    void ask(const std::string& key, Work work, bool wanted = true);
    void collect();

    struct Pass {
        MenuAhead* ahead;
        Pass(MenuAhead* a, bool run) : ahead(a) {
            if (!ahead) return;
            ahead->on = run;
            ahead->waiting = false;
        }
        ~Pass() {
            if (ahead) ahead->on = false;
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
    void loop();

    casc::Storage& store_;
    std::set<std::string> asked_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> wanted_, later_;
    std::vector<std::pair<std::string, Adopt>> done_;
    bool stop_ = false;
    std::thread thread_;
};

}
