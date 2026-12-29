#pragma once

#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

class SceneLease {
public:
    SceneLease() {
        std::vector<std::unique_ptr<RetailGlue::Scene>>& free = pool();
        if (!free.empty()) {
            scene_ = std::move(free.back());
            free.pop_back();
        } else {
            scene_ = std::make_unique<RetailGlue::Scene>();
        }
    }
    explicit SceneLease(const RetailGlue::Scene* from) : SceneLease() { take(from); }
    ~SceneLease() {
        static const bool old = std::getenv("OMC_SHELL_SCENE_LEASE_OLD") != nullptr;
        if (!old && pool().size() < 4) pool().push_back(std::move(scene_));
    }
    SceneLease(const SceneLease&) = delete;
    SceneLease& operator=(const SceneLease&) = delete;
    void take(const RetailGlue::Scene* from) const {
        if (from) *scene_ = *from;
        else *scene_ = RetailGlue::Scene{};
    }
    RetailGlue::Scene& scene() const { return *scene_; }

private:
    static std::vector<std::unique_ptr<RetailGlue::Scene>>& pool() {
        static thread_local std::vector<std::unique_ptr<RetailGlue::Scene>> free;
        return free;
    }
    std::unique_ptr<RetailGlue::Scene> scene_;
};

}
