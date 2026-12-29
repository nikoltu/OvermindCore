#include "match_internal.hpp"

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

static bool audio_bus_old() {
    static const bool old = std::getenv("OMC_AUDIO_BUS_OLD") != nullptr;
    return old;
}

MeleeAudio::MeleeAudio() : mixer_(new audio::Mixer(44100, 2)) {}

MeleeAudio::~MeleeAudio() {
    if (sink_) sink_->stop();
    sink_.reset();
}

void MeleeAudio::bind_catalog(const data::Catalog& cat, const data::ActorCatalog& actors,
                              casc::Storage* store) {
    actors_ = &actors;
    audio_cat_.reset(new data::AudioCatalog());
    audio_cat_->build(cat);
    store_ = store;
}

bool MeleeAudio::bound() const { return actors_ && audio_cat_ && store_; }

bool MeleeAudio::start_device() {
    if (!sink_) sink_.reset(new audio::WasapiSink());
    const bool live = sink_->start([this](std::int16_t* out, std::size_t frames) {
        this->render(out, frames);
    });
    if (live) {
        std::lock_guard<std::mutex> lk(mtx_);
        const std::uint32_t r = sink_->rate() ? sink_->rate() : 44100;
        if (audio_bus_old() && mixer_->out_rate() != r) mixer_.reset(new audio::Mixer(r, 2));
        mixer_->set_out_rate(r);
    }
    return live;
}

bool MeleeAudio::device_active() const { return sink_ && sink_->active(); }

static audio::PcmClip decode_sound(casc::Storage* store, const std::string& path) {
    audio::PcmClip clip;
    if (store) {
        try {
            std::vector<std::uint8_t> bytes = store->read_by_name(path);
            if (ends_with_ci(path, ".ogg")) {
                audio::VorbisPcm p = audio::decode_ogg_vorbis(bytes);
                clip.samples = std::move(p.interleaved);
                clip.rate = p.rate;
                clip.channels = p.channels;
            } else if (ends_with_ci(path, ".wav")) {
                audio::WavData wav;
                if (audio::decode_wav(bytes, wav)) {
                    clip.samples = std::move(wav.samples);
                    clip.rate = wav.rate;
                    clip.channels = wav.channels;
                }
            }
        } catch (...) {
            clip.samples.clear();
            clip.channels = 0;
        }
    }
    return clip;
}

audio::PcmRef MeleeAudio::clip(const std::string& path) {
    return cache_.get(path, [&] { return decode_sound(store_, path); });
}

int MeleeAudio::play_clip(const std::string& key, const PcmClip& clip, float gain, double rate_factor, const std::string& category) {
    last_voice_id_ = -1;
    if (clip.empty()) return 0;
    return play_ref(cache_.get(key, [&] { return clip; }), gain, rate_factor, category);
}

int MeleeAudio::play_ref(const audio::PcmRef& stored, float gain, double rate_factor, const std::string& category) {
    last_voice_id_ = -1;
    if (!stored || stored->empty()) return 0;
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<int> live;
    live.reserve(recent_ids_.size());
    for (int id : recent_ids_)
        if (mixer_->is_active(id)) live.push_back(id);
    recent_ids_.swap(live);
    if (int(recent_ids_.size()) >= max_active_voices_) return 0;

    audio::Voice v;
    v.owner = stored;
    v.samples = stored->samples.data();
    v.frame_count = stored->samples.size() / std::size_t(stored->channels);
    v.src_rate = stored->rate ? stored->rate : 44100;
    if (rate_factor > 0.0 && rate_factor != 1.0) v.src_rate = std::uint32_t(double(v.src_rate) * rate_factor + 0.5);
    v.channels = stored->channels;
    v.gain = gain;
    v.pan = pending_pan_;
    if (!category.empty() && !audio_bus_old()) v.bus = mixer_->bus(category);
    pending_pan_ = 0.0f;
    const int id = mixer_->add_voice(v);
    recent_ids_.push_back(id);
    last_voice_id_ = id;
    return 1;
}

int MeleeAudio::play_clip_limited(const std::string& sound_id, int dupe_destroy, int dupe_mute, const std::string& key,
                                  const PcmClip& clip, float gain, double rate_factor, bool dupe_prevent, int priority,
                                  const std::string& category) {
    if (clip.empty()) {
        last_voice_id_ = -1;
        return 0;
    }
    return play_limited(sound_id, dupe_destroy, dupe_mute, cache_.get(key, [&] { return clip; }), gain, rate_factor, dupe_prevent, priority,
                        category);
}

