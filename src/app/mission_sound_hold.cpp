#include <cstdlib>

#include "omc/app/match_leave.hpp"
#include "omc/app/melee_audio.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/audio/mixer.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/script_sounds.hpp"

namespace omc::app {

void MissionMatch::hear(int script_player) {
    show_alerts(script_player);
    follow_voice();
    follow_sounds(script_player);
    static const bool music_old = [] {
        const char* e = std::getenv("OMC_MISSION_MUSIC_OLD");
        return e && *e && *e != '0';
    }();
    if (music_old) return;
    if (const campaign::ScriptSounds* heard = ms_->heard_sounds(); heard && game_->audio()) {
        std::map<std::string, float> levels;
        for (const auto& [name, all] : heard->channels()) {
            const campaign::SoundChannel now = all.of(script_player);
            levels[name] = now.muted ? 0.0f : float(now.volume.to.to_double());
        }
        game_->audio()->set_script_levels(levels, MeleeAudio::kMixFadeMs);
    }
    const auto& piece = ms_->music();
    if (piece.seq != music_seq_ && game_->set_script_music({piece.soundtrack, piece.paused, piece.fade, piece.cue, piece.plays, false, piece.continuous > 0})) music_seq_ = piece.seq;
    const campaign::Ambience& bed = ms_->ambience();
    if (bed.seq != ambience_seq_ && game_->set_script_music({bed.soundtrack, bed.paused, bed.fade, bed.cue, bed.plays, true, bed.continuous > 0})) ambience_seq_ = bed.seq;
}

void MissionMatch::drop_held_voice() {
    if (!voice_held_ || !game_->audio()) return;
    voice_held_ = false;
    game_->audio()->with_mixer([this](audio::Mixer& m) { m.release(voice_); });
}

void MissionMatch::hold_sounds(bool hold) {
    if (hold == sounds_held_ || menu_time_old()) return;
    sounds_held_ = hold;
    const int human = game_->human_player();
    if (const campaign::ScriptSounds* heard = ms_->heard_sounds()) {
        const campaign::MissionScript* ms = ms_.get();
        game_->play_script_sounds(*heard, ms_->script_player(human >= 0 ? human : 0),
                                  [ms](const std::string& sound, int variation) { return ms->voice_readers(sound, variation); }, !hold);
    }
    if (!game_->audio() || voice_ < 0) return;
    game_->audio()->with_mixer([this, hold](audio::Mixer& m) {
        if (hold) {
            voice_held_ = m.is_active(voice_);
            if (!voice_held_) return;
            m.keep(voice_);
            m.stop(voice_);
        } else if (voice_held_) {
            voice_held_ = false;
            m.start(voice_);
            m.release(voice_);
        }
    });
}

}
