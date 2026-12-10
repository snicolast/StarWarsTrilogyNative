#include "explosion_sound.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <mutex>

#include "scsp.h"

namespace {
using Clock = std::chrono::steady_clock;
constexpr auto MAX_AGE = std::chrono::milliseconds(300);

struct Event {
    float pan;
    Clock::time_point t;
};
std::atomic<bool> g_on{false};
std::mutex g_mutex;
std::deque<Event> g_events;
std::atomic<int64_t> g_loud_until{0};   // steady clock, ms (0: none asked for)
int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

void drop_old(Clock::time_point now) {
    while (!g_events.empty() && now - g_events.front().t > MAX_AGE) g_events.pop_front();
}
}  // namespace

void explosion_sound_enable(bool on) {
    if (g_on.exchange(on) && !on) {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_events.clear();
    }
}

bool explosion_sound_enabled() { return g_on.load(std::memory_order_relaxed); }

void explosion_sound_event(float pan) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Clock::time_point now = Clock::now();
    drop_old(now);
    if (g_events.size() < 16) g_events.push_back({pan, now});
}

bool explosion_sound_take(float& pan) {
    std::lock_guard<std::mutex> lock(g_mutex);
    drop_old(Clock::now());
    if (g_events.empty()) return false;
    pan = g_events.front().pan;
    g_events.pop_front();
    return true;
}

void explosion_sound_loud() { g_loud_until = now_ms() + 300; }
bool explosion_sound_take_loud() { return g_loud_until.exchange(0) > now_ms(); }

bool explosion_sound_is_sample(const uint8_t* ram, uint32_t mask, uint32_t base) {
    // FNV-1a of the first 256 bytes: the three
    // explosions of Yavin (1.5, 2 and 3 s), and nothing else in a stage
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < 256; i++) h = (h ^ ram[(base + i) & mask]) * 16777619u;
    return h == 0xE6E8F1F0u || h == 0xCDB04F4Fu || h == 0x0880F73Bu;
}

// ---- The voices (ScspVoices): per chip and slot ----
namespace {
struct ExplosionSlot {
    bool on = false;      // playing one of the explosion sounds
    bool placed = false;  // pan known (or given up on: the game's own)
    int age = 0;          // frames since key-on
    float pan = 0;        // -1 left .. 1 right
    float low = 0;        // one-pole low-pass state, for the low boost
    bool loud = false;    // DOGFIGHT's kill: as a near one, and louder still
};
ExplosionSlot g_expl[2][32];
// +12 dB on the direct level, and half the TL (the game's distance
// attenuation, up to 17.6 dB) so far ones are still heard over the gunfire
constexpr int kExplosionDisdl = 2;
// Low shelf: +6 dB below about 150 Hz
constexpr float kExplosionLowK = 0.0211f, kExplosionLowGain = 1.0f;
constexpr int kExplosionPlaceFrames = 18;   // ~0.3 s for the renderer to report it

struct ExplosionVoices final : ScspVoices {
    bool key_on(int chip, int slot, const uint8_t* ram, uint32_t ram_mask, uint32_t base) override {
        ExplosionSlot& ex = g_expl[chip][slot];
        ex = ExplosionSlot{};
        ex.on = explosion_sound_enabled() && explosion_sound_is_sample(ram, ram_mask, base);
        ex.loud = ex.on && explosion_sound_take_loud();
        return ex.on;
    }
    void mix(int chip, int slot, int32_t sample, int tl, int dipan, int disdl, int32_t& l, int32_t& r) override {
        ExplosionSlot& ex = g_expl[chip][slot];
        ex.low += kExplosionLowK * (float(sample) - ex.low);
        float x = float(sample) + kExplosionLowGain * ex.low;
        int etl = tl / 2, edl = std::min(disdl + kExplosionDisdl, 7);
        if (ex.loud) etl = std::min(etl, 4), edl = std::min(edl + 1, 7);   // (TL 8 is the game's nearest)
        float gl, gr;
        if (ex.placed && ex.pan <= 1) {
            float g = Scsp::level(etl, 0, edl, false);
            gl = g * std::sqrt(1.0f - ex.pan);
            gr = g * std::sqrt(1.0f + ex.pan);
        } else {
            gl = Scsp::level(etl, dipan, edl, false);
            gr = Scsp::level(etl, dipan, edl, true);
        }
        l += int32_t(x * gl);
        r += int32_t(x * gr);
    }
};
ExplosionVoices g_voices;
}  // namespace

ScspVoices* explosion_sound_voices() { return &g_voices; }

void explosion_sound_frame() {
    for (;;) {   // the oldest unplaced explosion takes the oldest report
        ExplosionSlot* best = nullptr;
        for (auto& chip : g_expl)
            for (ExplosionSlot& e : chip)
                if (e.on && !e.placed && (!best || e.age > best->age)) best = &e;
        if (!best) break;
        float pan;
        if (!explosion_sound_take(pan)) break;
        best->pan = pan;
        best->placed = true;
    }
    for (auto& chip : g_expl)
        for (ExplosionSlot& e : chip)
            if (e.on && !e.placed && ++e.age > kExplosionPlaceFrames) e.placed = true, e.pan = 2;   // 2: the game's pan
}
