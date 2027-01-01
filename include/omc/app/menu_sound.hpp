#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "omc/app/screen_router.hpp"
#include "omc/audio/pcm_cache.hpp"
#include "omc/core/install_ids.hpp"
#include "omc/data/audio.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
class ActorCatalog;
class Catalog;
}

namespace omc::app {

class MeleeAudio;
class ShellSettings;

class MenuSound {
public:
    enum class Output { Device, None };

    static constexpr const char* kFirstTrack = install_ids::kTrackStartup;
    static constexpr const char* kTrack = install_ids::kTrackMenu;
    static constexpr const char* kPanelChange = install_ids::kSoundPanelChange;
    static constexpr const char* kCampaignEnter = install_ids::kSoundCampaignEnter;
    static constexpr const char* kWindowOpen = install_ids::kSoundWindowOpen;
    static constexpr const char* kWindowClose = install_ids::kSoundWindowClose;

    struct Heard {
        std::string id;
        bool played = false;
    };

    MenuSound();
    ~MenuSound();
    MenuSound(const MenuSound&) = delete;
    MenuSound& operator=(const MenuSound&) = delete;

    static bool old();
    static const char* screen_sound(ScreenId from, std::size_t from_depth, ScreenId to, std::size_t to_depth);

    void request(Output output);
    void open(const data::Catalog& cat, casc::Storage& store);
    bool on() const { return speaker_ != nullptr; }

    void frame(std::vector<std::string>& said, const std::string& window, const ScreenRouter& router, bool in_match, const ShellSettings& settings);

    std::vector<Heard> heard() const;
    std::string track() const;
    bool music_sounding() const;
    MeleeAudio* speaker() { return speaker_.get(); }

private:
    using Clock = std::chrono::steady_clock;

    void say(std::string id);
    void loop();
    void step_music(bool wanted, bool hold);
    void look_ahead();
    float pause_after_piece() const;
    void fade_music();
    void end_music();
    void follow_track(const std::string& id);
    void note(const std::string& id, bool played);

    bool requested_ = false;
    Output output_ = Output::Device;
    std::unique_ptr<data::ActorCatalog> actors_;
    std::unique_ptr<MeleeAudio> speaker_;
    std::map<std::string, data::Soundtrack> tracks_;
    std::map<std::string, float> gains_;
    ScreenId screen_ = ScreenId::Count;
    std::size_t depth_ = 0;
    bool window_open_ = false;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<std::string> asked_;
    std::deque<Heard> heard_;
    bool music_wanted_ = false;
    bool music_hold_ = false;
    bool stop_ = false;
    std::string track_;
    int voice_ = -1;

    bool started_ = false;
    bool fading_ = false;
    float full_gain_ = 1.0f;
    int queued_ = -1;
    std::uint64_t plays_ = 0;
    Clock::time_point fade_end_{};
    Clock::time_point next_play_{};
    std::thread thread_;
};

}