int MeleeAudio::play_limited(const std::string& sound_id, int dupe_destroy, int dupe_mute, const audio::PcmRef& clip, float gain,
                             double rate_factor, bool dupe_prevent, int priority, const std::string& category) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        std::vector<LiveVoice> live;
        live.reserve(voice_sounds_.size());
        for (const LiveVoice& vs : voice_sounds_)
            if (mixer_ && mixer_->is_active(vs.id)) live.push_back(vs);
        voice_sounds_.swap(live);
        int same = 0;
        for (const LiveVoice& vs : voice_sounds_) same += vs.sound == sound_id;
        if (dupe_mute > 0 && same >= dupe_mute) return 0;
        if (dupe_destroy > 0 && same >= dupe_destroy) {
            if (dupe_prevent || !mixer_) return 0;
            for (auto it = voice_sounds_.begin(); it != voice_sounds_.end(); ++it)
                if (it->sound == sound_id) {
                    mixer_->stop(it->id);
                    voice_sounds_.erase(it);
                    break;
                }
        }
        if (mixer_ && int(voice_sounds_.size()) >= max_active_voices_) {
            auto lowest = voice_sounds_.end();
            for (auto it = voice_sounds_.begin(); it != voice_sounds_.end(); ++it)
                if (lowest == voice_sounds_.end() || it->priority < lowest->priority) lowest = it;
            if (lowest != voice_sounds_.end() && lowest->priority < priority) {
                mixer_->stop(lowest->id);
                voice_sounds_.erase(lowest);
            }
        }
        pending_priority_ = priority;
    }
    const int n = play_ref(clip, gain, rate_factor, category);
    if (n > 0 && last_voice_id_ >= 0) {
        std::lock_guard<std::mutex> lk(mtx_);
        voice_sounds_.push_back(LiveVoice{last_voice_id_, sound_id, priority});
    }
    return n;
}

bool MeleeAudio::voice_active(int id) const {
    if (id < 0 || !mixer_) return false;
    std::lock_guard<std::mutex> lk(mtx_);
    return mixer_->is_active(id);
}

void MeleeAudio::stop_all_but(int keep) {
    if (!mixer_) return;
    std::lock_guard<std::mutex> lk(mtx_);
    for (const int id : recent_ids_)
        if (id != keep) mixer_->stop(id);
}

