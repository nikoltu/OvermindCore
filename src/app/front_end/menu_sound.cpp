#include "omc/app/menu_sound.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/app/melee_audio.hpp"
#include "omc/app/shell_ui.hpp"
#include "omc/audio/mixer.hpp"
#include "omc/data/actor_catalog.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

namespace {

constexpr std::size_t kClipBytes = std::size_t(8) << 20;
constexpr std::size_t kAskedMost = 8;
constexpr std::size_t kHeardMost = 64;
constexpr std::uint32_t kMusicFadeMs = MeleeAudio::kMusicFadeMs;
constexpr auto kWorkerStep = std::chrono::milliseconds(40);
constexpr auto kMissingTrackWait = std::chrono::seconds(30);

bool join_old() {
    static const bool old = std::getenv("OMC_MUSIC_JOIN_OLD") != nullptr;
    return old;
}

bool outside_menu(ScreenId id) {
    return id == ScreenId::Count || id == ScreenId::Boot || id == ScreenId::Login || id == ScreenId::Starting || id == ScreenId::Loading ||
           id == ScreenId::InGame || id == ScreenId::PauseMenu || id == ScreenId::ReplayControls;
}

}

MenuSound::MenuSound() = default;

MenuSound::~MenuSound() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

bool MenuSound::old() {
    static const bool off = std::getenv("OMC_MENU_SOUND_OLD") != nullptr;
    return off;
}

const char* MenuSound::screen_sound(ScreenId from, std::size_t from_depth, ScreenId to, std::size_t to_depth) {
    if (from == to || outside_menu(from) || outside_menu(to)) return nullptr;
    if (to_depth > from_depth) return kWindowOpen;
    if (to_depth < from_depth) return kWindowClose;
    return to == ScreenId::Campaign ? kCampaignEnter : kPanelChange;
}

void MenuSound::request(Output output) {
    requested_ = !old();
    output_ = output;
}

void MenuSound::open(const data::Catalog& cat, casc::Storage& store) {
    if (!requested_ || speaker_) return;
    requested_ = false;
    actors_ = std::make_unique<data::ActorCatalog>();
    auto speaker = std::make_unique<MeleeAudio>();
    speaker->sound_cache().set_limit(kClipBytes);
    speaker->bind_catalog(cat, *actors_, &store);
    for (const char* first : {kFirstTrack, kTrack})
        for (std::string id = first; !id.empty() && !tracks_.count(id);) {
            const data::Soundtrack st = data::resolve_soundtrack(cat, id);
            tracks_[id] = st;
            id = st.next;
        }
    if (output_ == Output::Device) speaker->start_device();
    speaker_ = std::move(speaker);
    thread_ = std::thread([this] { loop(); });
}

void MenuSound::frame(std::vector<std::string>& said, const std::string& window, const ScreenRouter& router, bool in_match, const ShellSettings& settings) {
    std::vector<std::string> now;
    now.swap(said);
    if (!speaker_) return;
    for (const ShellSettings::Bus& b : ShellSettings::buses())
        for (const char* category : b.categories) {
            const float gain = settings.heard_gain(b, category);
            const auto [it, added] = gains_.try_emplace(category, 1.0f);
            if (!added && it->second == gain) continue;
            it->second = gain;
            speaker_->set_category_gain(category, gain);
        }
    for (std::string& id : now) say(std::move(id));
    const ScreenId top = router.top();
    if (const char* id = screen_sound(screen_, depth_, top, router.depth())) say(id);
    else if (!window.empty() != window_open_ && screen_ == top) say(window.empty() ? kWindowClose : kWindowOpen);
    screen_ = top;
    depth_ = router.depth();
    window_open_ = !window.empty();
    const bool wanted = !in_match && !outside_menu(top);
    const bool hold = !join_old() && (top == ScreenId::Loading || top == ScreenId::Starting);
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (music_wanted_ == wanted && music_hold_ == hold) return;
        music_wanted_ = wanted;
        music_hold_ = hold;
    }
    cv_.notify_all();
}

void MenuSound::say(std::string id) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (asked_.size() >= kAskedMost) asked_.pop_front();
        asked_.push_back(std::move(id));
    }
    cv_.notify_all();
}

void MenuSound::note(const std::string& id, bool played) {
    std::lock_guard<std::mutex> lk(mu_);
    if (heard_.size() >= kHeardMost) heard_.pop_front();
    heard_.push_back(Heard{id, played});
}

void MenuSound::loop() {
    std::unique_lock<std::mutex> lk(mu_);
    while (!stop_) {
        cv_.wait_for(lk, kWorkerStep, [this] { return stop_ || !asked_.empty(); });
        if (stop_) break;
        std::deque<std::string> now;
        now.swap(asked_);
        const bool wanted = music_wanted_, hold = music_hold_;
        lk.unlock();
        for (const std::string& id : now) note(id, speaker_->play_sound(id) > 0);
        step_music(wanted, hold);
        lk.lock();
    }
}

