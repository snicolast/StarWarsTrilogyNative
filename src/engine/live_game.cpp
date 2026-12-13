// Star Wars Trilogy running inside NicoEngine (live_game.h). The game's
// emulator (src/runtime and src/audio) is compiled as it is; this file
// stands where the game's own window does (src/runtime/app.cpp): it starts
// the boards the way that file does for the cabinet's own game. The few
// things the emulator asks of whoever hosts it are in live_host.cpp.
// Compiled by the engine only (docs/NICOENGINE.md), never by the game's build.
//
// What the game's window adds for the PC is left out: the menus, the saved
// settings, the records and achievements, the mission select of its own. The
// game is the cabinet's: a coin and START. It is played with the keyboard,
// the mouse or a gamepad, through the engine's lever module, which the
// engine runs (version 7 of its game API): the game gets where the lever is
// held, its trigger, its second trigger and its EVENT button, and tells the
// module how wide its view is and how far the lever takes its sight.
#include "live_game.h"

#include <windows.h>

#include <mmsystem.h>   // timeBeginPeriod

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "disk_writer.h"
#include "eeprom.h"
#include "game_scene.h"     // (its name, its id, its repository and program)
#include "inputs.h"
#include "model3_tables.h"  // (its frames: the engine's Model 3 adapter, compiled with the game)
#include "nico_game_api.h"
#include "options.h"
#include "ppc_rt.h"
#include "r3d_scene.h"
#include "r3d_screen.h"
#include "runtime.h"   // (and with it the board and the game's sound: the engine's kit, src/audio)

extern Options g_opt;   // live_host.cpp: the cabinet as its EEPROM says

