// What Star Wars Trilogy's emulator asks of whoever hosts it: the game's own
// window has these (src/runtime/app.cpp, and the file of its records,
// stats.cpp); inside NicoEngine they are stood in for here. Compiled by the
// engine only (docs/NICOENGINE.md).
//
// Apart from live_game.cpp, which starts the game and gives it its controls:
// a test of the engine's runs the emulator's own code with a game of its own
// in that file's place (its tests/live_test.cpp).
#include "env_switches.h"
#include "inputs.h"
#include "options.h"
#include "ppc_rt.h"
#include "runtime.h"
#include "stats.h"

Options g_opt;   // the cabinet as its EEPROM says: nothing held to a value

void frame_log(const char*, ...) {}   // (the game's frame log: a debugging aid of its window)

// Records and achievements belong to the game's own program and its save
// folder: a game run here counts nothing. But what the game is at is read
// every vblank, as the game's own stats_frame does on every run (since its
// PR 136): a lightsaber duel turns the lever round, and the scene builder
// knows the stage (live_game.cpp gives both to it before each frame)
void stats_frame() {
    static const bool duel_original = swt_env_on("SWT_DUEL_ORIGINAL");
    const bool playing = swt_playing();
    const uint32_t top = rd32(0x2210E8);   // stage pairs 2/3 .. 12/13 (init, run)
    g_swt_duel = playing && top >= 10 && top <= 13 && !duel_original;
    g_swt_top_state = playing ? int(top) : -1;
}
void stats_game_cheated() {}
void stats_enter(Ctx&, uint32_t) {}

// The OGS-TS telemetry (its runtime/telemetry.cpp) and GUN OUTPUTS, the
// light guns' recoil (runtime/gun_outputs.cpp), are turned on in the game's
// own window, which opens their sockets: a game run here sends neither. The
// game calls these every vblank, and at each sound command, all the same
void telemetry_frame(bool) {}
void gun_outputs_frame() {}
void gun_outputs_midi(uint8_t) {}

// A game being played, as the game's own records tell it (its
// src/runtime/stats.cpp): the mode byte at 6..9 and the main loop at the
// game. The emulator asks while it widens the game's view
bool swt_playing() {
    const int mode = rd8(0x1BC85B);
    return mode >= 6 && mode <= 9 && rd32(0x2210FC) == 3;
}