void MenuSound::follow_track(const std::string& id) {
    std::lock_guard<std::mutex> lk(mu_);
    track_ = id;
}

void MenuSound::end_music() {
    if (voice_ >= 0) speaker_->stop_voice(voice_);
    if (queued_ >= 0) speaker_->stop_voice(queued_);
    queued_ = -1;
    std::lock_guard<std::mutex> lk(mu_);
    voice_ = -1;
    fading_ = false;
    track_.clear();
}

void MenuSound::fade_music() {
    if (voice_ < 0) {
        if (!track_.empty()) end_music();
        return;
    }
    if (!fading_) {
        fading_ = true;
        const double left = join_old() ? kMusicFadeMs : speaker_->voice_left(voice_).value_or(kMusicFadeMs) * 1000.0;
        const std::uint32_t fade = std::uint32_t(std::min(left, double(kMusicFadeMs)));
        fade_end_ = Clock::now() + std::chrono::milliseconds(fade);
        MeleeAudio::note_music_leaves(fade);
        if (queued_ >= 0) speaker_->stop_voice(queued_);
        queued_ = -1;
        speaker_->with_mixer([this, fade](audio::Mixer& m) {
            if (const audio::Voice* v = m.voice(voice_)) full_gain_ = v->gain;
            m.set_voice_gain(voice_, 0.0f, fade, !join_old());
        });
    } else if (Clock::now() >= fade_end_) {
        end_music();
    }
}

float MenuSound::pause_after_piece() const {
    const data::Soundtrack& t = tracks_.at(track_);
    const float share = float(MeleeAudio::play_hash(t.master_sound, plays_) % 10000ull) / 10000.0f;
    return t.delay_min + (t.delay_max - t.delay_min) * share;
}

void MenuSound::look_ahead() {
    if (queued_ != -1 || join_old()) return;
    const std::optional<double> left = speaker_->voice_left(voice_);
    if (!left || *left > MeleeAudio::kMusicAheadSeconds) return;
    const data::Soundtrack& now = tracks_[track_];
    const bool follows = !now.next.empty() && !now.continuous;
    if (!follows && pause_after_piece() > 0.0f) return;
    const std::string sound = follows ? tracks_[now.next].master_sound : now.master_sound;
    if (sound.empty() || !speaker_->prepare(sound)) return;
    MeleeAudio::Join join;
    join.after = voice_;
    queued_ = speaker_->play_music(sound, join);
    if (queued_ < 0) queued_ = -2;
}

void MenuSound::step_music(bool wanted, bool hold) {
    if (!wanted && !(hold && voice_ >= 0 && !fading_)) {
        fade_music();
        return;
    }
    if (fading_ && (join_old() || !speaker_->voice_active(voice_))) end_music();
    if (fading_) {
        fading_ = false;
        speaker_->with_mixer([this](audio::Mixer& m) { m.set_voice_gain(voice_, full_gain_, kMusicFadeMs, true); });
    }
    if (track_.empty()) {
        follow_track(started_ ? kTrack : kFirstTrack);
        started_ = true;
        next_play_ = Clock::now();
    }
    if (voice_ >= 0) {
        if (speaker_->voice_active(voice_)) return look_ahead();
        const int queued = queued_;
        queued_ = -1;
        const data::Soundtrack& ended = tracks_[track_];
        next_play_ = Clock::now();
        if (!ended.next.empty() && !ended.continuous) {
            follow_track(ended.next);
        } else {
            next_play_ += std::chrono::milliseconds(int(pause_after_piece() * 1000.0f));
        }
        if (queued >= 0 && speaker_->voice_active(queued)) {
            ++plays_;
            note(tracks_[track_].master_sound, true);
            std::lock_guard<std::mutex> lk(mu_);
            voice_ = queued;
            return;
        }
        std::lock_guard<std::mutex> lk(mu_);
        voice_ = -1;
    }
    if (Clock::now() < next_play_) return;
    const std::string sound = tracks_[track_].master_sound;
    if (!speaker_->prepare(sound)) return;
    MeleeAudio::Join join;
    join.fade_in_ms = MeleeAudio::hand_over_music();
    const int voice = speaker_->play_music(sound, join);
    const bool played = voice >= 0;
    ++plays_;
    note(sound, played);
    if (!played) next_play_ = Clock::now() + kMissingTrackWait;
    std::lock_guard<std::mutex> lk(mu_);
    voice_ = voice;
}

std::vector<MenuSound::Heard> MenuSound::heard() const {
    std::lock_guard<std::mutex> lk(mu_);
    return {heard_.begin(), heard_.end()};
}

std::string MenuSound::track() const {
    std::lock_guard<std::mutex> lk(mu_);
    return track_;
}

bool MenuSound::music_sounding() const {
    if (!speaker_) return false;
    std::lock_guard<std::mutex> lk(mu_);
    return voice_ >= 0 && speaker_->voice_active(voice_);
}

}