namespace game {

namespace {

// (a build for where there is no ROM: the engine's CMakeLists.txt)
#ifdef NICO_LIVE_STANDIN
constexpr bool STANDIN = true;
#else
constexpr bool STANDIN = false;
#endif

// What the engine gives the game (its folders, a pad's rumble): from start to stop
const NicoHost* g_host = nullptr;
bool g_timer_set = false;
// The sound boards' gains, 0..10: 5 is the cabinet's own
int g_volume = 5, g_music = 5;
// The skies: 0 the cabinet's own, 1 drawn anew (the 2D skies' procedural
// clouds, and Hoth's open sky in the place of its dome), as the game's own
// program has them out of its ARCADE mode
int g_sky = 1;

// As the game's own load_rom, but a file that is missing is told to the caller
bool rom_file(const char* name, std::vector<uint8_t>& out) { return load_rom(name, out, false) && !out.empty(); }

// ---- The table's settings: the sound and the skies (the lever's and a pad's vibration are the engine's) ----
const char* const SKIES[] = {"Original", "Procedural"};
// A launch option for the editor. The running board owns g_debug_jump
// after startup, so changing the setting cannot interrupt play.
constexpr const char* STARTS[] = {
    "Cabinet", "Yavin 1", "Yavin 2", "Yavin 3 (trench)",
    "Hoth 1", "Hoth 2", "Hoth 3", "Endor 1", "Endor 2", "Endor 3",
    "Space stage 2 (1)", "Space stage 2 (2)", "Space stage 2 (3)", "Duel 1", "Duel 2"
};
constexpr int START_COUNT = sizeof(STARTS) / sizeof(STARTS[0]);
int start_at = 0;
constexpr size_t SETTINGS = 4;

// Same stage * 4 + phase as the standalone DEBUG menu. The duels have one phase.
constexpr int debug_choice(int index) {
    constexpr int jump[] = {-1, 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 16, 20};
    static_assert(sizeof(jump) / sizeof(jump[0]) == START_COUNT);
    return index >= 0 && index < START_COUNT ? jump[index] : -1;
}
static_assert(debug_choice(0) == -1 && debug_choice(3) == 2 && debug_choice(4) == 4 &&
              debug_choice(12) == 14 && debug_choice(13) == 16 && debug_choice(14) == 20);

int setting(size_t index, NicoSetting* out) {
    *out = NicoSetting{};
    out->hint = out->unit = "";
    if (index == 3) {
        out->id = "swt_phase", out->group = "Debug", out->label = "Start at", out->kind = NICO_SETTING_CHOICE;
        out->choices = STARTS, out->value = start_at, out->initial = 0, out->least = 0, out->most = START_COUNT - 1, out->step = 1;
        out->hint = "Choose before the first F5. Restart NicoEngine to change an active game. Cabinet restores normal startup.";
        return 1;
    }
    if (index == 2) {
        out->id = "sky", out->group = "Effects", out->label = "Sky", out->kind = NICO_SETTING_CHOICE;
        out->choices = SKIES, out->value = g_sky, out->initial = 1, out->least = 0, out->most = 1, out->step = 1;
        out->hint = "The skies drawn anew with soft clouds that drift, Hoth's too, or the cabinet's own";
        return 1;
    }
    if (index > 1) return 0;
    out->group = "Sound", out->kind = NICO_SETTING_LEVEL;
    out->initial = 5, out->least = 0, out->most = 10, out->step = 1;
    if (index == 0) {
        out->id = "volume", out->label = "Sound", out->value = g_volume;
        out->hint = "The lasers, the voices and the rest: 5 is as loud as the cabinet";
    } else {
        out->id = "music", out->label = "Music", out->value = g_music;
        out->hint = "The music board: 5 is as loud as the cabinet";
    }
    return 1;
}

int set(const char* id, int value) {
    if (!strcmp(id, "swt_phase")) {
        if (value < 0 || value >= START_COUNT) return 0;
        start_at = value;
        return 1;
    }
    if (!strcmp(id, "sky")) {
        if (value < 0 || value > 1) return 0;
        g_sky = value;
        return 1;
    }
    if (value < 0 || value > 10) return 0;
    if (!strcmp(id, "volume")) {
        g_volume = value;
        g_sound.set_volume(float(value));
        return 1;
    }
    if (!strcmp(id, "music")) {
        g_music = value;
        g_sound.set_music_gain(float(value));
        return 1;
    }
    return 0;
}

// ---- Life ----
// Loads the ROM files of the data folder, sets the boards up as the game's
// own program does for a cabinet (no menu of the PC edition, no records) and
// starts the game's thread. The cabinet's own memory is kept in the save folder
bool start_game(const std::string& data_dir, const std::string& save_dir, std::string& error) {
    if (STANDIN) {
        error = "this build has a stand-in where the game's recompiled program goes (NICO_LIVE_STANDIN): it can start no game";
        return false;
    }
    // The ROM, as the game's build left it in its data folder
    g_data_dir = data_dir;
    std::vector<uint8_t> program, samples, dsb_program, dsb_mpeg;
    if (!rom_file("crom.bin", g_crom)) {
        error = "No crom.bin in " + data_dir + ".\nIt is one of the files the game's build extracts from your own ROM (build.bat, or the launcher).";
        return false;
    }
    rom_file("banked_crom.bin", g_banked);
    rom_file("vrom.bin", g_vrom);
    rom_file("drive_program.bin", g_drive_rom);
    rom_file("sound_program.bin", program);
    rom_file("sound_samples.bin", samples);
    rom_file("dsb_program.bin", dsb_program);
    rom_file("dsb_mpeg.bin", dsb_mpeg);
    if (g_drive_rom.empty()) {
        error = "The ROM in " + data_dir + " has no drive_program.bin (epr-21119, the lever's force feedback board).\n"
                "Without it the game stops at FAILED FEEDBACK LEVER INITIALIZE: build the game again from a complete swtrilgy.zip.";
        return false;
    }
    printf("ROM: %s\n", data_dir.c_str());

    // The sound board and the music board, with the game's own defaults (how loud: as set)
    g_sound.init(std::move(program), std::move(samples), &g_audio);
    if (g_sound.init_dsb(std::move(dsb_program), std::move(dsb_mpeg))) printf("[sound] music board ready\n");
    else printf("[sound] no music board (dsb_program / dsb_mpeg missing)\n");
    g_sound.set_volume(float(g_volume));
    g_sound.set_music_gain(float(g_music));
    Scsp::set_cubic(g_opt.cubic_samples);
    g_sound.set_rear_boost(g_opt.rear_boost);
    g_audio.set_speakers(AudioStream::Speakers(g_opt.speakers));

    board_setup();   // the engine's Model 3 board, with this game's part of it (runtime.cpp)
    // The cabinet's memory (operator settings, rankings): one of the engine's
    // own, so the game's own program keeps the one it has
    CreateDirectoryA(save_dir.c_str(), nullptr);
    g_eeprom.load(save_dir + "/eeprom.bin", false);

    timeBeginPeriod(1);
    g_timer_set = true;
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_start_time);
    g_realtime = true;
    g_audio.start();
    // The cabinet's game from its SEGA logo: nothing held, its attract as it
    // is, the power-on screens gone through unseen and silent
    g_hold = false;
    g_skip_attract = false;
    // The sight as big as the cabinet draws it: the game's own window draws
    // it smaller, and the emulator then takes the lever that much farther
    g_sight_scale = 1.0f;
    g_debug_jump = debug_choice(start_at);
    set_unseen(g_debug_jump >= 0 || !g_opt.show_boot);   // (and the sound's DSP off, muted, while unseen)
    // The game's code uses the original CPU's stack as memory and nests many
    // calls: it runs on a thread with 512 MB of stack, as in the game
    HANDLE thread = CreateThread(nullptr, 512u << 20, game_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!thread) {
        error = "the game's thread could not be started";
        g_audio.stop();
        return false;
    }
    CloseHandle(thread);
    return true;
}

int start(const NicoHost* host, char* error, size_t error_size) {
    std::string why;
    if (!host || !start_game(host->data_dir ? host->data_dir : "", host->save_dir ? host->save_dir : "", why)) {
        if (error && error_size) snprintf(error, error_size, "%s", host ? why.c_str() : "no host");
        return 0;
    }
    g_host = host;
    return 1;
}

void hold(int on) { g_hold = on != 0; }

// false while there is nothing to show yet: the game goes through its
// power-on screens unseen, at full speed, up to the SEGA logo
int shown() { return !g_boot_skip; }

// The game's thread parked, the sound stopped, the cabinet's memory written
void stop() {
    // (the game's thread cannot be unwound: it parks itself at its next frame)
    g_quit = true;
    for (int i = 0; i < 100 && !g_parked; i++) Sleep(10);
    g_host = nullptr;
    g_audio.stop();
    disk_flush();   // the cabinet's memory, if the game wrote to it
    if (g_timer_set) timeEndPeriod(1);
    g_timer_set = false;
}

// ---- Controls ----
// The lever's buttons, as the game names them to the engine's lever module
enum { TRIGGER, SECOND, EVENT, BUTTONS };
const char* const BUTTON_NAMES[BUTTONS] = {"Trigger", "Second trigger", "EVENT button"};

// The cabinet's controls, as the engine's lever module gives them (the
// engine's modules/lever.h has what does what), and what the lever feels
// back: the game's force feedback goes to the pad that flies as vibration,
// as in the game's own window (each press of the trigger and of the second
// trigger is the module's own jolt)
void controls(const NicoControls* now) {
    // arcade_entry_frame supplies the coin, START and trigger during a jump.
    if (g_debug_jump >= 0) return;
    Inputs& in = g_inputs;
    PlayerInputs& p = in.p[0];
    for (int i = 0; i < 2; i++) in.p[i].coin = now->cabinet.coin[i] != 0, in.p[i].start = now->cabinet.start[i] != 0;
    in.test = now->cabinet.test != 0, in.service = now->cabinet.service != 0;
    const uint32_t b = now->lever_buttons;
    p.trigger = (b >> TRIGGER) & 1, p.offscreen = (b >> SECOND) & 1, p.event = (b >> EVENT) & 1;
    if (!now->keys_held) return;   // (behind another window, or held: the lever stays where the game has it)
    // (the game's own: it knows which way up the lever is in a duel)
    set_player_aim(0, std::clamp(0.5f + 0.5f * now->lever[0], 0.0f, 1.0f), std::clamp(0.5f + 0.5f * now->lever[1], 0.0f, 1.0f));
    if (now->lever_coin) press_coin();
    if (now->lever_start) press_start();
    join_update();   // (a pad's coin and START stay down for a moment)
    const float shake = std::min(1.0f, g_ffb_shake.exchange(0.0f) * 2.5f);
    if (shake > 0.08f && g_host && g_host->rumble) g_host->rumble(g_host->self, 0, shake, 0.6f * shake, 0.06f);
}

// What the lever module needs: how much the game widened its view (the
// mouse's sight reaches its sides), the lever's whole travel taking the
// game's sight over 1 / 1.2 of it (the game's own app_input.cpp), its screen
// of 496 by 384, and its buttons
void lever_needs(NicoLeverNeeds* out) {
    out->wide = std::max(1.0f, g_wide_applied.load());
    out->travel = 1.2f;
    out->aspect = 496.0f / 384.0f;
    out->button_count = BUTTONS;
    for (int i = 0; i < BUTTONS; i++) out->button[i] = BUTTON_NAMES[i];
}

size_t setting_count() { return SETTINGS; }

const NicoGameInfo INFO = {NICO_GAME_API_VERSION, NAME, ID, REPO, EXE, "model3"};

const NicoGame TABLE = {
    &INFO,
    start, hold, shown, stop,
    NICO_MODULE_LEVER, controls, nullptr,   // (no light guns)
    nullptr,                      // (no line of its own: the lever's say it all)
    setting_count, setting, set,
    nullptr, nullptr, nullptr,    // (no switches)
    nullptr,                      // (no art packs read by the game)
    nullptr, nullptr,             // (no weather)
    nullptr, 0,                   // (no light guns' force feedback)
    model3_new_source, model3_new_live_frames,   // its frames: its snapshots', and the game running's
    // the renderer's extras on where a player never said (game_scene.h), with
    // the night sky behind dark worlds and the sun's shafts, as the game's own
    // program starts them (out of its ARCADE mode)
    EXTRAS ? int(NICO_EXTRAS_ALL | NICO_EXTRAS_NIGHT_SKY | NICO_EXTRAS_SHAFTS) : 0,
    lever_needs,
    NICO_TOUCH_NIGHT_LIGHTS | NICO_TOUCH_DARK_AHEAD |   // the Death Star's night side, the trench's dark (game_scene.h),
        NICO_TOUCH_SPACE_BACKDROP | NICO_TOUCH_SPACE_LOOK |   // space: its star field drawn anew, the films' look,
        NICO_TOUCH_EXPLOSIONS |                               // its explosions drawn anew (live_before_build),
        NICO_TOUCH_GLOW_LIGHT | NICO_TOUCH_GLOSSY_BLACK | NICO_TOUCH_SAND |   // the duels: the sabres' light, Vader, the sand,
        NICO_TOUCH_FILL_GAPS |                                // the cracks between the scenery's pieces filled,
        NICO_TOUCH_RELIEF,                                    // the textures read as relief near the camera
};

}   // namespace

