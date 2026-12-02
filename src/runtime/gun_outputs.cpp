// GUN OUTPUTS in this game (gun_outputs.h): game_outputs.h's outputs from the game
#include "gun_outputs.h"

#include <atomic>
#include <cstdint>
#include <mutex>

#include "game_flow.h"   // g_frame
#include "game_outputs.h"
#include "inputs.h"    // g_inputs
#include "ppc_rt.h"
#include "runtime.h"     // io_written
#include "stats.h"       // swt_playing

namespace {

// The player's block (stats.cpp): its shield (signed 16 bits)
constexpr uint32_t P_SHIELD = 0x221544 + 0x56;
// The top state (game_flow.cpp): odd from 3 to 13 while a stage plays, 0-2 and
// over 13 the mission select and the game over
constexpr uint32_t TOP_STATE = 0x2210E8;
// The output port of the cabinet's I/O board (as the inputs, 0xF0040000 +
// register): what the game last wrote to it
constexpr uint32_t OUTPUT_PORT = 0xF0040014;
constexpr uint8_t LAMP_START = 0x04;   // START's lamp (as The Lost World's player 1)

std::mutex g_mutex;
gun_outputs::Live g_live;
int g_shots = 0;   // the player's shots so far (only goes up), from the sound commands (gun_outputs_midi)
// The last frame the player's trigger was down (gun_outputs_frame), for the
// shots' sound commands (gun_outputs_midi)
std::atomic<uint64_t> g_trigger_frame{0};
std::atomic<bool> g_trigger_seen{false};

// The player at this frame (one player: player 2 stays 0)
gun_outputs::Game read_game() {
    gun_outputs::Game g;
    const uint32_t state = rd32(TOP_STATE);
    const bool playing = swt_playing() && (state & 1) && state >= 3 && state <= 13;   // not the mission select
    g.status[0] = playing ? 1 : 0;
    const int shield = int16_t(rd16(P_SHIELD));
    g.lives[0] = shield > 0 ? shield : 0;
    g.shots[0] = g_shots;
    g.lamp[0] = (io_written(OUTPUT_PORT) & LAMP_START) != 0;
    return g;
}

}  // namespace

bool gun_outputs_open(int port, std::string& error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_live.server.is_open() || g_live.server.open(port, GUN_OUTPUTS_GAME, error);
}

void gun_outputs_close() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_live.server.close();
}

int gun_outputs_clients() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_live.server.is_open() ? g_live.server.clients() : -1;
}

bool gun_outputs_log(const char* path) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_live.log) fclose(g_live.log);
    g_live.log = fopen(path, "w");
    return g_live.log != nullptr;
}

void gun_outputs_held() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_live.server.is_open()) g_live.quiet();
}

void gun_outputs_end() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_live.close();
}

void gun_outputs_frame() {
    if (g_inputs.p[0].trigger) g_trigger_frame = g_frame, g_trigger_seen = true;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_live.server.is_open() && !g_live.log) return;
    g_live.frame(read_game(), g_frame);
    if (g_live.log) fflush(g_live.log);
}

// The sound commands are MIDI messages of three bytes (status, two data bytes;
// a data byte with no status before it keeps the last one). Each of the
// player's weapons has its own, sent once a shot, two to four frames after the
// trigger, and again every 11 frames while it is held (on foot in Echo Base
// and Endor's second phase: once a press). Issues #155 and #158: every phase
// of every stage played with the trigger tapped and held:
//   A0 23 xx  the laser cannons in space (Yavin and the later space stage; xx
//             00 / 01: the pairs of cannons)
//   A0 30 13  the snowspeeder's cannons (Hoth, first phase)
//   A0 2B 04  the speeder bike's blasters (Endor, first phase)
//   A0 14 19  the blaster on foot (Echo Base, Endor's later phases)
// The blaster's sound is also the enemies' on foot (the same three bytes, with
// the trigger up), so a command counts as a shot only with the player's
// trigger down in the last few frames: the shot's sound came 2 to 4 frames
// after the press in every phase, so 6 frames after the trigger was last down
// leaves a margin. An enemy's shot while the player fires can still count. The
// duels' saber sends none of these. The mission select's trigger sends none
void gun_outputs_midi(uint8_t v) {
    static uint8_t status = 0, data[2];
    static int n = 0;
    if (v & 0x80) {
        status = v, n = 0;
        return;
    }
    data[n++] = v;
    if (n < 2) return;
    n = 0;
    if (status != 0xA0) return;
    const bool shot = data[0] == 0x23 || (data[0] == 0x30 && data[1] == 0x13) || (data[0] == 0x2B && data[1] == 0x04) ||
                      (data[0] == 0x14 && data[1] == 0x19);
    constexpr uint64_t TRIGGER_FRAMES = 6;
    const bool trigger = g_inputs.p[0].trigger || (g_trigger_seen && g_frame - g_trigger_frame <= TRIGGER_FRAMES);
    if (shot && trigger) g_shots++;
}
