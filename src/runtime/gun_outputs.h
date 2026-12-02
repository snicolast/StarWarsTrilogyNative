// GUN OUTPUTS in this game: the player's shots, the shield and the start lamp
// read from the game (gun_outputs.cpp) for game_outputs.h's server, the
// recoil and rumble of the light guns' force-feedback programs (a Sinden
// aiming with MOUSE / LIGHT GUN: POINT). The server is polled from the game's
// frames and, while the game stands still behind a menu, from the window; a
// mutex keeps the two apart. As The Lost World's (its gun_outputs.h).
#pragma once
#include <cstdint>
#include <string>

constexpr int GUN_OUTPUTS_PORT = 8000;             // MAME's network outputs' port
constexpr const char* GUN_OUTPUTS_GAME = "swtrilgy";   // the ROM's name, as MAME's and Supermodel's

// The window's thread: the server opened on 127.0.0.1:port (false, and why in
// `error`, when it cannot be: the port taken), closed ("mame_stop" to its
// programs), how many programs it has (-1: closed)
bool gun_outputs_open(int port, std::string& error);
void gun_outputs_close();
int gun_outputs_clients();
// --outputs-log: every change written to `path` as "frame name = value" (tests)
bool gun_outputs_log(const char* path);
// While the game stands still (the menus): no recoil or rumble left on, and a
// program that connects now welcomed
void gun_outputs_held();
// At exit: "mame_stop" to the programs, the log closed
void gun_outputs_end();

// The game thread: every vblank
void gun_outputs_frame();
// The MIDI byte the game just sent to the sound board (the player's weapons' sounds: the shots)
void gun_outputs_midi(uint8_t v);
