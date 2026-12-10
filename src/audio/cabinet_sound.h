// The cabinet's sound: the engine's Model 3 sound board (NicoEngine's
// model3/sound/sound_board.h: its 68000 and two SCSPs) with what this game
// adds to it. The music board (DSB2, dsb2.h) hears the same MIDI port and
// plays over the front pair; the explosions are mixed louder and placed
// (explosion_sound.h); the loud effects that also go to the reverb are
// raised; and DOGFIGHT's engines (engine_sound.h) and its quiet loops.
#pragma once
#include <cstdint>
#include <vector>

#include "dsb2.h"
#include "sound_board.h"

class CabinetSound : public SoundBoard {
public:
    bool init(std::vector<uint8_t> program, std::vector<uint8_t> samples, AudioOut* out);
    void midi_write(uint8_t b) {
        midi_bytes_++;
        SoundBoard::midi_write(b);
        if (dsb_.ready()) dsb_.command(b);   // the DSB2 listens to the same port
    }
    // The music board, optional: call after init()
    bool init_dsb(std::vector<uint8_t> program, std::vector<uint8_t> mpeg) {
        return dsb_.init(std::move(program), std::move(mpeg));
    }
    // Runs the board for one PowerPC frame (keeps 44.1 kHz in sync)
    void run_frame(double frame_hz);
    // Frame log: SCSP and DSB2 time of the last frame, MIDI bytes since the last call
    void frame_times(double& scsp, double& dsb, uint32_t& midi) {
        scsp = last_scsp_ms_, dsb = last_dsb_ms_, midi = midi_bytes_, midi_bytes_ = 0;
    }
    void hold_music(bool on) { dsb_.hold(on); }        // Dsb2::hold
    void play_music(int track) { dsb_.play(track); }   // Dsb2::play
    void music_level(float l) { dsb_.level(l); }       // Dsb2::level
    void quiet_loops(bool on) { Scsp::quiet_loops(on); }   // Scsp::quiet_loops
    void set_music_gain(float g) { music_gain_ = g; }   // like set_volume: 0..10, 5 = as on the cabinet

private:
    Dsb2 dsb_;
    bool ready_ = false;
    double last_scsp_ms_ = 0, last_dsb_ms_ = 0;   // the last run_frame (frame log)
    double dsb_ms_ = 0;
    uint32_t midi_bytes_ = 0;
    float music_gain_ = 5.0f;   // the MPEG music against the SCSP mix
};