void MeleeAudio::stop_voice(int id) {
    if (id < 0 || !mixer_) return;
    std::lock_guard<std::mutex> lk(mtx_);
    mixer_->stop(id);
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

static_assert(sizeof(kMixGame) / sizeof(kMixGame[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Game row must name every category");
static_assert(sizeof(kMixCinematic) / sizeof(kMixCinematic[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Cinematic row must name every category");
static_assert(sizeof(kMixSpeech) / sizeof(kMixSpeech[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Speech row must name every category");
static_assert(sizeof(kMixVictory) / sizeof(kMixVictory[0]) == sizeof(kMixCategories) / sizeof(kMixCategories[0]),
              "the Victory row must name every category");

}

void MeleeAudio::apply_mix_state(MixState st) {
    const float* row = nullptr;
    switch (st) {
        case MixState::Game: row = kMixGame; break;
        case MixState::Cinematic: row = kMixCinematic; break;
        case MixState::Speech: row = kMixSpeech; break;
        case MixState::Victory: row = kMixVictory; break;
    }
    if (!row) return;
    for (std::size_t i = 0; i < sizeof(kMixCategories) / sizeof(kMixCategories[0]); ++i)
        set_category_gain(kMixCategories[i], row[i] / 100.0f);
    std::lock_guard<std::mutex> lk(mtx_);
    mix_state_ = st;
}

MeleeAudio::MixState MeleeAudio::mix_state() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return mix_state_;
}

void MeleeAudio::set_category_gain(const std::string& category, float g) {
    std::lock_guard<std::mutex> lk(mtx_);
    category_gain_[category] = g;
    if (!audio_bus_old()) mixer_->set_bus_gain(mixer_->bus(category), g);
}

float MeleeAudio::category_gain(const std::string& category) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = category_gain_.find(category);
    return it == category_gain_.end() ? 1.0f : it->second;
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
int MeleeAudio::play_sound(const std::string& sound_id, float gain) {
    last_sound_id_ = sound_id;
    if (!bound() || sound_id.empty()) return 0;
    const data::Sound* def = audio_cat_->sound(sound_id);
    if (!def || def->assets.empty()) return 0;
    std::uint64_t play_index = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        play_index = play_count_[sound_id]++;
    }
    const std::uint64_t hash = play_hash(sound_id, play_index);
    if (!chance_allows(def->chance, hash)) return 0;
    const std::string select = def->select ? *def->select : std::string();
    bool any_weight = false;
    std::vector<float> weights;
    for (const data::SoundAsset& a : def->assets) {
        float w = kDefaultAssetWeight;
        if (a.weight && !a.weight->empty()) { w = float(std::atof(a.weight->c_str())); any_weight = true; }
        weights.push_back(w);
    }
    std::size_t pick = select_variation(sound_id, select, def->assets.size(), play_index);
    if (any_weight && select != "Sequential") pick = weighted_pick(weights, hash);
    for (std::size_t tries = 0; tries < def->assets.size(); ++tries) {
        const data::SoundAsset& a = def->assets[(pick + tries) % def->assets.size()];
        const audio::PcmRef sound = clip(a.file);
        if (!sound || sound->empty()) continue;
        float g = gain;
        if (def->volume) g *= volume_db_pair_to_gain(*def->volume, sound_id, play_index);
        if (def->category && audio_bus_old()) g *= category_gain(*def->category);
        if (a.volume) g *= volume_db_pair_to_gain(*a.volume, sound_id, play_index);
        const double rate = def->pitch ? pitch_rate_factor(*def->pitch, sound_id, play_index) : 1.0;
        return play_limited(sound_id, def->dupe_destroy, def->dupe_mute, sound, g, rate, def->dupe_prevent, def->resource_priority, def->category.value_or(""));
    }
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
            std::lock_guard<std::mutex> lk(mtx_);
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
        audio::PcmRef sound;
        const data::SoundCue* chosen = nullptr;
        for (std::size_t tries = 0; tries < variants.size(); ++tries) {
            const data::SoundCue* cand = variants[(pick + tries) % variants.size()];
            audio::PcmRef c = clip(cand->asset_path);
            if (c && !c->empty()) {
                sound = std::move(c);
                chosen = cand;
                break;
            }
        }
        if (!sound || !chosen) continue;
        any_asset = true;
        float g = gain;
        if (def) {
            if (def->volume) g *= volume_db_pair_to_gain(*def->volume, sid, play_index);
            if (def->category && audio_bus_old()) g *= category_gain(*def->category);
            if (const data::SoundAsset* a = asset_of(chosen); a && a->volume) g *= volume_db_pair_to_gain(*a->volume, sid, play_index);
            const bool two_d = def->mode && *def->mode == "2D";
            if (two_d) pending_pan_ = 0.0f;
            if (!two_d && listener_distance >= 0.0f && !def->rolloff.empty()) {
                const float r = data::rolloff_gain(*def, listener_distance);
                last_rolloff_gain_ = r;
                g *= r;
                if (r <= 0.0f) continue;
            }
        }
        const double rate = def && def->pitch ? pitch_rate_factor(*def->pitch, sid, play_index) : 1.0;
        voices += def ? play_limited(sid, def->dupe_destroy, def->dupe_mute, sound, g, rate, def->dupe_prevent, def->resource_priority, def->category.value_or(""))
                      : play_ref(sound, g, rate, {});
    }
    if (any_asset)
        mark_resolved(unit_catalog_id + "|" + std::string(data::to_string(ev)));
    return voices;
}

void MeleeAudio::render(std::int16_t* out, std::size_t frames) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (mixer_)
        mixer_->mix(out, frames);
    else
        std::fill(out, out + frames * 2, std::int16_t(0));
}

void MeleeAudio::with_mixer(const std::function<void(audio::Mixer&)>& use) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (mixer_) use(*mixer_);
}

std::size_t MeleeAudio::cached_assets() const { return cache_.count(); }

void MeleeAudio::mark_resolved(const std::string& key) {
    std::lock_guard<std::mutex> lk(mtx_);
    resolved_[key] = 1;
}
std::uint32_t MeleeAudio::voice_src_rate(int id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    const audio::Voice* v = mixer_ ? mixer_->voice(id) : nullptr;
    return v ? v->src_rate : 0u;
}

std::size_t MeleeAudio::voice_count() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return mixer_ ? mixer_->voice_count() : 0;
}

}
