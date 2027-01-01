#include "match_internal.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <utility>

#include "omc/campaign/mission_natives_state.hpp"

namespace omc::app {

namespace {

bool ends_with_ci(const std::string& s, const char* suf) {
    const std::size_t n = std::string(suf).size();
    if (s.size() < n) return false;
    for (std::size_t i = 0; i < n; ++i) {
        char a = s[s.size() - n + i], b = suf[i];
        if (a >= 'A' && a <= 'Z') a = char(a + 32);
        if (b >= 'A' && b <= 'Z') b = char(b + 32);
        if (a != b) return false;
    }
    return true;
}

}

static void trace_sound(const std::string& id, const std::string& file, const std::string& category, float gain, double rate, int played, double load_ms) {
    static const bool on = std::getenv("OMC_SOUND_TRACE") != nullptr;
    if (!on) return;
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    std::fprintf(stderr, "SOUND %.1f id %s category %s gain_db %.2f rate %.5f played %d load_ms %.1f file %s\n", ms, id.c_str(), category.empty() ? "-" : category.c_str(),
                 20.0 * std::log10(std::max(1e-6, double(gain))), rate, played, load_ms, file.c_str());
}

static std::string sound_file(const casc::Storage& store, const std::string& path) {
    static const bool old = std::getenv("OMC_SOUND_PATH_OLD") != nullptr;
    if (old || store.resolve_name_ci(path)) return path;
    std::string tail = path;
    std::replace(tail.begin(), tail.end(), '\\', '/');
    for (const char* package : {"mods/liberty.sc2mod", "mods/core.sc2mod", "campaigns/liberty.sc2campaign", "campaigns/swarm.sc2campaign",
                                "campaigns/void.sc2campaign", "campaigns/swarmstory.sc2campaign", "campaigns/voidstory.sc2campaign"})
        for (const char* part : {"/enus.sc2assets/", "/base.sc2assets/"}) {
            std::string whole = std::string(package) + part + tail;
            if (store.resolve_name_ci(whole)) return whole;
        }
    return path;
}

static bool audio_bus_old() {
    static const bool old = std::getenv("OMC_AUDIO_BUS_OLD") != nullptr;
    return old;
}

static bool decode_old() {
    static const bool old = std::getenv("OMC_SOUND_DECODE_OLD") != nullptr;
    return old;
}

static bool limit_old() {
    static const bool old = std::getenv("OMC_SOUND_LIMIT_OLD") != nullptr;
    return old;
}

static bool variant_old() {
    static const bool old = std::getenv("OMC_SOUND_VARIANT_OLD") != nullptr;
    return old;
}

static audio::SoundAsk ask_for(const std::string& id, int priority, int stop_same, int mute_same, bool prevent) {
    audio::SoundAsk ask;
    ask.sound.sound = id;
    ask.sound.priority = priority;
    ask.stop_same = stop_same;
    ask.mute_same = mute_same;
    ask.prevent = prevent;
    return ask;
}

static audio::SoundAsk ask_for(const std::string& id, const data::Sound& def) {
    return ask_for(id, def.resource_priority, def.dupe_destroy, def.dupe_mute, def.dupe_prevent);
}

struct MeleeAudio::Core {
    std::mutex mtx;
    std::unique_ptr<audio::Mixer> mixer{new audio::Mixer(44100, 2)};
    std::unique_ptr<audio::WasapiSink> sink;
    std::uint64_t device_frames = 0;
    audio::PcmCache cache;
    std::unordered_set<std::string> broken;
    audio::PcmLoader loader{[this](const std::string& key, const audio::PcmRef& made) {
        if (made) return cache.put(key, made);
        std::lock_guard<std::mutex> lk(mtx);
        broken.insert(key);
    }};

    ~Core() {
        if (sink) sink->stop();
    }
};

class MeleeAudio::Farewell {
public:
    static Farewell& all() {
        static Farewell one;
        return one;
    }
    ~Farewell() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            stop_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    void take(std::shared_ptr<Core> core) {
        let_go(kMusicFadeMs);
        {
            std::lock_guard<std::mutex> lk(core->mtx);
            const int music = core->mixer->bus("Music");
            core->mixer->stop_all(core->mixer->bus_paused(music) ? -1 : music);
        }
        std::lock_guard<std::mutex> lk(mtx_);
        leaving_.push_back({std::move(core), false, {}});
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
        wake_.notify_all();
    }

    bool let_go(std::uint32_t fade_ms) {
        std::lock_guard<std::mutex> lk(mtx_);
        bool any = false;
        for (Leaving& l : leaving_) {
            if (l.told) continue;
            l.told = true;
            l.end = Clock::now() + std::chrono::milliseconds(fade_ms + kPlayOutMs);
            std::lock_guard<std::mutex> hold(l.core->mtx);
            any = any || l.core->mixer->any_sounding();
            l.core->mixer->stop_all(-1, fade_ms, true);
        }
        return any;
    }

    std::atomic<std::int64_t> music_ends{0};

private:
    using Clock = std::chrono::steady_clock;
    static constexpr std::uint32_t kPlayOutMs = 1000;
    struct Leaving {
        std::shared_ptr<Core> core;
        bool told = false;
        Clock::time_point end;
    };

