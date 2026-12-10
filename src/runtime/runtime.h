// What the window side (app.cpp) uses of the game running: the engine's
// Model 3 board kit (NicoEngine's model3/board/board.h: memory, devices, the
// game thread) with this game's own part of the board (runtime.cpp: its
// BoardGame), and the state the two threads share. The names below are the
// ones the game always had, now the board's own where the board keeps it.
#pragma once
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "board.h"
#include "eeprom.h"
#include "inputs.h"
#include "audio_out.h"
#include "../audio/cabinet_sound.h"
#include "../video/r3d_state.h"

// ROMs, loaded by main() from g_data_dir (the board's: board_roms())
inline std::vector<uint8_t>& g_crom = model3::board_roms().crom;
inline std::vector<uint8_t>& g_banked = model3::board_roms().banked;
inline std::vector<uint8_t>& g_vrom = model3::board_roms().vrom;
extern std::vector<uint8_t> g_drive_rom;   // force feedback board program (epr-21119), optional

extern std::string g_data_dir;
bool load_rom(const std::string& name, std::vector<uint8_t>& out, bool required);
// What the game last wrote to a board's register (the I/O board's output port: GUN OUTPUTS' lamp)
inline uint8_t io_written(uint32_t a) { return model3::board_written(a); }

// Run limits and tracing (--frames, --diff, --trace)
extern int g_frame_limit;          // with --headless, 600 by default
extern bool g_collect_stats;       // keep the texture stream for report()'s dumps
extern std::map<uint32_t, uint64_t> g_trace_hits;   // function -> hit count
extern uint32_t g_diff_fn;
extern uint64_t g_diff_frame;

// Devices shared with the window thread
inline Eeprom93C46& g_eeprom = model3::board_eeprom();
extern CabinetSound g_sound;
extern AudioOut g_audio;
extern AutoInput g_auto;

// Sets up the board (its RAM and devices cleared, the ROMs loaded above)
// with this game's part of it. Before the game thread starts
void board_setup();
// The game thread: runs the recompiled program on a 512 MB native stack
DWORD WINAPI game_thread(LPVOID);
double qpc_seconds();              // seconds from a fixed origin (QueryPerformanceCounter, as the board's)
void frame_log(const char* fmt, ...);   // SWT_FRAMELOG (app.cpp); does nothing without it
extern LARGE_INTEGER g_qpf, g_start_time;
inline std::atomic<bool>& g_realtime = model3::board_shared().realtime;   // pace the game to real time (off with SWT_FAST)
extern std::atomic<bool> g_boot_skip;   // the power-on screens run through with nothing on screen
// The game runs on unseen and unheard, at full speed (its boot, or on to the
// mission select), or back in view and fading in
void set_unseen(bool unseen);
extern std::atomic<int> g_debug_jump;     // DEBUG: stage * 4 + phase to go on to from the mission select (-1: none)
extern std::atomic<int> g_arcade_entry;   // PLAY: the game runs through to the mission select with nothing on screen
// The menu stands in for the attract: when set (app.cpp, with the menu on),
// a game that ends goes on to the mission select unseen instead of into the
// attract, and g_game_over_menu asks app.cpp to open the main menu
extern std::atomic<bool> g_skip_attract, g_game_over_menu;
// The game is in its attract (title, rankings, demo, INSERT COIN): app.cpp
// shows the author's credit over it
extern std::atomic<bool> g_in_attract;
// Widescreen: how much wider than 4:3 the 3D view is (set by the window,
// 1 = 4:3) and the factor the game's horizontal field of view was last
// widened by (the scene builder takes it back out of the projection)
extern std::atomic<float> g_wide_view, g_wide_applied;
inline std::atomic<bool>& g_hold = model3::board_shared().hold;   // menus: the game stands still while set
// Shutdown handshake: ask, then wait for the park
inline std::atomic<bool>& g_quit = model3::board_shared().quit;
inline std::atomic<bool>& g_parked = model3::board_shared().parked;
// CPU time of the game thread, read once a second (and taken back to 0)
inline std::atomic<uint64_t>& g_game_busy_us = model3::board_shared().busy_us;
inline std::atomic<uint64_t>& g_game_frames = model3::board_shared().busy_frames;

// What the game drew: the last closed 3D frame and the 2D layer memory of the
// frame on screen, each behind its mutex (the board's)
inline std::mutex& g_r3d_mutex = model3::board_shared().r3d_mutex;
inline std::shared_ptr<const R3DFrameState>& g_r3d_latest = model3::board_shared().r3d_latest;
inline std::condition_variable& g_r3d_cv = model3::board_shared().r3d_cv;   // notified when g_r3d_latest changes
inline R3DTextureRam& g_texture_ram = model3::board_shared().texture_ram;
inline std::mutex& g_video_mutex = model3::board_shared().video_mutex;
inline std::vector<uint8_t>& g_video_vram = model3::board_shared().video_vram;
inline uint64_t& g_video_frame = model3::board_shared().video_frame;
