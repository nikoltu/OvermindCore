#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/audio/device_loop.hpp"
#include "omc/audio/pcm_cache.hpp"
#include "omc/audio/pcm_loader.hpp"
#include "omc/audio/voice_limit.hpp"
#include "omc/data/sound_events.hpp"

namespace omc::audio {
class Mixer;
}
namespace omc::casc {
class Storage;
}
namespace omc::data {
class ActorCatalog;
class AudioCatalog;
class Catalog;
struct Sound;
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

    bool start_device(audio::DeviceLoop::MakeFn make = {});
    static std::uint32_t hand_over_music();
    static void note_music_leaves(std::uint32_t ms);
    bool device_active() const;

    int play_event(const std::string& unit_catalog_id, data::UnitEvent ev, float gain = 1.0f,
                   float listener_distance = -1.0f, float listener_pan = 0.0f);

    int play_clip(const std::string& key, const PcmClip& clip, float gain = 1.0f, double rate_factor = 1.0,
                  const std::string& category = {});
    int play_clip_limited(const std::string& sound_id, int dupe_destroy, int dupe_mute, const std::string& key,
                          const PcmClip& clip, float gain = 1.0f, double rate_factor = 1.0, bool dupe_prevent = false,
                          int priority = 32, const std::string& category = {});
    int play_bytes(const std::string& key, const std::vector<std::uint8_t>& ogg, float gain, const std::string& category);
    using SoundRead = std::function<std::vector<std::uint8_t>()>;
    audio::PcmSource script_source(const std::string& sound, int variation, const std::vector<SoundRead>& reads);
    int play_line(const std::string& sound, const std::vector<SoundRead>& reads, float gain, const std::string& category);
    bool admit_script_sound(audio::Mixer& mixer, const std::string& sound, float loudness, bool pinned, bool only_free);
    void enter_script_sound(int id, const std::string& sound, bool pinned);
    void pin_script_sound(int id, bool pinned);
    int play_sound(const std::string& sound_id, float gain = 1.0f);
    int play_sound_at(const std::string& sound_id, float gain, float distance, float pan);
    float noise_gain(const std::string& sound_id, float distance) const;
    struct Join {
        int after = -1;
        int over = -1;
        std::uint32_t over_ms = 0;
        std::uint32_t fade_in_ms = 0;
        bool kept = false;
    };
    static constexpr std::uint32_t kMusicFadeMs = 2000;
    static constexpr double kMusicAheadSeconds = 10.0;
    int play_music(const std::string& sound_id, const Join& join);
    bool voice_heard(int id) const;
    std::optional<double> voice_left(int id) const;
    std::string next_file(const std::string& sound_id) const;
    bool prepare(const std::string& sound_id);
    int last_voice_id() const { return last_voice_id_; }
    bool voice_active(int id) const;
    std::optional<double> voice_seconds(int id) const;
    void stop_voice(int id, std::uint32_t fade_ms = 0, bool equal_power = false);
    void stop_all_but(int keep);
    int last_voice_id_ = -1;
    std::string last_sound_id_;
    float last_rolloff_gain_ = 1.0f;

    void set_category_gain(const std::string& category, float gain);
    float category_gain(const std::string& category) const;

    void set_most_voices(int most);
    void hold_down_others(const std::string& but, float level, std::uint32_t fade_ms);
    void set_script_levels(const std::map<std::string, float>& levels, std::uint32_t fade_ms);
    std::string category_of(const std::string& sound_id) const;

    enum class MixState { Game, Cinematic, Speech, Victory, Won };
    static constexpr std::uint32_t kMixFadeMs = 500;
    void apply_mix_state(MixState s, std::uint32_t fade_ms = 0);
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
    void set_background_decoding(bool on) { background_ = on; }
    audio::PcmCache& sound_cache();
    std::size_t cached_assets() const;
    std::size_t voice_count() const;
    std::uint32_t voice_src_rate(int id) const;

private:
    using Source = audio::PcmSource;
    using Way = audio::PcmLoader::Way;
    bool in_background() const;
    bool broken(const std::string& key) const;
    Source source(std::vector<Way> ways, bool ahead = true);
    std::vector<Way> file_ways(const std::vector<std::string>& files) const;
    static std::vector<std::string> files_from(const data::Sound& def, std::size_t pick);
    audio::SoundAsk script_ask(const std::string& sound, bool pinned) const;
    bool give_way(audio::Mixer& mixer, const audio::SoundAsk& ask);
    int play_limited(audio::SoundAsk ask, const Source& from, float gain, double rate_factor, const std::string& category, std::vector<float> variant_gain = {});
    void mark_resolved(const std::string& key);
    void set_mix_gain(const std::string& category, float gain, std::uint32_t fade_ms);
    float heard_gain(const std::string& category) const;
    static std::size_t pick_asset(const data::Sound& def, const std::string& sound_id, std::uint64_t play_index);

    struct Core;
    class Farewell;
    std::shared_ptr<Core> core_;
    const data::ActorCatalog* actors_ = nullptr;
    std::unique_ptr<data::AudioCatalog> audio_cat_;
    casc::Storage* store_ = nullptr;
    std::unordered_map<std::string, char> resolved_;
    std::vector<audio::LiveSound> live_;
    audio::VoiceLimit limit_;
    float pending_pan_ = 0.0f;
    Join pending_join_;
    std::unordered_map<std::string, std::uint64_t> play_count_;
    std::unordered_map<std::string, float> category_gain_, mix_gain_;
    std::map<std::string, float> script_levels_;
    float beside_script(const std::string& category, float gain) const;
    MixState mix_state_ = MixState::Game;
    std::string loud_;
    float others_ = 1.0f;
    std::vector<std::string> warm_files_;
    audio::PcmRef warm_clip_;
    audio::PcmFeedRef warm_;
    std::optional<bool> background_;
};

}