    static bool silent(const Leaving& l) {
        std::lock_guard<std::mutex> lk(l.core->mtx);
        return !l.core->mixer->any_sounding() && l.core->sink->heard_frames() >= l.core->device_frames;
    }

    void run() {
        std::unique_lock<std::mutex> lk(mtx_);
        while (!stop_) {
            std::vector<std::shared_ptr<Core>> done;
            for (auto it = leaving_.begin(); it != leaving_.end();) {
                if (!it->told && silent(*it)) {
                    it->told = true;
                    it->end = Clock::now() + std::chrono::milliseconds(kSettleMs);
                }
                if (!it->told || Clock::now() < it->end) {
                    ++it;
                    continue;
                }
                done.push_back(std::move(it->core));
                it = leaving_.erase(it);
            }
            lk.unlock();
            done.clear();
            lk.lock();
            if (stop_) break;
            if (leaving_.empty()) wake_.wait(lk, [this] { return stop_ || !leaving_.empty(); });
            else wake_.wait_for(lk, std::chrono::milliseconds(20), [this] { return stop_; });
        }
    }

    static constexpr std::uint32_t kSettleMs = 20;
    std::mutex mtx_;
    std::condition_variable wake_;
    std::vector<Leaving> leaving_;
    std::thread thread_;
    bool stop_ = false;
};

static bool leave_old() {
    static const bool old = std::getenv("OMC_SOUND_LEAVE_OLD") != nullptr;
    return old;
}

static std::int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void MeleeAudio::note_music_leaves(std::uint32_t ms) { Farewell::all().music_ends.store(steady_ms() + ms); }

std::uint32_t MeleeAudio::hand_over_music() {
    if (leave_old()) return 0;
    if (Farewell::all().let_go(kMusicFadeMs)) note_music_leaves(kMusicFadeMs);
    return std::uint32_t(std::clamp<std::int64_t>(Farewell::all().music_ends.load() - steady_ms(), 0, kMusicFadeMs));
}

MeleeAudio::MeleeAudio() : core_(std::make_shared<Core>()), limit_(audio::VoiceLimit::kMost, !limit_old()) {}

MeleeAudio::~MeleeAudio() {
    core_->loader.close();
    if (!leave_old() && device_active()) Farewell::all().take(std::move(core_));
}

audio::PcmCache& MeleeAudio::sound_cache() { return core_->cache; }

void MeleeAudio::bind_catalog(const data::Catalog& cat, const data::ActorCatalog& actors,
                              casc::Storage* store) {
    actors_ = &actors;
    audio_cat_.reset(new data::AudioCatalog());
    audio_cat_->build(cat);
    store_ = store;
}

bool MeleeAudio::bound() const { return actors_ && audio_cat_ && store_; }

bool MeleeAudio::start_device(audio::DeviceLoop::MakeFn make) {
    static const bool none = std::getenv("OMC_NO_SOUND_DEVICE") != nullptr;
    if (none) return false;
    if (!core_->sink) core_->sink.reset(new audio::WasapiSink(std::move(make)));
    const bool live = core_->sink->start([core = core_.get()](std::int16_t* out, std::size_t frames) {
        std::lock_guard<std::mutex> lk(core->mtx);
        core->mixer->mix(out, frames);
        core->device_frames += frames;
    });
    if (live) {
        std::lock_guard<std::mutex> lk(core_->mtx);
        const std::uint32_t r = core_->sink->rate() ? core_->sink->rate() : 44100;
        if (audio_bus_old() && core_->mixer->out_rate() != r) core_->mixer.reset(new audio::Mixer(r, 2));
        core_->mixer->set_out_rate(r);
    }
    return live;
}

bool MeleeAudio::device_active() const { return core_->sink && core_->sink->active(); }

static audio::PcmWork open_sound(const casc::Storage& store, const std::string& path) {
    audio::PcmWork work;
    const std::vector<std::uint8_t> bytes = store.read_by_name(sound_file(store, path));
    if (ends_with_ci(path, ".ogg")) {
        work.pieces = std::make_unique<audio::VorbisReader>(bytes);
    } else if (ends_with_ci(path, ".wav")) {
        audio::WavData wav;
        if (audio::decode_wav(bytes, wav)) {
            work.whole.samples = std::move(wav.samples);
            work.whole.rate = wav.rate;
            work.whole.channels = wav.channels;
        }
    }
    return work;
}

static audio::PcmClip decode_whole(const audio::PcmLoader::Open& open) {
    try {
        audio::PcmWork work = open();
        if (!work.pieces) return std::move(work.whole);
        audio::PcmClip clip;
        clip.channels = work.pieces->channels();
        clip.rate = work.pieces->rate();
        clip.samples.reserve(work.pieces->frames() * std::size_t(clip.channels));
        while (work.pieces->read(clip.samples, std::size_t(1) << 20)) {
        }
        return clip;
    } catch (...) {
        return {};
    }
}

bool MeleeAudio::in_background() const { return !decode_old() && background_.value_or(device_active()); }

bool MeleeAudio::broken(const std::string& key) const {
    std::lock_guard<std::mutex> lk(core_->mtx);
    return core_->broken.count(key) > 0;
}

MeleeAudio::Source MeleeAudio::source(std::vector<Way> ways, bool ahead) {
    if (variant_old() && ways.size() > 1) ways.resize(1);
    if (!ahead || !in_background()) {
        for (const Way& way : ways) {
            Source out{core_->cache.get(way.key, [&] { return decode_whole(way.open); }), nullptr};
            if (!out.empty()) return out;
        }
        return {};
    }
    if (ways.empty()) return {};
    while (broken(ways.front().key)) {
        ways.erase(ways.begin());
        if (ways.empty()) return {};
    }
    if (audio::PcmRef have = core_->cache.find(ways.front().key)) return {std::move(have), nullptr};
    return {nullptr, core_->loader.load(std::move(ways))};
}

std::vector<MeleeAudio::Way> MeleeAudio::file_ways(const std::vector<std::string>& files) const {
    std::vector<Way> out;
    if (store_)
        for (const std::string& file : files) out.push_back({file, [store = store_, file] { return open_sound(*store, file); }});
    return out;
}

std::vector<std::string> MeleeAudio::files_from(const data::Sound& def, std::size_t pick) {
    std::vector<std::string> out;
    for (std::size_t k = 0; k < def.assets.size(); ++k) out.push_back(def.assets[(pick + k) % def.assets.size()].file);
    return out;
}

static audio::PcmWork open_bytes(const std::vector<std::uint8_t>& bytes) {
    audio::PcmWork work;
    audio::WavData wav;
    if (audio::decode_wav(bytes, wav)) {
        work.whole.samples = std::move(wav.samples);
        work.whole.rate = wav.rate;
        work.whole.channels = wav.channels;
    } else {
        work.pieces = std::make_unique<audio::VorbisReader>(bytes);
    }
    return work;
}

audio::PcmSource MeleeAudio::script_source(const std::string& sound, int variation, const std::vector<SoundRead>& reads) {
    std::vector<Way> ways;
    const std::size_t first = std::size_t(std::max(0, variation));
    for (std::size_t k = 0; k < reads.size(); ++k)
        ways.push_back({"script:" + sound + "#" + std::to_string((first + k) % reads.size()), [read = reads[k]] { return open_bytes(read()); }});
    static const bool old = std::getenv("OMC_SCRIPT_SOUND_AHEAD_OLD") != nullptr;
    return source(std::move(ways), !old);
}

static bool script_limit_old() {
    static const bool old = std::getenv("OMC_SCRIPT_SOUND_LIMIT_OLD") != nullptr;
    return old;
}

int MeleeAudio::play_line(const std::string& sound, const std::vector<SoundRead>& reads, float gain, const std::string& category) {
    audio::SoundAsk ask = ask_for("script:" + sound, limit_old() ? std::numeric_limits<int>::min() : 32, 0, 0, false);
    ask.sound.pinned = !script_limit_old() && !limit_old();
    return play_limited(std::move(ask), script_source(sound, 0, reads), gain, 1.0, category);
}

audio::SoundAsk MeleeAudio::script_ask(const std::string& sound, bool pinned) const {
    const data::Sound* def = audio_cat_ ? audio_cat_->sound(sound) : nullptr;
    audio::SoundAsk ask = def ? ask_for(sound, *def) : ask_for(sound, 32, 0, 0, false);
    ask.sound.pinned = pinned;
    return ask;
}

bool MeleeAudio::give_way(audio::Mixer& mixer, const audio::SoundAsk& ask) {
    const auto over = [&](const audio::LiveSound& l) { return !mixer.is_active(l.id); };
    live_.erase(std::remove_if(live_.begin(), live_.end(), over), live_.end());
    for (audio::LiveSound& l : live_) l.loudness = mixer.loudness(l.id);
    const audio::SoundVerdict verdict = limit_.judge(live_, ask);
    if (!verdict.play) return false;
    for (const int id : verdict.leave) mixer.stop(id);
    live_.erase(std::remove_if(live_.begin(), live_.end(), over), live_.end());
    return true;
}

bool MeleeAudio::admit_script_sound(audio::Mixer& mixer, const std::string& sound, float loudness, bool pinned, bool only_free) {
    if (script_limit_old()) return true;
    audio::SoundAsk ask = script_ask(sound, pinned);
    ask.sound.loudness = loudness;
    ask.only_free = only_free;
    return give_way(mixer, ask);
}

void MeleeAudio::enter_script_sound(int id, const std::string& sound, bool pinned) {
    if (script_limit_old()) return;
    audio::LiveSound live = script_ask(sound, pinned).sound;
    live.id = id;
    live_.push_back(std::move(live));
}

void MeleeAudio::pin_script_sound(int id, bool pinned) {
    for (audio::LiveSound& l : live_)
        if (l.id == id) l.pinned = pinned;
}

int MeleeAudio::play_bytes(const std::string& key, const std::vector<std::uint8_t>& ogg, float gain, const std::string& category) {
    return play_limited(ask_for(key, limit_old() ? std::numeric_limits<int>::min() : 32, 0, 0, false), source({{key, [ogg] { return audio::PcmWork{{}, std::make_unique<audio::VorbisReader>(ogg)}; }}}), gain, 1.0, category);
}

audio::PcmRef MeleeAudio::clip(const std::string& path) {
    return core_->cache.get(path, [&] { return store_ ? decode_whole([&] { return open_sound(*store_, path); }) : audio::PcmClip{}; });
}

int MeleeAudio::play_clip(const std::string& key, const PcmClip& clip, float gain, double rate_factor, const std::string& category) {
    last_voice_id_ = -1;
    if (clip.empty()) return 0;
    return play_limited(ask_for(key, limit_old() ? std::numeric_limits<int>::min() : 32, 0, 0, false), {core_->cache.get(key, [&] { return clip; }), nullptr}, gain, rate_factor, category);
}

int MeleeAudio::play_limited(audio::SoundAsk ask, const Source& from, float gain, double rate_factor, const std::string& category, std::vector<float> variant_gain) {
    last_voice_id_ = -1;
    const float pan = std::exchange(pending_pan_, 0.0f);
    if (from.empty()) return 0;
    const audio::PcmRef& stored = from.clip;
    std::lock_guard<std::mutex> lk(core_->mtx);
    const int bus = !category.empty() && !audio_bus_old() ? core_->mixer->bus(category) : -1;
    ask.sound.loudness = gain * core_->mixer->bus_loudness(bus);
    ask.sound.kept = pending_join_.kept;
    if (category == "Voice" || category == "Dialogue") ask.sound.line = category;
    if (!give_way(*core_->mixer, ask)) return 0;

    audio::Voice v;
    if (from.feed) {
        v.owner = from.feed->clip;
        v.feed = from.feed;
        v.variant_gain = std::move(variant_gain);
        if (rate_factor > 0.0) v.pitch = rate_factor;
    } else {
        v.owner = stored;
        v.samples = stored->samples.data();
        v.frame_count = stored->samples.size() / std::size_t(stored->channels);
        v.src_rate = stored->rate ? stored->rate : 44100;
        v.file_rate = v.src_rate;
        if (rate_factor > 0.0 && rate_factor != 1.0) v.src_rate = std::uint32_t(double(v.src_rate) * rate_factor + 0.5);
        v.channels = stored->channels;
    }
    v.gain = gain;
    v.pan = pan;
    v.bus = bus;
    v.after = pending_join_.after;
    v.over = pending_join_.over;
    v.over_ms = pending_join_.over_ms;
    v.fade_in_ms = pending_join_.fade_in_ms;
    ask.sound.id = last_voice_id_ = core_->mixer->add_voice(v);
    live_.push_back(std::move(ask.sound));
    return 1;
}

int MeleeAudio::play_clip_limited(const std::string& sound_id, int dupe_destroy, int dupe_mute, const std::string& key,
                                  const PcmClip& clip, float gain, double rate_factor, bool dupe_prevent, int priority,
                                  const std::string& category) {
    if (clip.empty()) {
        last_voice_id_ = -1;
        return 0;
    }
    return play_limited(ask_for(sound_id, priority, dupe_destroy, dupe_mute, dupe_prevent), {core_->cache.get(key, [&] { return clip; }), nullptr}, gain, rate_factor, category);
}

bool MeleeAudio::voice_active(int id) const {
    if (id < 0 || !core_->mixer) return false;
    std::lock_guard<std::mutex> lk(core_->mtx);
    return core_->mixer->is_active(id);
}

std::optional<double> MeleeAudio::voice_seconds(int id) const {
    if (id < 0) return std::nullopt;
    const std::uint64_t heard = core_->sink ? core_->sink->heard_frames() : 0;
    std::lock_guard<std::mutex> lk(core_->mtx);
    if (!core_->mixer) return std::nullopt;
    const std::uint64_t waits = core_->device_frames - std::min(core_->device_frames, heard);
    return core_->mixer->voice_seconds(id, core_->mixer->mixed_frames() - std::min(core_->mixer->mixed_frames(), waits));
}

void MeleeAudio::stop_all_but(int keep) {
    if (!core_->mixer) return;
    std::lock_guard<std::mutex> lk(core_->mtx);
    for (const audio::LiveSound& l : live_)
        if (l.id != keep) core_->mixer->stop(l.id);
}

void MeleeAudio::stop_voice(int id, std::uint32_t fade_ms, bool equal_power) {
    if (id < 0 || !core_->mixer) return;
    std::lock_guard<std::mutex> lk(core_->mtx);
    core_->mixer->stop(id, fade_ms, equal_power);
}

bool MeleeAudio::voice_heard(int id) const {
    std::lock_guard<std::mutex> lk(core_->mtx);
    return id >= 0 && core_->mixer && core_->mixer->was_heard(id);
}

std::optional<double> MeleeAudio::voice_left(int id) const {
    std::lock_guard<std::mutex> lk(core_->mtx);
    return id >= 0 && core_->mixer ? core_->mixer->seconds_left(id) : std::nullopt;
}

int MeleeAudio::play_music(const std::string& sound_id, const Join& join) {
    last_voice_id_ = -1;
    pending_join_ = join;
    pending_join_.kept = true;
    const int played = play_sound(sound_id, 1.0f);
    pending_join_ = Join{};
    return played > 0 ? last_voice_id_ : -1;
}

namespace {

static const char* const kMixCategories[] = {
    "Alert", "Ambient", "Build", "Combat",
    "Death", "Dialogue", "Doodad", "Flames",
    "Foley", "Gather", "ME", "Mission",
    "Movement", "Movie", "Music", "Other",
    "Ready", "SAmbient", "SEmitters", "SPieces",
    "Spell", "TV", "UI", "Voice",
};
static const float kMixGame[] = {
    100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f,
    100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f,
    100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f, 100.0f,
};
static const float kMixCinematic[] = {
    0.0f, 100.0f, 40.0f, 40.0f, 40.0f, 100.0f, 40.0f, 60.0f,
    100.0f, 40.0f, 100.0f, 100.0f, 40.0f, 100.0f, 70.0f, 100.0f,
    40.0f, 100.0f, 100.0f, 100.0f, 40.0f, 100.0f, 100.0f, 0.0f,
};
static const float kMixSpeech[] = {
    0.0f, 100.0f, 25.0f, 25.0f, 25.0f, 100.0f, 40.0f, 60.0f,
    100.0f, 25.0f, 100.0f, 100.0f, 25.0f, 100.0f, 70.0f, 100.0f,
    25.0f, 100.0f, 100.0f, 100.0f, 25.0f, 100.0f, 25.0f, 0.0f,
};
static const float kMixVictory[] = {
    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f,
};
static const float kMixWon[] = {
    0.0f, 0.0f, 40.0f, 40.0f, 40.0f, 100.0f, 0.0f, 60.0f,
    100.0f, 40.0f, 100.0f, 100.0f, 40.0f, 100.0f, 70.0f, 100.0f,
    40.0f, 100.0f, 100.0f, 100.0f, 40.0f, 100.0f, 100.0f, 0.0f,
};

static_assert(sizeof(kMixWon) == sizeof(kMixGame), "the Won row must name every category");
static_assert(sizeof(kMixGame) / sizeof(kMixGame[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Game row must name every category");
static_assert(sizeof(kMixCinematic) / sizeof(kMixCinematic[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Cinematic row must name every category");
static_assert(sizeof(kMixSpeech) / sizeof(kMixSpeech[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Speech row must name every category");
static_assert(sizeof(kMixVictory) / sizeof(kMixVictory[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Victory row must name every category");

}

float MeleeAudio::beside_script(const std::string& category, float gain) const {
    const auto it = script_levels_.find(category);
    if (it == script_levels_.end()) return gain;
    if (!campaign::native_switch("OMC_SCRIPT_MIX_OLD")) return 1.0f;
    if (it->second >= 1.0f) return gain;
    return gain >= it->second ? 1.0f : gain / it->second;
}

void MeleeAudio::set_script_levels(const std::map<std::string, float>& levels, std::uint32_t fade_ms) {
    if (levels == script_levels_) return;
    script_levels_ = levels;
    apply_mix_state(mix_state(), fade_ms);
}

void MeleeAudio::apply_mix_state(MixState st, std::uint32_t fade_ms) {
    const float* row = nullptr;
    switch (st) {
        case MixState::Game: row = kMixGame; break;
        case MixState::Cinematic: row = kMixCinematic; break;
        case MixState::Speech: row = kMixSpeech; break;
        case MixState::Victory: row = kMixVictory; break;
        case MixState::Won: row = kMixWon; break;
    }
    if (!row) return;
    for (std::size_t i = 0; i < sizeof(kMixCategories) / sizeof(kMixCategories[0]); ++i)
        set_mix_gain(kMixCategories[i], beside_script(kMixCategories[i], row[i] / 100.0f), fade_ms);
    std::lock_guard<std::mutex> lk(core_->mtx);
    mix_state_ = st;
}

MeleeAudio::MixState MeleeAudio::mix_state() const {
    std::lock_guard<std::mutex> lk(core_->mtx);
    return mix_state_;
}

void MeleeAudio::set_category_gain(const std::string& category, float g) {
    std::lock_guard<std::mutex> lk(core_->mtx);
    category_gain_[category] = g;
    if (!audio_bus_old()) core_->mixer->set_bus_gain(core_->mixer->bus(category), heard_gain(category));
}

void MeleeAudio::set_mix_gain(const std::string& category, float g, std::uint32_t fade_ms) {
    static const bool old = std::getenv("OMC_MENU_SOUND_OLD") != nullptr;
    if (old) return set_category_gain(category, g);
    std::lock_guard<std::mutex> lk(core_->mtx);
    mix_gain_[category] = g;
    if (!audio_bus_old()) core_->mixer->set_bus_gain(core_->mixer->bus(category), heard_gain(category), fade_ms);
}

float MeleeAudio::heard_gain(const std::string& category) const {
    const auto own = category_gain_.find(category), mix = mix_gain_.find(category);
    return (own == category_gain_.end() ? 1.0f : own->second) * (mix == mix_gain_.end() ? 1.0f : mix->second) * (category == loud_ ? 1.0f : others_);
}

void MeleeAudio::set_most_voices(int most) {
    std::lock_guard<std::mutex> lk(core_->mtx);
    limit_.set_most(most > 0 ? most : audio::VoiceLimit::kMost);
}

void MeleeAudio::hold_down_others(const std::string& but, float level, std::uint32_t fade_ms) {
    std::lock_guard<std::mutex> lk(core_->mtx);
    if (loud_ == but && others_ == level) return;
    loud_ = but;
    others_ = level;
    for (const char* category : kMixCategories) core_->mixer->set_bus_gain(core_->mixer->bus(category), heard_gain(category), fade_ms);
}

std::string MeleeAudio::category_of(const std::string& sound_id) const {
    const data::Sound* def = bound() ? audio_cat_->sound(sound_id) : nullptr;
    return def ? def->category.value_or("") : std::string();
}

float MeleeAudio::category_gain(const std::string& category) const {
    std::lock_guard<std::mutex> lk(core_->mtx);
    return heard_gain(category);
}

double MeleeAudio::pitch_rate_factor(const std::string& pitch_pair, const std::string& sound_id,
                                     std::uint64_t play_index) {
    if (pitch_pair.empty()) return 1.0;
    const std::size_t comma = pitch_pair.find(',');
    double lo = 0.0, hi = 0.0;
    try {
        lo = std::stod(comma == std::string::npos ? pitch_pair : pitch_pair.substr(0, comma));
        hi = comma == std::string::npos ? lo : std::stod(pitch_pair.substr(comma + 1));
    } catch (const std::exception&) {
        return 1.0;
    }
    if (hi < lo) std::swap(lo, hi);
    if (hi == lo) return std::pow(2.0, lo / 12.0);
    std::uint64_t h = 1099511628211ull;
    for (char ch : sound_id) {
        h ^= std::uint64_t(static_cast<unsigned char>(ch));
        h *= 1469598103934665603ull;
    }
    h ^= play_index * 0x9E3779B97F4A7C15ull + 0x5851F42D4C957F2Dull;
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    const double u = double(h >> 11) / double(1ull << 53);
    return std::pow(2.0, (lo + (hi - lo) * u) / 12.0);
}

static double play_unit_draw(const std::string& sound_id, std::uint64_t play_index) {
    std::uint64_t h = 1099511628211ull;
    for (char ch : sound_id) {
        h ^= std::uint64_t(static_cast<unsigned char>(ch));
        h *= 1469598103934665603ull;
    }
    h ^= play_index * 0x9E3779B97F4A7C15ull + 0x5851F42D4C957F2Dull;
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return double(h >> 11) / double(1ull << 53);
}

float MeleeAudio::volume_db_pair_to_gain(const std::string& db_pair, const std::string& sound_id,
                                         std::uint64_t play_index) {
    if (db_pair.empty()) return 1.0f;
    const std::size_t comma = db_pair.find(',');
    double lo = 0.0, hi = 0.0;
    try {
        lo = std::stod(comma == std::string::npos ? db_pair : db_pair.substr(0, comma));
        hi = comma == std::string::npos ? lo : std::stod(db_pair.substr(comma + 1));
    } catch (const std::exception&) {
        return 1.0f;
    }
    if (hi < lo) std::swap(lo, hi);
    const double db = hi == lo ? lo : lo + (hi - lo) * play_unit_draw(sound_id + "|Volume", play_index);
    if (db <= -96.0) return 0.0f;
    if (db >= 12.0) return 4.0f;
    return float(std::pow(10.0, db / 20.0));
}

float MeleeAudio::volume_db_pair_to_gain(const std::string& db_pair) {
    if (db_pair.empty()) return 1.0f;
    const std::size_t comma = db_pair.find(',');
    const std::string lo = comma == std::string::npos ? db_pair : db_pair.substr(0, comma);
    try {
        const double db = std::stod(lo);
        if (db <= -96.0) return 0.0f;
        if (db >= 0.0) return 1.0f;
        return float(std::pow(10.0, db / 20.0));
    } catch (const std::exception&) {
        return 1.0f;
    }
}

std::uint64_t MeleeAudio::play_hash(const std::string& sound_id, std::uint64_t play_index) {
    std::uint64_t h = 1469598103934665603ull;
    for (char ch : sound_id) {
        h ^= std::uint64_t(static_cast<unsigned char>(ch));
        h *= 1099511628211ull;
    }
    h ^= play_index + 0x9E3779B97F4A7C15ull;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return h;
}

std::size_t MeleeAudio::weighted_pick(const std::vector<float>& weights, std::uint64_t hash) {
    if (weights.empty()) return 0;
    double total = 0.0;
    for (float w : weights) total += w > 0.0f ? double(w) : 0.0;
    if (total <= 0.0) return std::size_t(hash % weights.size());
    const double u = double(std::uint32_t(hash >> 16)) / 4294967296.0 * total;
    double acc = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        acc += weights[i] > 0.0f ? double(weights[i]) : 0.0;
        if (u < acc) return i;
    }
    return weights.size() - 1;
}

bool MeleeAudio::chance_allows(const std::optional<std::string>& chance, std::uint64_t hash) {
    if (!chance || chance->empty()) return true;
    const double c = std::atof(chance->c_str());
    if (c >= 100.0) return true;
    if (c <= 0.0) return false;
    return double(hash % 10000ull) / 100.0 < c;
}

std::size_t MeleeAudio::select_variation(const std::string& sound_id, const std::string& select,
                                         std::size_t asset_count, std::uint64_t play_index) {
    if (asset_count == 0) return 0;
    if (select == "Sequential") return std::size_t(play_index % asset_count);
    return std::size_t(play_hash(sound_id, play_index) % asset_count);
}
std::size_t MeleeAudio::pick_asset(const data::Sound& def, const std::string& sound_id, std::uint64_t play_index) {
    const std::string select = def.select ? *def.select : std::string();
    bool any_weight = false;
    std::vector<float> weights;
    for (const data::SoundAsset& a : def.assets) {
        float w = kDefaultAssetWeight;
        if (a.weight && !a.weight->empty()) { w = float(std::atof(a.weight->c_str())); any_weight = true; }
        weights.push_back(w);
    }
    if (any_weight && select != "Sequential") return weighted_pick(weights, play_hash(sound_id, play_index));
    return select_variation(sound_id, select, def.assets.size(), play_index);
}

std::string MeleeAudio::next_file(const std::string& sound_id) const {
    const data::Sound* def = bound() ? audio_cat_->sound(sound_id) : nullptr;
    if (!def || def->assets.empty()) return {};
    std::lock_guard<std::mutex> lk(core_->mtx);
    const auto it = play_count_.find(sound_id);
    return def->assets[pick_asset(*def, sound_id, it == play_count_.end() ? 0 : it->second) % def->assets.size()].file;
}

bool MeleeAudio::prepare(const std::string& sound_id) {
    const data::Sound* def = bound() ? audio_cat_->sound(sound_id) : nullptr;
    if (!def || def->assets.empty()) return true;
    std::uint64_t play_index = 0;
    {
        std::lock_guard<std::mutex> lk(core_->mtx);
        const auto it = play_count_.find(sound_id);
        if (it != play_count_.end()) play_index = it->second;
    }
    std::vector<std::string> files = files_from(*def, pick_asset(*def, sound_id, play_index));
    if (files != warm_files_ || (!warm_ && !warm_clip_)) {
        warm_files_ = files;
        warm_.reset();
        warm_clip_ = core_->cache.find(files.front());
        if (warm_clip_ || broken(files.front())) return true;
        if (variant_old()) files.resize(1);
        warm_ = core_->loader.load(file_ways(files));
    }
    if (!warm_) return true;
    const audio::PcmFeed::State state = warm_->state.load();
    if (in_background()) return state != audio::PcmFeed::State::Waiting;
    return state == audio::PcmFeed::State::Whole || state == audio::PcmFeed::State::Failed;
}

int MeleeAudio::play_sound(const std::string& sound_id, float gain) {
    last_sound_id_ = sound_id;
    if (!bound() || sound_id.empty()) return 0;
    const data::Sound* def = audio_cat_->sound(sound_id);
    if (!def || def->assets.empty()) return 0;
    std::uint64_t play_index = 0;
    {
        std::lock_guard<std::mutex> lk(core_->mtx);
        play_index = play_count_[sound_id]++;
    }
    const std::uint64_t hash = play_hash(sound_id, play_index);
    if (!chance_allows(def->chance, hash)) return 0;
    const std::size_t pick = pick_asset(*def, sound_id, play_index);
    const std::vector<std::string> files = files_from(*def, pick);
    const auto gain_of = [&](const data::SoundAsset& a) {
        float g = gain;
        if (def->volume) g *= volume_db_pair_to_gain(*def->volume, sound_id, play_index);
        if (def->category && audio_bus_old()) g *= category_gain(*def->category);
        if (a.volume) g *= volume_db_pair_to_gain(*a.volume, sound_id, play_index);
        return g;
    };
    for (std::size_t tries = 0; tries < files.size(); ++tries) {
        const auto before = std::chrono::steady_clock::now();
        const std::vector<std::string> rest(files.begin() + std::ptrdiff_t(tries), files.end());
        if (in_background() ? broken(rest.front()) : false) continue;
        const Source sound = source(file_ways(in_background() ? rest : std::vector<std::string>{rest.front()}));
        const double load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
        if (files == warm_files_) {
            warm_files_.clear();
            warm_clip_.reset();
            warm_.reset();
        }
        if (sound.empty()) continue;
        std::vector<float> gains;
        for (std::size_t k = tries; k < files.size(); ++k) gains.push_back(gain_of(def->assets[(pick + k) % def->assets.size()]));
        const float g = gains.front();
        const double rate = def->pitch ? pitch_rate_factor(*def->pitch, sound_id, play_index) : 1.0;
        const int n = play_limited(ask_for(sound_id, *def), sound, g, rate, def->category.value_or(""), std::move(gains));
        trace_sound(sound_id, rest.front(), def->category.value_or(""), g, rate, n, load_ms);
        return n;
    }
    trace_sound(sound_id, "-", def->category.value_or(""), 0.0f, 1.0, 0, 0.0);
    return 0;
}

int MeleeAudio::play_event(const std::string& unit_catalog_id, data::UnitEvent ev, float gain, float listener_distance,
                           float listener_pan) {
    if (!bound()) return 0;
    last_rolloff_gain_ = 1.0f;
    pending_pan_ = listener_pan;
    std::vector<data::SoundCue> cues =
        data::resolve_sound_cues(*actors_, *audio_cat_, unit_catalog_id, ev);
    std::vector<std::string> order;
    std::unordered_map<std::string, std::vector<const data::SoundCue*>> by_sound;
    for (const data::SoundCue& c : cues) {
        auto& v = by_sound[c.sound_id];
        if (v.empty()) order.push_back(c.sound_id);
        v.push_back(&c);
    }
    int voices = 0;
    bool any_asset = false;
    for (const std::string& sid : order) {
        const std::vector<const data::SoundCue*>& variants = by_sound[sid];
        const data::Sound* def = audio_cat_->sound(sid);
        std::uint64_t play_index = 0;
        {
            std::lock_guard<std::mutex> lk(core_->mtx);
            play_index = play_count_[sid]++;
        }
        const std::string select = def && def->select ? *def->select : std::string();
        const std::uint64_t hash = play_hash(sid, play_index);
        if (def && !chance_allows(def->chance, hash)) continue;
        auto asset_of = [&](const data::SoundCue* c) -> const data::SoundAsset* {
            if (!def) return nullptr;
            for (const data::SoundAsset& a : def->assets)
                if (a.file == c->asset_path) return &a;
            return nullptr;
        };
        bool any_weight = false;
        std::vector<float> weights;
        for (const data::SoundCue* c : variants) {
            const data::SoundAsset* a = asset_of(c);
            float w = kDefaultAssetWeight;
            if (a && a->weight && !a->weight->empty()) { w = float(std::atof(a->weight->c_str())); any_weight = true; }
            weights.push_back(w);
        }
        std::size_t pick = select_variation(sid, select, variants.size(), play_index);
        if (any_weight && select != "Sequential") pick = weighted_pick(weights, hash);
        Source sound;
        const data::SoundCue* chosen = nullptr;
        std::size_t first = 0;
        for (std::size_t tries = 0; tries < variants.size(); ++tries) {
            const data::SoundCue* cand = variants[(pick + tries) % variants.size()];
            if (in_background() && broken(cand->asset_path)) continue;
            std::vector<std::string> rest;
            for (std::size_t k = tries; k < (in_background() ? variants.size() : tries + 1); ++k) rest.push_back(variants[(pick + k) % variants.size()]->asset_path);
            Source c = source(file_ways(rest));
            if (!c.empty()) {
                sound = std::move(c);
                chosen = cand;
                first = pick + tries;
                break;
            }
        }
        if (!chosen) continue;
        any_asset = true;
        float g = gain;
        if (def) {
            if (def->volume) g *= volume_db_pair_to_gain(*def->volume, sid, play_index);
            if (def->category && audio_bus_old()) g *= category_gain(*def->category);
            const bool two_d = def->mode && *def->mode == "2D";
            if (two_d) pending_pan_ = 0.0f;
            if (!two_d && listener_distance >= 0.0f && !def->rolloff.empty()) {
                const float r = data::rolloff_gain(*def, listener_distance);
                last_rolloff_gain_ = r;
                g *= r;
                if (r <= 0.0f) continue;
            }
        }
        std::vector<float> gains;
        for (std::size_t k = first; k < pick + variants.size(); ++k) {
            const data::SoundAsset* a = asset_of(variants[k % variants.size()]);
            gains.push_back(a && a->volume ? g * volume_db_pair_to_gain(*a->volume, sid, play_index) : g);
        }
        g = gains.front();
        const double rate = def && def->pitch ? pitch_rate_factor(*def->pitch, sid, play_index) : 1.0;
        voices += def ? play_limited(ask_for(sid, *def), sound, g, rate, def->category.value_or(""), std::move(gains))
                      : play_limited(ask_for(sid, 32, 0, 0, false), sound, g, rate, {}, std::move(gains));
    }
    if (any_asset)
        mark_resolved(unit_catalog_id + "|" + std::string(data::to_string(ev)));
    return voices;
}

void MeleeAudio::render(std::int16_t* out, std::size_t frames) {
    std::lock_guard<std::mutex> lk(core_->mtx);
    if (core_->mixer)
        core_->mixer->mix(out, frames);
    else
        std::fill(out, out + frames * 2, std::int16_t(0));
}

void MeleeAudio::with_mixer(const std::function<void(audio::Mixer&)>& use) {
    std::lock_guard<std::mutex> lk(core_->mtx);
    if (core_->mixer) use(*core_->mixer);
}

std::size_t MeleeAudio::cached_assets() const { return core_->cache.count(); }

void MeleeAudio::mark_resolved(const std::string& key) {
    std::lock_guard<std::mutex> lk(core_->mtx);
    resolved_[key] = 1;
}
std::uint32_t MeleeAudio::voice_src_rate(int id) const {
    std::lock_guard<std::mutex> lk(core_->mtx);
    const audio::Voice* v = core_->mixer ? core_->mixer->voice(id) : nullptr;
    return v ? v->src_rate : 0u;
}

std::size_t MeleeAudio::voice_count() const {
    std::lock_guard<std::mutex> lk(core_->mtx);
    return core_->mixer ? core_->mixer->voice_count() : 0;
}

}
