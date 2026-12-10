#include "cabinet_sound.h"

#include <chrono>

#include "audio_stream.h"
#include "engine_sound.h"
#include "explosion_sound.h"

namespace {
// +12 dB (4.12) on the direct output of the game's big effects: the slots
// it plays loud (DISDL >= 4) and also sends to the reverb. The T-Rex roars
// are played that way, while the gunfire (loud too, but with no reverb
// send) plays over them all through a fight and covered them
constexpr int kEffectBoost = 16306;
}  // namespace

bool CabinetSound::init(std::vector<uint8_t> program, std::vector<uint8_t> samples, AudioOut* out) {
    Scsp::set_voices(explosion_sound_voices());   // EXPLOSIONS: ENHANCED
    Scsp::set_effect_boost(kEffectBoost);
    mix_over = [this](float* buffer, int samples, float gain) {
        auto t_dsb = std::chrono::steady_clock::now();
        // The DSB2's music, on the front pair (it gets the same commands)
        if (dsb_.ready()) dsb_.run(samples, buffer, AudioStream::kInChannels, music_gain_ / 32768.0f);
        // DOGFIGHT: the player's engines (silent, and no work, outside it)
        engine_sound_mix(buffer, samples, AudioStream::kInChannels, gain * 0.08f);
        dsb_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_dsb).count();
    };
    ready_ = SoundBoard::init(std::move(program), std::move(samples), out);
    return ready_;
}

void CabinetSound::run_frame(double frame_hz) {
    if (!ready_) return;
    explosion_sound_frame();   // EXPLOSIONS: ENHANCED: where on the screen the new ones are
    auto t_scsp = std::chrono::steady_clock::now();
    dsb_ms_ = 0;
    SoundBoard::run_frame(frame_hz);
    last_dsb_ms_ = dsb_ms_;
    last_scsp_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_scsp).count() - dsb_ms_;
}
