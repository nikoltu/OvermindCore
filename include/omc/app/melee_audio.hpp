#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/audio/pcm_cache.hpp"
#include "omc/data/sound_events.hpp"

namespace omc::audio {
class Mixer;
class WasapiSink;
}
namespace omc::casc {
class Storage;
}
namespace omc::data {
class ActorCatalog;
class AudioCatalog;
class Catalog;
}

namespace omc::app {

class MeleeAudio {
public:
    using PcmClip = audio::PcmClip;

    MeleeAudio();
    ~MeleeAudio();
    MeleeAudio(const MeleeAudio&) = delete;
    MeleeAudio& operator=(const MeleeAudio&) = delete;

    void bind_catalog(const data::Catalog& cat, const data::ActorCatalog& actors,
                      casc::Storage* store);
    bool bound() const;

    bool start_device();
    bool device_active() const;

    int play_event(const std::string& unit_catalog_id, data::UnitEvent ev, float gain = 1.0f,
                   float listener_distance = -1.0f, float listener_pan = 0.0f);

    int play_clip(const std::string& key, const PcmClip& clip, float gain = 1.0f, double rate_factor = 1.0,
                  const std::string& category = {});
    int play_clip_limited(const std::string& sound_id, int dupe_destroy, int dupe_mute, const std::string& key,
                          const PcmClip& clip, float gain = 1.0f, double rate_factor = 1.0, bool dupe_prevent = false,
                          int priority = 32, const std::string& category = {});
    int play_sound(const std::string& sound_id, float gain = 1.0f);
    int last_voice_id() const { return last_voice_id_; }
    bool voice_active(int id) const;
    void stop_voice(int id);
    void stop_all_but(int keep);
    int last_voice_id_ = -1;
    std::string last_sound_id_;
    float last_rolloff_gain_ = 1.0f;

    void set_category_gain(const std::string& category, float gain);
    float category_gain(const std::string& category) const;

    enum class MixState { Game, Cinematic, Speech, Victory };
    void apply_mix_state(MixState s);
    MixState mix_state() const;

    static float volume_db_pair_to_gain(const std::string& db_pair);
    static float volume_db_pair_to_gain(const std::string& db_pair, const std::string& sound_id,
                                        std::uint64_t play_index);
    static std::uint64_t play_hash(const std::string& sound_id, std::uint64_t play_index);
    static constexpr float kDefaultAssetWeight = 10.0f;
    static std::size_t weighted_pick(const std::vector<float>& weights, std::uint64_t hash);
    static bool chance_allows(const std::optional<std::string>& chance, std::uint64_t hash);
    static double pitch_rate_factor(const std::string& pitch_pair, const std::string& sound_id,
                                    std::uint64_t play_index);

    static std::size_t select_variation(const std::string& sound_id, const std::string& select,
                                        std::size_t asset_count, std::uint64_t play_index);

    void render(std::int16_t* out, std::size_t frames);
    void with_mixer(const std::function<void(audio::Mixer&)>& use);

    audio::PcmRef clip(const std::string& path);
    audio::PcmCache& sound_cache() { return cache_; }
    std::size_t cached_assets() const;
    std::size_t voice_count() const;
    std::uint32_t voice_src_rate(int id) const;

private:
    int play_ref(const audio::PcmRef& clip, float gain, double rate_factor, const std::string& category);
    int play_limited(const std::string& sound_id, int dupe_destroy, int dupe_mute, const audio::PcmRef& clip, float gain,
                     double rate_factor, bool dupe_prevent, int priority, const std::string& category);
    void mark_resolved(const std::string& key);

    mutable std::mutex mtx_;
    std::unique_ptr<audio::Mixer> mixer_;
    std::unique_ptr<audio::WasapiSink> sink_;
    audio::PcmCache cache_;
    const data::ActorCatalog* actors_ = nullptr;
    std::unique_ptr<data::AudioCatalog> audio_cat_;
    casc::Storage* store_ = nullptr;
    std::unordered_map<std::string, char> resolved_;
    std::vector<int> recent_ids_;
    struct LiveVoice {
        int id;
        std::string sound;
        int priority;
    };
    std::vector<LiveVoice> voice_sounds_;
    int pending_priority_ = 32;
    float pending_pan_ = 0.0f;
    int max_active_voices_ = 24;
    std::unordered_map<std::string, std::uint64_t> play_count_;
    std::unordered_map<std::string, float> category_gain_;
    MixState mix_state_ = MixState::Game;
};

}
