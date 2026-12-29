#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "omc/app/glue_backdrop.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

class MenuBackdropWorker {
public:
    struct Shown {
        std::string path;
        std::uint32_t w = 0, h = 0;
        double t_ms = -1.0;
        std::shared_ptr<render::LayerImage> back, over;
    };

    MenuBackdropWorker(casc::Storage& store, data::Catalog& catalog, GlueBackdrop::Renderer renderer, GlueBackdrop::SceneRenderer scenes);
    ~MenuBackdropWorker();
    MenuBackdropWorker(const MenuBackdropWorker&) = delete;
    MenuBackdropWorker& operator=(const MenuBackdropWorker&) = delete;

    void want(const std::string& path, std::uint32_t w, std::uint32_t h, double t_ms);
    void rest();
    bool failed(const std::string& path) const;
    Shown shown() const;
    void settle();
    std::uint64_t drawn() const;

private:
    void run();

    casc::Storage& store_;
    data::Catalog& catalog_;
    GlueBackdrop::Renderer renderer_;
    GlueBackdrop::SceneRenderer scenes_;
    mutable std::mutex lock_;
    std::condition_variable wake_, idle_;
    std::string path_;
    std::uint32_t w_ = 0, h_ = 0;
    double t_ms_ = 0.0;
    bool asked_ = false, busy_ = false, rest_ = false, quit_ = false;
    std::set<std::string> failed_;
    Shown shown_;
    std::uint64_t drawn_ = 0;
    std::thread thread_;
};

}