// ---- The board's moments (live_game.h) ----

// As the game's own window before it builds a frame: the game is told how
// wide the picture is (it widens what it keeps of the scene, and the lever
// takes the sight to the sides of it), the builder how much the game widened
// its view by, and what the game is at
void live_before_build(R3DSceneBuilder& b, float wide, nico::Lighting) {
    g_wide_view = wide;
    b.set_fov_widened(g_wide_applied);
    b.set_view_wide(std::max(1.0f, wide));
    r3d_set_swt_duel(g_swt_duel);
    r3d_set_swt_stage(g_swt_top_state);
    // (and to what takes its HUD out to the sides: hud_sides.h)
    HudSides& hud = hud_sides();
    hud.game_stage = g_swt_top_state.load(), hud.game_duel = g_swt_duel.load(), hud.game_results = g_swt_phase_results.load();
    // The explosions drawn anew while the player has them on (the engine's
    // Explosions, API 10): the builder swaps the game's sprites for particles
    // the engine draws (game_scene.h, traits), as the game's own window does
    const bool asks = g_host && g_host->api_version >= 10 && g_host->touches_on;
    r3d_set_swt_explosions(asks && (g_host->touches_on(g_host->self) & NICO_TOUCH_EXPLOSIONS) != 0);
    // Hoth's sky dome left out while the skies are drawn anew: the engine
    // draws its open sky there (game_scene.h, open_sky)
    b.set_procedural_sky(g_sky != 0);
}
void live_after_build(const R3DScene&) {}
bool live_skies() { return g_sky != 0; }
std::vector<nico::WorldObject> live_objects() { return {}; }
std::string live_report(const std::vector<uint32_t>&) { return {}; }

}   // namespace game

// The one name the game gives the engine (the engine's api/nico_game_api.h)
extern "C" const NicoGame* nico_game_entry(void) { return &game::TABLE; }
