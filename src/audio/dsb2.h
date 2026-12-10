// Digital Sound Board 2 (Star Wars Trilogy's music): a 68000 at 11 MHz that
// takes the same command bytes the PowerPC sends to the sound board (MIDI
// port 0xF0080000) and drives an MPEG audio decoder reading MPEG-1 Layer II
// streams from a 16 MB ROM. Here the 68000 runs its own program (epr-21384,
// Musashi, in its own context next to the sound board's) and the decoder is
// minimp3; the music comes out at 32 kHz and is resampled to 44.1 kHz.
//
// 68000 map: 0x000000 program ROM (128 KB), 0xC00001 command latch,
// 0xC00003 command status (bit 0 = valid), 0xE00003 decoder command FIFO,
// 0xE80001 decoder status, 0xF00000-0xF1FFFF RAM.
// Interrupts: level 1 = a command byte arrived, level 2 = 1 kHz timer.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <vector>

#include "sound_board.h"   // M68kBus

class Dsb2 final : public M68kBus {
public:
    bool init(std::vector<uint8_t> program, std::vector<uint8_t> mpeg);
    bool ready() const { return ready_; }
    // Decodes stream `track` of the board's table (program 0x8008: a pointer
    // per track to its start / end in the MPEG ROM; 0 = the Main Title) into a
    // 16-bit stereo WAV file, for the PC menu's music (ui/menu_music.h)
    static bool extract_track(const std::vector<uint8_t>& program, const std::vector<uint8_t>& mpeg, int track,
                              const char* wav_path);
    void command(uint8_t b) { fifo_.push_back(b); }
    // DOGFIGHT's opening: held, the music is silent and stands still; let
    // go, the track playing begins again from its start. Any thread
    void hold(bool on) { held_ = on; }
    // DOGFIGHT's music: stream `track` of the board's table, from its start
    // and looped whole, in place of what the board's program plays (-1: the
    // stream the game had begun, with its loop; -2: the program's commands
    // play again, as they were). Held, it begins when let go. Any thread
    void play(int track) { want_ = track; }
    // ... and its level, 0..1 (a fade: the steps between calls are smoothed). Any thread
    void level(float l) { level_ = l; }
    // Runs the board for `samples` output samples at 44.1 kHz and adds its
    // music to `stereo` (interleaved L, R; full scale = `scale` per int16 step)
    void run(int samples, float* stereo, int stride, float scale);

    // 68000 bus (the engine's sound board points Musashi here while it runs: g_m68k_bus)
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override { return uint16_t(read8(a) << 8 | read8(a + 1)); }
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override { write8(a, uint8_t(v >> 8)), write8(a + 1, uint8_t(v)); }

private:
    void decoder_byte(uint8_t b);
    void start(uint32_t from, uint32_t to);
    void restart();   // the stream [track_from_, track_to_) again from its start
    void take_track(int want);   // Dsb2::play, on the board's thread
    bool decode_frame();   // appends one MPEG frame to pcm_; false at the end

    std::vector<uint8_t> program_, mpeg_, ram_;
    std::vector<uint8_t> context_;   // the 68000's Musashi context while it is not running
    std::deque<uint8_t> fifo_;
    uint8_t latch_ = 0;
    bool ready_ = false;
    int64_t cycles_ = 0, next_timer_ = 0, frames_ = 0;

    // Decoder command parser
    int state_ = 0;
    uint32_t start_ = 0, end_ = 0;
    uint8_t volume_[2] = {0xFF, 0xFF};
    int mono_ = 0;   // 0 stereo, 1 left channel on both sides, 2 right

    // Playback: the current stream [pos_, stop_) and the loop to continue with
    bool playing_ = false, looping_ = false;
    std::atomic<bool> held_{false};
    bool was_held_ = false;
    uint32_t track_from_ = 0, track_to_ = 0;   // the stream the last play command began with
    uint32_t pos_ = 0, stop_ = 0, loop_start_ = 0, loop_end_ = 0;
    // Dsb2::play: the track asked for and the one playing (-2: the program's),
    // and what the program had playing before (to give back)
    std::atomic<int> want_{-2};
    int have_ = -2;
    struct Game { uint32_t from = 0, to = 0, loop_start = 0, loop_end = 0; bool looping = false, playing = false; } game_;
    std::atomic<float> level_{1.0f};
    float gain_ = 1.0f;
    void* decoder_ = nullptr;      // mp3dec_t
    std::vector<int16_t> pcm_;     // decoded stereo frames not played yet
    size_t pcm_read_ = 0;
    int hz_ = 32000;
    double phase_ = 0;             // position between pcm_ frames, for the resampling
};
