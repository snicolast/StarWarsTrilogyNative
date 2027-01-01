// The window side: command line and settings, the Vulkan window, the
// presentation loop (2D composition, scene building, rendering, captures),
// and the menus. The emulator runs on its
// own thread in runtime.cpp; runtime.h is what this side uses of it.
// Also of this side: app_input.cpp (keyboard, mouse, gamepads, aiming),
// app_files.cpp (ROM loading, snapshots, captures) and settings_bridge.cpp
// (save/settings.ini <-> the command-line options), sharing app_internal.h
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <dwmapi.h>     // DwmGetCompositionTimingInfo
#include <mmsystem.h>   // timeBeginPeriod
#include <windowsx.h>   // GET_X_LPARAM

#include "crash_log.h"
#include "gamepad.h"
#include "gun_outputs.h"
#include "inputs.h"
#include "options.h"
#include "ppc_rt.h"
#include "rom_zip.h"
#include "runtime.h"
#include "stats.h"
#include "../audio/cabinet_sound.h"
#include "../ui/achievement_toast.h"
#include "../ui/frontend.h"
#include "../ui/menu_music.h"
#include "settings.h"   // NicoEngine's pad_style (its frame/): BUTTON PROMPTS
#include "../dogfight/dogfight.h"
#include "../video/native_images.h"
#include "../video/r3d_catalog.h"
#include "../video/r3d_explosions.h"
#include "../video/r3d_renderer.h"
#include "../video/r3d_scene.h"
#include "../video/r3d_screen.h"
#include "../video/r3d_state.h"
#include "../video/sky_pack.h"
#include "../video/tilegen.h"
#include "../video/ui_overlay.h"
#include "../video/vk_presenter.h"
#ifndef _WIN32
#include <unistd.h>   // execv (RESTART NOW)

#include "../platform/mac/platform_mac.h"
#endif
#include "app_2d.h"
#include "app_prep.h"
#include "board.h"          // (the engine's Model 3 board: its frames by the monitor's refreshes)
#include "monitor_sync.h"   // (and the engine's rule for when they go by them)
#include "app_internal.h"
#include "settings_bridge.h"
#include "env_switches.h"

Options g_opt;   // command line and menu settings (options.h)

// When the image being recorded will be on screen: with vsync the images go
// out once per refresh, evenly, while this thread wakes up for them at uneven
// moments (it waits for the GPU and the display, then builds the scene). The
// moment is the next vblank of the monitor, which Windows reports (DWM); if
// it does not, a clock that advances one refresh per image and follows the
// earliest wake-ups (never earlier than a vblank). Either way it moves on by
// whole refreshes, and starts again after a stall (a window drag, a slow frame).
struct DisplayClock {
    double at = 0, last = 0, period = 1.0 / 60;
    double tick() {
        double now = qpc_seconds();
        DWM_TIMING_INFO info{};
        info.cbSize = sizeof(info);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) && info.qpcRefreshPeriod > 0) {
            double f = double(g_qpf.QuadPart), vblank = double(info.qpcVBlank) / f;
            period = double(info.qpcRefreshPeriod) / f;
            double next = vblank + std::ceil((now - vblank) / period) * period;
            // One refresh per image unless one was really skipped
            at = at > 0 && next < at + 0.5 * period && next > at - 2 * period ? at + period : next;
            last = now;
            return at;
        }
        if (last > 0 && now - last < 0.1) period += 0.002 * (std::clamp(now - last, 1.0 / 500, 0.05) - period);
        last = now;
        if (at > 0 && std::abs(now - (at + period)) < 2 * period) {
            at += period;
            at += now < at ? now - at : 0.01 * (now - at);
        } else {
            at = now;
        }
        return at;
    }
};

// The refresh rate of the monitor the window is on, for SYNC TO MONITOR
// (asked once a second): what Windows gives its mode, a whole number, as
// DWM's period is the main monitor's. Elsewhere the period's own, which moves
// by a little and is kept until it is another one
static double window_monitor_hz(HWND hwnd, double period) {
    static double hz = 0, asked = 0;
#ifdef _WIN32
    const double now = qpc_seconds();
    if (hz > 0 && now - asked < 1) return hz;
    asked = now;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi) &&
        EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1)
        return hz = double(mode.dmDisplayFrequency);
#endif
    (void)hwnd, (void)asked;
    const double by_period = 1.0 / std::clamp(period, 1.0 / 1000, 1.0);
    if (!(std::abs(by_period - hz) < 0.01 * hz)) hz = by_period;
    return hz;
}

// Debugging aid: SWT_PACING=1 measures how evenly the interpolated motion
// runs. Every 5 s it prints, over the presents, the game time shown per
// present divided by the time between their moments on screen (1.00 =
// perfectly even; "dispersion" is its standard deviation) and the presents
// where the picture stood still or went back, and the same for the previous
// method (frames dated when the game finished them and placed at the moment
// the image is recorded, no delay for late frames)
static const bool g_pacing_log = swt_env_on("SWT_PACING");

// Debugging aid: SWT_FRAMELOG=path writes one line per present to that file
// (when the image was prepared, which game frames it shows, where the time
// went) and, with VK_KHR_present_wait, one per present when it reached the
// screen; the game thread adds one per game frame (runtime.cpp). Read with
// tools/frame_log.py
static FILE* g_frame_log = swt_env("SWT_FRAMELOG") ? fopen(swt_env("SWT_FRAMELOG"), "w") : nullptr;
static std::mutex g_frame_log_mutex;

void frame_log(const char* fmt, ...) {
    if (!g_frame_log) return;
    va_list args;
    va_start(args, fmt);
    std::lock_guard<std::mutex> lock(g_frame_log_mutex);
    vfprintf(g_frame_log, fmt, args);
    va_end(args);
}

static void pacing_sample(double now, double display, double shown, const R3DFrameState& built) {
    struct Method {
        double last_shown = 0, sum = 0, sum2 = 0;
        int n = 0, still = 0, back = 0;
        void add(double dt, double value) {
            if (last_shown != 0 && dt > 0) {
                double rate = (value - last_shown) / dt;
                if (std::abs(rate) < 4) {   // pauses and cuts are left out
                    sum += rate;
                    sum2 += rate * rate;
                    n++;
                    still += rate < 0.05;
                    back += rate < -0.05;
                }
            }
            last_shown = value;
        }
        void print(const char* name) {
            double mean = n ? sum / n : 0, dev = n ? std::sqrt(std::max(sum2 / n - mean * mean, 0.0)) : 0;
            printf("[pacing] %s: speed %.3f  dispersion %.3f  still %d  back %d  (%d presents)\n", name, mean, dev,
                   still, back, n);
            *this = Method{};
        }
    };
    static Method current, previous;
    static double last_display = 0, last_print = now, prev_flushed = 0, prev_time = 0;
    static double prev_period = 1 / 57.524, game_period = 1 / 57.524;
    static uint64_t prev_frame = 0;
    if (built.frame != prev_frame) {   // the previous method's frame period, from the finishing times
        if (prev_frame) {
            prev_period = std::clamp(built.flushed - prev_flushed, 1.0 / 240, 0.1);
            game_period = std::clamp(built.time - prev_time, 1.0 / 240, 0.1);
        }
        prev_frame = built.frame;
        prev_flushed = built.flushed;
        prev_time = built.time;
    }
    // Both shown as game time: the scenes themselves belong to their vblanks
    double t_old = std::clamp((now - built.flushed) / prev_period, 0.0, 1.0);
    double dt = display - last_display;
    current.add(dt, shown);
    previous.add(dt, built.time - game_period * (1 - t_old));
    last_display = display;
    if (now - last_print >= 5) {
        last_print = now;
        current.print("vblank  ");
        previous.print("previous");
        fflush(stdout);
    }
}

// The menu's options that apply at once (settings_bridge.h,
// live_options_from_settings), the same way at launch and on every change:
// to the sound boards and the output
static void apply_sound_options() {
    g_sound.set_volume(g_opt.volume);
    g_sound.set_music_gain(g_opt.music);
    Scsp::set_cubic(g_opt.cubic_samples);
    g_sound.set_rear_boost(g_opt.rear_boost);
    g_audio.set_speakers(AudioStream::Speakers(g_opt.speakers));
}

// ... and to the renderer
static void apply_video_options(R3DRenderer& renderer) {
    renderer.set_max_aspect(g_opt.max_aspect);
    renderer.set_supersample(g_opt.supersample);
    renderer.set_distance_haze(g_opt.haze);
    renderer.set_bloom(g_opt.bloom);
    renderer.set_picture(g_opt.saturation, g_opt.gamma);
    renderer.set_ambient_occlusion(g_opt.ao);
    renderer.set_sun(g_opt.sun);
    renderer.set_shadows(g_opt.shadows ? 1.0f : 0.0f);
    renderer.set_ray_tracing(g_opt.ray_tracing);
    r3d_set_swt_explosions(g_opt.explosions);
    renderer.set_hdr(g_opt.hdr);
    renderer.set_sharpen(g_opt.sharpen ? 0.5f : 0.0f);
}

// The controls the menu keeps outside Options
static void apply_control_settings(const FrontendSettings& s) {
    g_pointer_sight = s.pointer_sight;
    g_duel_invert = s.duel_invert;
    g_sight_scale = s.sight_size / 100.0f;
    g_pad_settings = {s.pad_speed, s.gyro, s.gyro_speed, s.vibration, s.aim_assist, s.pad_lever, s.pad_invert, s.trigger_rumble,
                      s.pad_dead, s.pad_response, s.joy_dead};
}

void open_pause(Frontend& frontend) {
    frontend.open(Frontend::Screen::Pause);
    g_menu_open = g_hold = true;
}

#ifdef _WIN32
// Saves, settings, achievements\ and out\ go to the current folder. A shortcut
// or a frontend can start the game from another one (its "Start in"): the game
// would make save\, out\ and achievements\ there and not see the player's own.
// So, unless the current folder is a game folder (a developer's run from the
// source tree, the tests), it goes to the folder of the program, as on Linux
// and Mac.
static void enter_game_folder() {
    if (GetFileAttributesW(L"res\\menu") != INVALID_FILE_ATTRIBUTES) return;
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    std::wstring dir(exe, n);
    dir.resize(dir.find_last_of(L"\\/") + 1);
    if (GetFileAttributesW((dir + L"res\\menu").c_str()) == INVALID_FILE_ATTRIBUTES) return;
    if (SetCurrentDirectoryW(dir.c_str())) printf("[files] started from another folder: using the game's own\n");
}

// The game is a windowed program (no console window of its own). Started from
// a terminal, its log goes to that terminal; redirected to a file or a pipe
// (the tests), it goes there as it always did
static void attach_parent_console() {
    auto valid = [](DWORD which) {
        HANDLE h = GetStdHandle(which);
        return h != nullptr && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN;
    };
    bool out_ok = valid(STD_OUTPUT_HANDLE), err_ok = valid(STD_ERROR_HANDLE);
    if (out_ok && err_ok) return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;   // double click: no console at all
    if (!out_ok) freopen("CONOUT$", "w", stdout);
    if (!err_ok) freopen("CONOUT$", "w", stderr);
}
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    attach_parent_console();
#endif
    setvbuf(stdout, nullptr, _IONBF, 0);   // keep logs even if the process dies
#ifdef _WIN32
    enter_game_folder();
#else
    mac_enter_game_folder();
#endif
    crash_log_install();
#ifdef __APPLE__
    // Both cost almost nothing on Apple's GPUs (--msaa and --aniso still win)
    g_opt.msaa = 8;
    g_opt.aniso = 16;
#endif
    // The menus (and the settings they save) are left out of test runs, so
    // those always start from the same defaults
    g_opt.menu = !options_disable_menu(argc, argv);
    FrontendSettings ini, other_ini;   // the experience to run, the other one (EXPERIENCE)
    if (g_opt.menu) {   // save/settings.ini, written by the options menu; command-line options win
        ini.load("save/settings.ini");
        // ARCADE ORIGINAL's own settings: its section, over the arcade's defaults
        FrontendSettings arcade_ini = ini.arcade_defaults();
        arcade_ini.load("save/settings.ini", "arcade");
        if (ini.experience == 1) {
            other_ini = ini;
            ini = arcade_ini;
            printf("[experience] ARCADE ORIGINAL\n");
        } else other_ini = arcade_ini;
        options_from_settings(g_opt, ini);
        apply_control_settings(ini);
    }
    int exit_code = 0;
    const bool menu_allowed = g_opt.menu;   // no test run (--no-menu itself is read just below)
    if (!parse_options(g_opt, argc, argv, exit_code)) return exit_code;
    if (!g_opt.menu) g_opt.arcade = false;   // (--no-menu: the game as a test run, PC EDITION's settings)
    // What the options set outside the struct: emulation globals and the gun
    g_data_dir = g_opt.data_dir;
    g_frame_limit = g_opt.frame_limit;
    for (const std::string& script : g_opt.auto_scripts) g_auto.parse(script);
    // --no-menu: the intro video still plays first, then straight to the game
    bool intro = menu_allowed && !g_opt.menu && !g_opt.headless && g_auto.events.empty() && g_opt.replay.empty();
    g_fixed_aim = g_opt.fixed_aim;
    if (g_opt.fixed_aim) {   // fixed raw gun ADC values (calibration tests)
        g_inputs.p[0].gun_x = g_opt.aim_x;
        g_inputs.p[0].gun_y = g_opt.aim_y;
    }
    if (!g_opt.diff.empty()) {   // FN@FRAME
        const std::string& d = g_opt.diff;
        g_diff_fn = strtoul(d.c_str(), nullptr, 16);
        size_t at = d.find('@');
        if (at != std::string::npos) g_diff_frame = strtoull(d.c_str() + at + 1, nullptr, 10);
        g_trace_hits[g_diff_fn] = 0;
        g_trace_bits[(g_diff_fn >> 5) & 511] |= uint8_t(1 << ((g_diff_fn >> 2) & 7));
    }
    for (const std::string& list : g_opt.traces) {   // comma-separated: --trace 10F650,10D564
        size_t p = 0;
        while (p < list.size()) {
            uint32_t fn = strtoul(list.c_str() + p, nullptr, 16);
            g_trace_hits[fn] = 0;
            g_trace_bits[(fn >> 5) & 511] |= uint8_t(1 << ((fn >> 2) & 7));
            p = list.find(',', p);
            if (p == std::string::npos) break;
            p++;
        }
    }
    if (g_opt.headless && g_frame_limit == INT32_MAX) {
        g_frame_limit = 600;
    }
    g_collect_stats = g_frame_limit != INT32_MAX;   // report() prints them when the run ends
    if (g_opt.headless) crash_log_quiet();
    printf("Star Wars Trilogy Native (%s)\n", g_opt.headless ? "no window" : "Vulkan window, 3D + 2D");
    {
        std::vector<uint8_t> program, samples, dsb_program, dsb_mpeg;
        if (!load_game_rom(program, samples, dsb_program, dsb_mpeg)) return 1;
        // The menus' music: the game's Main Title (stream 0 of the music
        // board), decoded once from the ROM into data/ (not distributed)
        if (g_opt.menu && !g_opt.headless && GetFileAttributesA("data/menu_music.wav") == INVALID_FILE_ATTRIBUTES)
            CreateDirectoryA("data", nullptr), Dsb2::extract_track(dsb_program, dsb_mpeg, 0, "data/menu_music.wav");
        if (!swt_env("SWT_NOSOUND")) {
            g_sound.init(std::move(program), std::move(samples), g_opt.headless ? nullptr : &g_audio);
            // The music board (DSB2): its own 68000 and the MPEG streams
            if (!swt_env("SWT_NOMUSIC") && g_sound.init_dsb(std::move(dsb_program), std::move(dsb_mpeg)))
                printf("[sound] music board ready\n");
            else
                printf("[sound] no music board (dsb_program / dsb_mpeg missing)\n");
        }
        if (!g_opt.wav_path.empty()) g_sound.dump_wav(g_opt.wav_path.c_str());
        apply_sound_options();
    }
    board_setup();   // the engine's Model 3 board, with this game's part of it (runtime.cpp)
    CreateDirectoryA("save", nullptr);
    CreateDirectoryA("out", nullptr);   // dumps, screenshots
    g_eeprom.load("save/eeprom.bin", false);
    // GUN OUTPUTS from the command line (the window opens it as the menu says otherwise)
    if (!g_opt.outputs_log.empty() && !gun_outputs_log(g_opt.outputs_log.c_str())) {
        fprintf(stderr, "Cannot write %s\n", g_opt.outputs_log.c_str());
        return 1;
    }
    if (g_opt.outputs_port > 0) {
        std::string why;
        if (!gun_outputs_open(g_opt.outputs_port, why)) {
            fprintf(stderr, "[outputs] %s\n", why.c_str());
            return 1;
        }
        printf("[outputs] MAME network outputs on 127.0.0.1:%d (game \"%s\")\n", g_opt.outputs_port, GUN_OUTPUTS_GAME);
    }
    if (g_opt.outputs_port > 0 || !g_opt.outputs_log.empty())
        atexit(gun_outputs_end);   // "mame_stop" also when --frames ends the run (the game thread exits)

    // The game code uses the original CPU's stack as memory and nests
    // many calls: run it on a thread with 512 MB of native stack.
    if (g_opt.headless) {
        HANDLE t = CreateThread(nullptr, 512u << 20, game_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        WaitForSingleObject(t, INFINITE);
        return 0;
    }

    // Window: the game runs on its own thread at real speed; this thread draws
    // the latest image at the monitor's refresh rate (vsync)
    VkPresenter presenter;
    // The window as wide as the 3D view, but within the screen and no wider
    // than 21:9 (32:9, 48:9 and AUTO are for full screen on very wide monitors)
    int window_w = int(SCREEN_H * 2 * std::clamp(g_opt.max_aspect, 4.0f / 3.0f, 2.4f));
    if (RECT work; SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0))
        window_w = std::max(SCREEN_W * 2, std::min(window_w, int(work.right - work.left) - 64));
    // (the pipelines the GPU's driver compiles, kept for the next run)
    presenter.set_pipeline_cache_file("save/pipeline_cache.bin");
    // The saved MODE and RESOLUTION already: the window opens black and as it
    // stays, not a window that goes full screen once the menu is ready
    const int launch_mode = g_opt.menu ? ini.display_mode : 0, launch_w = g_opt.menu ? ini.res_w : 0,
              launch_h = g_opt.menu ? ini.res_h : 0;
    if (!presenter.init("Star Wars Trilogy Native by snicolast", window_w, SCREEN_H * 2, g_opt.dlaa, launch_mode,
                        launch_w, launch_h)) {
        fprintf(stderr, "Could not start Vulkan; try --headless\n");
        MessageBoxA(nullptr, "Could not start Vulkan. Update the graphics driver: the game needs Vulkan 1.3.",
                    "Star Wars Trilogy Native", MB_OK | MB_ICONERROR);
        return 1;
    }
    printf("GPU: %s (driver %s)\n", presenter.device_name().c_str(), presenter.driver().c_str());
    crash_log_gpu(presenter.device_name() + ", driver " + presenter.driver());
    g_pads.trigger_rumble = g_opt.trigger_rumble;
    g_pads.init();
    // Windows' messages taken between the slow steps below (the main loop takes
    // them from the first picture on): no "not responding" while it loads
    presenter.pump_loading();
    timeBeginPeriod(1);
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_start_time);
    g_realtime = !swt_env("SWT_FAST");   // debugging aid: a window at full speed
    // --replay on a folder (recorded with SWT_FILM): its snapshots one after
    // another, each captured to out/film_out, so effects that depend on the
    // camera motion can be compared frame by frame
    std::vector<std::string> film;
    size_t film_pos = 0;
    DWORD replay_attr = g_opt.replay.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesA(g_opt.replay.c_str());
    if (replay_attr != INVALID_FILE_ATTRIBUTES && (replay_attr & FILE_ATTRIBUTE_DIRECTORY)) {
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA((g_opt.replay + "/*.bin").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do film.push_back(g_opt.replay + "/" + fd.cFileName);
            while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        std::sort(film.begin(), film.end());
        if (film.empty()) {
            fprintf(stderr, "No snapshots in %s\n", g_opt.replay.c_str());
            return 1;
        }
        g_opt.replay = film[0];
        CreateDirectoryA("out/film_out", nullptr);
    }
    if (!g_opt.replay.empty()) {   // --replay: a frozen debug snapshot, the game does not run
        if (!load_snapshot(g_opt.replay.c_str())) {
            fprintf(stderr, "Could not read the snapshot %s\n", g_opt.replay.c_str());
            return 1;
        }
        printf("Snapshot %s (frame %llu)\n", g_opt.replay.c_str(), (unsigned long long)g_video_frame);
    } else {
        // Records and achievements: real games only, never the scripted or cheated test runs
        if (g_opt.menu && g_auto.events.empty()) stats_init();
        g_audio.start();
        // the main menu (or the intro video) comes first; ARCADE ORIGINAL: the game as it is, from its SEGA logo
        g_hold = (g_opt.menu && !g_opt.arcade) || intro;
        g_skip_attract = g_opt.menu && g_auto.events.empty() && !g_opt.arcade;   // the menu instead of the attract (game_flow.cpp)
        set_unseen(!g_opt.show_boot);
        CreateThread(nullptr, 512u << 20, game_thread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    }

    R3DRenderer renderer;
    if (!renderer.init(presenter, g_opt.supersample, g_opt.msaa, g_opt.aniso, g_opt.dlaa, g_opt.dlss, g_opt.dlss_model)) {
        fprintf(stderr, "Could not start the 3D renderer\n");
        MessageBoxA(nullptr, "Could not start the 3D renderer. Update the graphics driver.",
                    "Star Wars Trilogy Native", MB_OK | MB_ICONERROR);
        return 1;
    }
    presenter.pump_loading();
    // DLAA or DLSS asked for on a card without them (not an RTX): FXAA instead
    const bool dlss_failed = g_opt.dlaa && !renderer.dlaa_active();
    if (dlss_failed) g_opt.dlaa = false, g_opt.dlss = 0, g_opt.fxaa = true, g_opt.msaa = 1;
    renderer.set_fxaa(g_opt.fxaa);
    renderer.set_smooth_2d(!g_opt.pixel_2d);
    renderer.set_hud_edges(!g_opt.hud_centre);
    apply_video_options(renderer);
    // Star Wars Trilogy's own effects, with no option: always on, but none in
    // ARCADE ORIGINAL (the drawn sky, its light shafts, soft particles, relief)
    const bool new_effects = !g_opt.arcade;
    renderer.set_night_sky(new_effects);
    renderer.set_light_shafts(new_effects ? 1.0f : 0.0f);
    renderer.set_soft_particles(new_effects);
    renderer.set_relief(new_effects);
    // Star Wars Trilogy's worlds are far bigger in its units than Lost World's
    // (the ships in space hundreds to thousands away, Hoth's walkers hundreds):
    // the surface detail reaches that far (a duel is a few units across)
    if (swt_env("SWT_FAR_RELIEF")) renderer.set_relief_range(1200.0f);
    if (g_opt.haze > 0) printf("[video] distance haze on (strength %.2f)\n", g_opt.haze);
    if (dlss_failed) printf("[video] DLAA/DLSS not available on %s: using FXAA\n", presenter.device_name().c_str());
    if (renderer.dlaa_active())
        printf("[video] antialiasing NVIDIA %s, anisotropic filtering %dx%s\n",
               !renderer.dlss_upscaling() ? "DLAA"
               : g_opt.dlss == 2          ? "DLSS BALANCED"
               : g_opt.dlss == 3          ? "DLSS PERFORMANCE"
               : g_opt.dlss == 4          ? "DLSS ULTRA PERFORMANCE"
                                          : "DLSS QUALITY",
               g_opt.aniso, g_opt.aniso > 0 ? " with mipmaps" : " (no mipmaps)");
    else if (renderer.fxaa())
        printf("[video] antialiasing FXAA, anisotropic filtering %dx%s\n", g_opt.aniso,
               g_opt.aniso > 0 ? " with mipmaps" : " (no mipmaps)");
    else
        printf("[video] antialiasing MSAA %dx, anisotropic filtering %dx%s\n", renderer.msaa_samples(), g_opt.aniso,
               g_opt.aniso > 0 ? " with mipmaps" : " (no mipmaps)");
    if (g_opt.light_gain != 1.0f) {
        renderer.set_light_gain(g_opt.light_gain);
        printf("[video] light x%.2f on the sun and the ambient light\n", g_opt.light_gain);
    }
    R3DSceneBuilder builder;
    builder.set_remove_letterbox(!g_opt.letterbox);
    if (!g_opt.view_models.empty()) builder.set_view_models(g_opt.view_models, g_opt.view_yaw, g_opt.view_pitch);
    builder.set_procedural_sky(new_effects);
    // DOGFIGHT's cockpit: its own images, in slots of their own (native_images.h)
    NativeImages native_images;
    builder.set_native_images(&native_images);
    SkyPack sky;   // the drawn skies below the 3D image
    // (none on GPUs that cannot bind the pictures)
    if (renderer.overlay_slots() <= SkyPack::LAST_SLOT) sky.disable();
    sky.set_procedural(new_effects);
    // The 2D layers (app_2d.h) and the vblanks of the 2D frames whose scroll
    // is in sky_coords (the back layers' shift applies while the 3D goes
    // between the 3D frames of those same vblanks)
    Snapshots2D snapshots;
    Compose2D composer(sky);
    uint64_t shift_from = ~0ull, shift_to = ~0ull, built_from = ~0ull;
    bool f9_was_down = false;
    builder.set_vrom(g_vrom.data(), g_vrom.size());
    R3DScene own_scene;   // built on this thread (no interpolation)
    const R3DScene* scene = &own_scene;
    Layers2D own_layers;   // composed on this thread (no 3D, or no interpolation)
    const Layers2D* layers_shown = &own_layers;
    std::shared_ptr<Prepared> built_prep, layers_prep;   // the prepared frames in use (scene, 2D layers)
    std::shared_ptr<const R3DFrameState> built;
    double frame_period = 1.0 / 57.524;   // between the frame built and the one before
    // Interpolation timing: the last frame the game published, the time
    // between its last two frames and how late after its vblank a frame gets
    // here (the game's CPU time plus this loop's wait for it; follows the
    // latest frames, easing down slowly)
    std::shared_ptr<const R3DFrameState> seen;
    double next_period = 1.0 / 57.524, lateness = 0.004;
    DisplayClock display_clock;

    std::vector<uint16_t> tex_rows;
    uint64_t shown = ~0ull, presents = 0;
    double scene_total = 0;   // seconds of 2D composition and scene building since the last title
    ULONGLONG last_title = GetTickCount64();

    // PC front end: main menu at launch, pause menu on Esc
    Frontend frontend;
    // OPTIONS > GUNS > KEYS: the player's own keys and buttons (key_bindings.h), in save/controls.ini
    static_assert(sizeof(frontend.keys) == sizeof(g_keys), "KEYS: the menu's table is the game's");
    keys::load("save/controls.ini", g_keys);
    std::memcpy(frontend.keys, g_keys, sizeof(g_keys));
    // OPTIONS > CONTROLS > DOGFIGHT: the mode's own axes and buttons (flight_bindings.h), in save/dogfight_controls.ini
    flight::load("save/dogfight_controls.ini", g_flight);
    frontend.flight = g_flight;
    // The menus are being driven with a gamepad: no mouse pointer until the mouse moves
    bool pad_in_menu = false;
    UiOverlay ui;
    std::vector<uint32_t> ui_pixels;
    if (g_opt.menu) {
        if (!frontend.init("third_party/fonts")) printf("[menu] fonts missing: using the Windows ones\n");
        if (!ui.init(presenter)) g_opt.menu = false;
    }
    if (intro) {   // --no-menu: only the intro video, the game waits behind it
        frontend.init("third_party/fonts");
        if (ui.init(presenter)) {
            frontend.settings = ini;
            frontend.settings.splash = true;   // always, whatever settings.ini says
            frontend.open_splash();
        }
        if (!frontend.splash()) {   // no video nor picture, or no overlay
            frontend.open(Frontend::Screen::None);
            intro = false;
            g_hold = false;
        } else {
            presenter.input_hook = [&](UINT msg, WPARAM wp, LPARAM) -> bool {
                if (!frontend.splash()) return false;
                if (msg == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_SPACE || wp == VK_ESCAPE || wp == VK_BACK))
                    return frontend.key(int(wp));   // hurries it on (Esc quits only once in the game)
                if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) return frontend.click(0, 0), true;
                return false;
            };
        }
    }
    presenter.pump_loading();
    if (g_opt.menu) {
        FrontendSettings& s = frontend.settings;
        s = ini;   // all of save/settings.ini (the controls, the paths...)...
        settings_from_options(s, g_opt);   // ...with the command-line options over it
        frontend.other = other_ini;
        frontend.arcade = g_opt.arcade;
        frontend.aa_at_launch = s.aa;
        frontend.rt_available = renderer.ray_tracing_available();
#ifdef _WIN32   // DLAA and DLSS in the menu only on a card that runs them (an RTX)
        frontend.dlss_available =
            renderer.dlaa_active() || (!dlss_failed && strstr(presenter.device_name().c_str(), "RTX") != nullptr);
#else           // (none on Linux yet)
        frontend.dlss_available = false;
#endif
        frontend.resolutions = presenter.display_modes();
        if (s.res_w > 0 && !frontend.resolutions.empty()) {   // a size that is not one of the monitor's modes: the nearest
            auto best = frontend.resolutions[0];
            for (const auto& m : frontend.resolutions)
                if (std::abs(m.first - s.res_w) + std::abs(m.second - s.res_h) <
                    std::abs(best.first - s.res_w) + std::abs(best.second - s.res_h))
                    best = m;
            if (best.first != s.res_w || best.second != s.res_h) {
                printf("[display] resolution %dx%d is not a mode of the monitor: %dx%d\n", s.res_w, s.res_h, best.first, best.second);
                s.res_w = best.first, s.res_h = best.second;
            }
        }
        printf("[display] %zu resolutions\n", frontend.resolutions.size());
        presenter.set_vsync(s.vsync);
        presenter.set_gun_border(s.gun_border / 100.0f);   // WHITE BORDER, over everything the window shows
        if (s.display_mode != 0 || (s.res_w > 0 && s.res_h > 0)) {
            // (already in it since the window opened, unless the resolution was corrected above)
            if (s.display_mode != launch_mode || s.res_w != launch_w || s.res_h != launch_h)
                presenter.set_mode(s.display_mode, s.res_w, s.res_h);
            s.display_mode = presenter.mode();   // (a FULLSCREEN the monitor refused: BORDERLESS)
        }
        // the logo first (not when a debugging aid drives the menu)
        // ARCADE ORIGINAL: no logo, no main menu: the game from its SEGA logo
        if (g_opt.arcade) frontend.open(Frontend::Screen::None);
        else if (swt_env("SWT_MENU_KEYS") || swt_env("SWT_MENU_SHOT") || swt_env("SWT_RESTARTED")) frontend.open(Frontend::Screen::Main);
        else frontend.open_splash();
        g_menu_open = !g_opt.arcade;
        presenter.input_hook = [&](UINT msg, WPARAM wp, LPARAM lp) -> bool {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (!frontend.active()) {   // in the game: Esc pauses
                if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
                    open_pause(frontend);
                    return true;
                }
                return false;
            }
            switch (msg) {
            case WM_KEYDOWN:
                pad_in_menu = false;   // the keyboard again: its keys in the key help
                return frontend.key(int(wp));
            case WM_MOUSEMOVE: {
                // Windows also sends it when nothing moved (a window or the
                // pointer changing): those neither bring the pointer back nor
                // take the highlight from the pad's choice
                static int last_x = INT_MIN, last_y = INT_MIN;
                bool moved = x != last_x || y != last_y;
                last_x = x, last_y = y;
                if (!moved) return true;
                pad_in_menu = false;
                frontend.mouse_move(x, y);
                return true;
            }
            case WM_LBUTTONDOWN: frontend.click(x, y); return true;
            case WM_RBUTTONDOWN: frontend.key(VK_ESCAPE); return true;   // right button: back
            case WM_MOUSEWHEEL: {
                POINT p{x, y};   // screen coordinates for this one
                ScreenToClient(presenter.hwnd(), &p);
                frontend.wheel(p.x, p.y, GET_WHEEL_DELTA_WPARAM(wp));
                return true;
            }
            }
            return false;
        };
    }
    // save/settings.ini: PC EDITION's settings at the top, ARCADE ORIGINAL's in [arcade]
    // (the running experience's from the menu, the other's as they were read)
    auto save_settings = [&] {
        const FrontendSettings& s = frontend.settings;
        if (!g_opt.arcade) {
            FrontendSettings::save("save/settings.ini", s, frontend.other);
            return;
        }
        FrontendSettings pc = frontend.other;   // with EXPERIENCE as it is now
        pc.experience = s.experience;
        pc.telemetry = s.telemetry;   // keys of the whole game
        pc.gun_outputs = s.gun_outputs, pc.gun_border = s.gun_border;
        FrontendSettings::save("save/settings.ini", pc, s);
    };
    // GUN OUTPUTS (gun_outputs.h): the server for the light guns' force-feedback
    // programs, as the menu says (the one --outputs-port opened stays open), and
    // what it is doing for the menu's row
    std::string outputs_error;   // why the server could not open its port
    int outputs_clients = -3;    // the programs connected when the note was written (-1 closed)
    auto outputs_note = [&] {
        const int n = gun_outputs_clients();
        if (n == outputs_clients) return;
        outputs_clients = n;
        const std::wstring port = std::to_wstring(g_opt.outputs_port > 0 ? g_opt.outputs_port : GUN_OUTPUTS_PORT);
        const std::wstring game = L"swtrilgy";
        std::wstring note;
        if (!outputs_error.empty()) note = L"Not available: " + std::wstring(outputs_error.begin(), outputs_error.end());
        else if (n == 0)
            note = L"Waiting on port " + port + L" for Hook Of The Reaper or QMamehook (MAME network outputs, game \"" + game + L"\")";
        else if (n > 0)
            note = L"Connected: " + std::to_wstring(n) + (n == 1 ? L" program receives" : L" programs receive") +
                   L" the recoil, hits and shield (game \"" + game + L"\")";
        if (note != frontend.outputs_note) {
            frontend.outputs_note = note;
            frontend.invalidate();
        }
    };
    auto apply_gun_outputs = [&] {
        outputs_error.clear();
        if (g_opt.outputs_port <= 0) {
            if (g_opt.gun_outputs && gun_outputs_clients() < 0) {
                std::string why;
                if (gun_outputs_open(GUN_OUTPUTS_PORT, why))
                    printf("[outputs] MAME network outputs on 127.0.0.1:%d (game \"%s\")\n", GUN_OUTPUTS_PORT, GUN_OUTPUTS_GAME);
                else {
                    outputs_error = why;
                    printf("[outputs] %s\n", why.c_str());
                }
            } else if (!g_opt.gun_outputs && gun_outputs_clients() >= 0) {
                gun_outputs_close();
                printf("[outputs] off\n");
            }
        }
        outputs_clients = -3;   // the note written again
        outputs_note();
    };
    apply_gun_outputs();
    auto close_menu = [&] {
        frontend.open(Frontend::Screen::None);
        ui.hide();
        g_menu_open = g_hold = false;
        g_block_buttons = true;
    };

    // PLAY: 1 = join once booted. Star Wars Trilogy goes to its mission select
    // already behind the menu, from the start, so PLAY shows it at once
    int arcade_join = g_opt.menu && !g_opt.arcade ? 1 : 0;
    bool arcade_entered = false;
    bool play_waits = false;   // PLAY pressed while the game still gets to the mission select
    bool debug_waits = false;  // ...for DEBUG's phase
    bool debug_given_up = false;   // DEBUG's LOADING given up: its jump ends behind the menu, then the game goes back
    bool restart = false;      // RESTART NOW: the game starts again once this one has closed
    // DOGFIGHT: LOADING stays up over the flight's first frames, flown and
    // drawn behind it, until the picture is the flight's own: closed at once,
    // the mission select's last picture showed for a moment
    bool dogfight_unveil = false;
    int unveil_presents = 0;
    uint64_t unveil_from = 0;
    double unveil_at = 0;

    // Achievement notices, over the game and under the menus
    AchievementToast toast;
    UiOverlay toast_layer;
    std::vector<uint32_t> toast_pixels;
    bool toast_shown = toast.init("third_party/fonts") && toast_layer.init(presenter);
    toast.set_volume(g_opt.volume);
    presenter.save_pipeline_cache();   // what start-up compiled, kept even if the run ends without shutdown()

    // Hands composed 2D layers to the renderer (their new pictures go separately)
    auto apply_2d = [&](const Layers2D& l) {
        renderer.set_sky_coords(l.sky_coords.data());
        renderer.set_hud_band(l.hud_band);
        // (DOGFIGHT's HUD is a pixel font of its own: plain pixels, crisp; the xBR
        // smoothing rounds its letters off)
        renderer.set_smooth_2d(!g_opt.pixel_2d && g_dogfight != 2);
        renderer.set_layers(l.back.data(), l.front.data());
        shift_from = l.shift_from;
        shift_to = l.shift_to;
        shown = l.frame;
        layers_shown = &l;
    };

    // The preparation thread (app_prep.h): the frames made ready ahead of time while interpolating
    FramePrep prep(builder, snapshots, composer);
    prep.start();
    // Vulkan present IDs are optional. Give every recorded window image
    // its own number, even in menus or when one scene spans several images.
    nico::profile::Csv presents_csv(".present.csv",
        "image,present_id,frame,serial,rendered,interp_ppm,loop_ns,returned_ns,fence_ns,acquire_ns,record_ns,present_ns,result_u32");
    nico::profile::Csv waits_csv(".wait.csv", "present_id,ok,returned_ns");
    uint64_t image_id = 0;
    auto ns = [](double seconds) { return uint64_t(seconds * 1e9 + 0.5); };
    // The waiter records a return time, not a physical scanout timestamp.
    std::atomic<uint64_t> presented_id{0};
    std::thread shown_waiter;
    if ((g_frame_log || waits_csv) && presenter.can_wait_present())
        shown_waiter = std::thread([&] {
            uint64_t next = 1;
            while (!prep.stopping()) {
                if (next > presented_id) {
                    Sleep(1);
                    continue;
                }
                const bool ok = presenter.wait_present(next, 100'000'000);
                const auto returned = qpc_seconds();
                if (ok) frame_log("S %llu %.6f\n", (unsigned long long)next, returned);
                if (waits_csv) waits_csv.row(next, ok, ns(returned));
                next++;
            }
        });
    // Both threads stop when the loop ends (and with this scope, however it ends)
    struct StopThreads {
        FramePrep& prep;
        std::thread& waiter;
        void operator()() {
            prep.stop();
            if (waiter.joinable()) waiter.join();
        }
        ~StopThreads() { (*this)(); }
    } stop_threads{prep, shown_waiter};

    // At most this many images wait for the screen (VK_KHR_present_wait): the
    // picture goes out that many refreshes after it is drawn (~17 ms at
    // 120 Hz) instead of after a full swapchain (~32 ms). When refreshes are
    // missed twice within 2 s (the GPU busier than usual), one more for 10 s.
    // Debugging aid: SWT_QUEUE=N (0 = the whole swapchain)
    const int queue_depth = swt_env("SWT_QUEUE") ? atoi(swt_env("SWT_QUEUE")) : 2;
    int queue_extra = 0;
    double went_out = 0, last_miss = -100;
    nico::MonitorSync monitor_sync;   // SYNC TO MONITOR
    for (;;) {
        {   // MAX FPS (with VSYNC in whole refreshes), never over the monitor's refresh rate
            // unless UNLIMITED without VSYNC (even when the driver has turned vsync off),
            // BACKGROUND FPS: 30 without the focus. Sleeps to the millisecond, then waits the rest
            static double due = 0;
            const FrontendSettings& fs = frontend.settings;
            double period = std::clamp(display_clock.period, 1.0 / 500, 1.0 / 20);
            bool vsync = fs.vsync != 0 || !g_opt.menu;   // (ADAPTIVE too)
            int max_fps = g_opt.menu ? fs.max_fps : 0;
            double step = period;   // MONITOR, and MOTION ORIGINAL
            if (g_opt.interp && max_fps > 0)
                step = vsync ? period * std::max(1.0, std::round(1.0 / max_fps / period)) : std::max(1.0 / max_fps, 1.0 / 1000);
            else if (g_opt.interp && max_fps < 0 && !vsync)
                step = 0;   // UNLIMITED, chosen by the player
            if (fs.background_fps && g_opt.menu && GetForegroundWindow() != presenter.hwnd()) step = std::max(step, 1.0 / 30);
            // (dynamic resolution keeps the graphics card's time within that;
            // UNLIMITED: none to keep to, always the full size)
            renderer.set_gpu_budget(float(step * 1000.0));
            double now = qpc_seconds();
            if (step > 0 && due > 0 && due > now) {
                if (due - now > 0.002) Sleep(DWORD((due - now) * 1000) - 1);
                if (!vsync) while (qpc_seconds() < due) std::this_thread::yield();   // (without vsync nothing else paces it)
            }
            now = qpc_seconds();
            due = step <= 0 ? 0 : due > 0 && now - due < step ? std::max(due + step, now + 0.25 * step) : now + step;
        }
        {   // before the inputs are read
            int depth = queue_depth ? queue_depth + queue_extra : 0;
            double out = presenter.limit_queue(depth, 50'000'000);
            if (out > 0 && went_out > 0 && out - went_out > 1.5 * display_clock.period) {
                if (out - last_miss < 2 && !queue_extra) {
                    queue_extra = 1;
                    printf("[video] refreshes missed: %d images queued for a while\n", depth + 1);
                }
                last_miss = out;
            }
            if (queue_extra && out - last_miss > 10) {
                queue_extra = 0;
                out = 0;   // the next wait skips a refresh: not a miss
            }
            went_out = out;
        }
        if (!presenter.pump()) break;
        {   // SYNC TO MONITOR: this refresh begins the game's next frame, while the monitor
            // runs at about the game's rate and the pictures go out one a refresh
            // (NicoEngine's monitor_sync.h). Otherwise the game keeps its own clock
            const double monitor_hz = window_monitor_hz(presenter.hwnd(), display_clock.period);
            const bool away = frontend.settings.background_fps && g_opt.menu && GetForegroundWindow() != presenter.hwnd();
            const bool can = g_opt.sync_monitor && (frontend.settings.vsync || !g_opt.menu) && !g_hold && !away &&
                             g_opt.replay.empty() && !g_opt.shot_frame;
            const bool was = monitor_sync.on;
            const double hz = monitor_sync.step(qpc_seconds(), can, monitor_hz, 57.524);
            if (hz > 0 || was) model3::board_by_refresh(hz);
            if (hz > 0) model3::board_refreshed();
            if (can && was != monitor_sync.on)
                printf("[video] sync to monitor: %s (%.3f Hz)\n", monitor_sync.on ? "on" : "off", monitor_sync.rate());
        }
        double loop_from = qpc_seconds();
        if (g_hold) gun_outputs_held();   // the game stands still: no recoil left on, and a program that connects welcomed
        outputs_note();
        // PLAY: straight to the mission select. Once the game is past its boot
        // it runs on with nothing on screen, through the SEGA logo (which
        // takes no coin), while the coin and START go in for the player
        // (game_flow.cpp, arcade_entry_frame)
        if (arcade_join && !g_boot_skip) {
            arcade_join = 0;
            arcade_entered = true;
            g_arcade_entry = 1;
            set_unseen(true);
        }
        // A game over: the main menu, while the game goes on to the mission
        // select behind it instead of into the attract (game_flow.cpp, attract_guard_frame)
        if (g_game_over_menu.exchange(false) && g_opt.menu) {
            arcade_join = 0;
            play_waits = debug_waits = false;
            frontend.starting = false;
            frontend.open(Frontend::Screen::Main);
            g_menu_open = g_hold = true;
        }
        // DOGFIGHT's own menu, MAIN MENU: out of the mode, as the pause menu's
        // QUIT TO MAIN MENU (the game it stood on goes on to its end, unseen)
        // DOGFIGHT's own menu, CONTROLS: OPTIONS > CONTROLS at its rows, back to it on BACK
        if (dogfight_take_controls() && g_opt.menu) {
            frontend.open_dogfight_controls();
            g_menu_open = g_hold = true;
        }
        if (dogfight_take_menu()) {
            g_dogfight = 0;
            arcade_join = 0;
            g_arcade_entry = 3;
            set_unseen(true);
            frontend.open(Frontend::Screen::Main);
            g_menu_open = g_hold = true;
        }
        // DEBUG given up during its LOADING: the game, now in the phase behind
        // the main menu, over and back to the mission select, as on QUIT TO
        // MAIN MENU (before PLAY's check below: a PLAY pressed since waits for it)
        if (debug_given_up && !arcade_join && !g_arcade_entry && !g_boot_skip) {
            debug_given_up = false;
            g_arcade_entry = 3;
            set_unseen(true);
        }
        if (play_waits && !arcade_join && !g_arcade_entry && !g_boot_skip) {
            play_waits = debug_waits = false;
            if (g_dogfight == 2) {   // (flown from now, LOADING still over it)
                dogfight_unveil = true, g_hold = false;
                unveil_from = snapshots.poll(), unveil_at = qpc_seconds(), unveil_presents = 0;
            } else {
                frontend.starting = false;
                close_menu();
            }
        }
        if (dogfight_unveil) {
            const bool own = built && built->vblank >= unveil_from + 3 && shown != ~0ull && shown >= unveil_from + 3 && unveil_presents >= 3;
            if (own || g_dogfight != 2 || qpc_seconds() - unveil_at > 1.5) {
                dogfight_unveil = false;
                frontend.starting = false;
                close_menu();
            }
        }
        {   // the 3D view's width (widescreen culling and sight, runtime.cpp and aim_hooks.cpp)
            RECT wrc;
            GetClientRect(presenter.hwnd(), &wrc);
            if (wrc.right > 0 && wrc.bottom > 0)
                g_wide_view = compute_layout(float(wrc.right), float(wrc.bottom), g_opt.max_aspect).view_w / SCREEN_W;
        }
        if (toast_shown) {
            for (int i : stats_take_new_achievements())   // (ARCADE ORIGINAL: counted, not shown)
                if (!g_opt.arcade) toast.push(achievement_table()[size_t(i)].name, achievement_table()[size_t(i)].text);
            // The author's credit over the attract (seen with the menu off, --no-menu)
            toast.set_credit(L"PC port by snicolast",
                             L"github.com/snicolast/StarWarsTrilogyNative",
                             g_in_attract && !g_menu_open && !g_boot_skip && !g_arcade_entry && !g_opt.arcade);
            RECT rc;
            GetClientRect(presenter.hwnd(), &rc);
            if (toast.draw(rc.right, rc.bottom, qpc_seconds(), toast_pixels))
                toast_layer.set_image(toast_pixels.data(), rc.right, rc.bottom);
        }
        if (g_opt.menu) {
            for (Frontend::Action a : frontend.take_actions()) {
                FrontendSettings& s = frontend.settings;
                switch (a) {
                case Frontend::Action::StartArcade:
                    if (!arcade_entered) arcade_join = 1;
                    // The menu stays until the mission select is up behind it
                    // (the game runs there unseen, at full speed)
                    if (arcade_join || g_arcade_entry || g_boot_skip) {
                        play_waits = true;
                        frontend.starting = true;
                        frontend.invalidate();
                        break;
                    }
                    [[fallthrough]];
                case Frontend::Action::Resume:
                    close_menu();
                    break;
                case Frontend::Action::StartDebug:   // DEBUG: a phase of a stage (game_flow.cpp, debug_jump_frame)
                case Frontend::Action::StartDogfight:   // DOGFIGHT: Yavin's first phase as its stage (src/dogfight)
                    if (a == Frontend::Action::StartDogfight) {
                        // The user's cockpit, if any: its images go to the GPU
                        // while the stage loads, not with the first frame flown
                        if (dogfight_cockpit_load("models/cockpit"))
                            for (const std::string& image : dogfight_cockpit_textures()) native_images.add_file(image);
                        g_debug_jump = 0;
                        g_dogfight = 1;
                        g_dogfight_controls.pad = frontend.pad_prompts;   // (the help's buttons, until something else is touched)
                    } else {
                        g_debug_jump = frontend.debug_choice;
                        g_dogfight = 0;
                    }
                    if (!arcade_entered) {
                        arcade_join = 1;
                    } else if (!g_arcade_entry) {   // a game on: over at once, and on from the mission select
                        g_arcade_entry = 3;
                        set_unseen(true);
                    }
                    play_waits = debug_waits = true;
                    frontend.starting = true;
                    frontend.invalidate();
                    break;
                case Frontend::Action::CancelPlay:
                    if (dogfight_unveil) break;   // (DOGFIGHT already flown: LOADING's last frames)
                    // Esc during LOADING: the main menu again. The game goes on
                    // to the mission select behind it, its place under the menu,
                    // so the next PLAY starts at once (DEBUG: back from its phase)
                    printf("[play] LOADING given up: back to the main menu\n");
                    if (debug_waits) debug_given_up = true;
                    g_dogfight = 0;   // (DOGFIGHT: not flown; the phase it loaded is left as DEBUG's is)
                    play_waits = debug_waits = false;
                    frontend.starting = false;
                    frontend.open(Frontend::Screen::Main);
                    break;
                case Frontend::Action::QuitToMenu:   // the game over and back to the mission select, unseen (runtime.cpp)
                    g_dogfight = 0;   // (DOGFIGHT: the game it stood on goes on, to its end, unseen)
                    arcade_join = 0;
                    g_arcade_entry = 3;
                    set_unseen(true);
                    frontend.open(Frontend::Screen::Main);
                    break;
                case Frontend::Action::Quit: presenter.close(); break;
                case Frontend::Action::Restart:   // RESTART NOW: saved, closed as on QUIT, started again (end of main)
                    save_settings();
                    restart = true;
                    presenter.close();
                    break;
                case Frontend::Action::DisplayChanged:   // MODE, RESOLUTION: at once
                    presenter.set_mode(s.display_mode, s.res_w, s.res_h);
                    s.display_mode = presenter.mode();   // (a FULLSCREEN the monitor refused: BORDERLESS)
                    save_settings();
                    frontend.invalidate();
                    break;
                case Frontend::Action::FlightChanged:   // DOGFIGHT's axes and buttons: at once, and kept
                    g_flight = frontend.flight;
                    if (!flight::save("save/dogfight_controls.ini", g_flight)) printf("[flight] could not write save/dogfight_controls.ini\n");
                    break;
                case Frontend::Action::KeysChanged:   // KEYS: at once, and kept
                    std::memcpy(g_keys, frontend.keys, sizeof(g_keys));
                    if (!keys::save("save/controls.ini", g_keys)) printf("[keys] could not write save/controls.ini\n");
                    break;
                case Frontend::Action::SettingsChanged: {   // applied as at launch
                    const bool was_interp = g_opt.interp, was_outputs = g_opt.gun_outputs;
                    live_options_from_settings(g_opt, s);
                    if (g_opt.gun_outputs != was_outputs) apply_gun_outputs();
                    apply_sound_options();
                    toast.set_volume(g_opt.volume);
                    apply_video_options(renderer);
                    if (g_opt.interp != was_interp) {
                        renderer.set_interpolation(1.0f);   // the latest game frame as it is
                        renderer.set_back_shift(0.0f);
                    }
                    apply_control_settings(s);
                    presenter.set_vsync(s.vsync);
                    presenter.set_gun_border(s.gun_border / 100.0f);
                    save_settings();
                    break;
                }
                default: break;
                }
            }
            if (frontend.settings.display_mode != presenter.mode()) {   // F11 / Alt+Enter
                frontend.settings.display_mode = presenter.mode();
                save_settings();
                frontend.invalidate();
            }
            {   // the window's inside and the desktop, for RESOLUTION; the refresh rate, for MAX FPS
                RECT c{}, m = presenter.monitor_rect();
                GetClientRect(presenter.hwnd(), &c);
                int hz = int(std::lround(1.0 / std::max(display_clock.period, 1.0 / 1000)));
                int sync_hz = int(std::lround(window_monitor_hz(presenter.hwnd(), display_clock.period)));
                if (c.right != frontend.client_w || c.bottom != frontend.client_h || m.right - m.left != frontend.desktop_w ||
                    m.bottom - m.top != frontend.desktop_h || hz != frontend.refresh_hz || sync_hz != frontend.sync_hz) {
                    frontend.refresh_hz = hz;
                    frontend.sync_hz = sync_hz;
                    frontend.client_w = c.right, frontend.client_h = c.bottom;
                    frontend.desktop_w = m.right - m.left, frontend.desktop_h = m.bottom - m.top;
                    frontend.invalidate();
                }
            }
            debug_menu_keys(frontend, presenter);   // SWT_MENU_KEYS (app_debug.cpp)
            static Frontend::Screen menu_was = Frontend::Screen::None;
            bool counts = frontend.screen() == Frontend::Screen::Records || frontend.screen() == Frontend::Screen::Main;
            if (counts && menu_was != frontend.screen()) {   // the records, and the main menu's achievements and best score
                frontend.records = stats_view();   // the game stands still while the menu is open
                frontend.invalidate();
            }
            menu_was = frontend.screen();
            if (!frontend.active()) pad_in_menu = false;   // a menu opened later starts with the mouse
            {   // the menus' music: over the backdrop, not over a paused game nor during the splash
                static MenuMusic& music = *new MenuMusic;   // never destroyed: the audio thread reads it to the end
                static bool music_tried = false;
                static double music_time = qpc_seconds();
                if (!music_tried) {
                    music_tried = true;
                    bool found = music.open();
#ifndef __APPLE__   // Windows and Linux: through the game's own output; the Mac has its own player
                    if (found)
                        g_audio.set_extra([](void* m, float* out, size_t frames, int channels, int rate) {
                            static_cast<MenuMusic*>(m)->mix(out, frames, channels, rate);
                        }, &music);
#else
                    (void)found;
#endif
                }
                double t = qpc_seconds();
                music.update(frontend.active() && !frontend.over_game() && !frontend.splash() && !frontend.starting &&
                                 frontend.settings.menu_music,
                             frontend.settings.music, t - music_time);
                music_time = t;
            }
            presenter.set_cursor_visible(frontend.active() && !pad_in_menu && !frontend.splash());
            static const bool menu_pad = swt_env_on("SWT_MENU_PAD");   // debugging aid: the gamepad's key help
            if (frontend.pad_prompts != (pad_in_menu || menu_pad)) {   // the key help shows the gamepad's buttons or the keys
                frontend.pad_prompts = pad_in_menu || menu_pad;
                frontend.invalidate();
            }
            if (frontend.active()) {
                RECT rc;
                GetClientRect(presenter.hwnd(), &rc);
                double t0 = qpc_seconds();
                if (frontend.draw(rc.right, rc.bottom, ui_pixels)) {
                    ui.set_image(ui_pixels.data(), rc.right, rc.bottom);
                    double ms = (qpc_seconds() - t0) * 1000;
                    if (ms > 20) printf("[menu] slow redraw: %.0f ms\n", ms);
                    static const char* menu_shot = swt_env("SWT_MENU_SHOT");   // debugging aid: the menu picture
                    if (menu_shot) save_bmp(menu_shot, ui_pixels.data(), rc.right, rc.bottom);
                }
            }
        }
        if (intro) {   // --no-menu: the intro video, then the game
            if (frontend.splash()) {
                RECT rc;
                GetClientRect(presenter.hwnd(), &rc);
                if (frontend.draw(rc.right, rc.bottom, ui_pixels) && frontend.splash())
                    ui.set_image(ui_pixels.data(), rc.right, rc.bottom);
            }
            if (!frontend.splash()) {
                frontend.open(Frontend::Screen::None);
                ui.hide();
                intro = false;
                g_hold = false;
                g_block_buttons = true;
            }
        }
        poll_keyboard_mouse(presenter.hwnd());
        bool pad_pause = poll_gamepads(presenter.hwnd());
        if (g_pads.changed()) {   // the CONTROLS tab names the pads
            std::wstring names;
            bool gyro = false;
            for (int i = 0; i < Gamepads::MAX; i++) {
                const PadState& pad = g_pads.pad(i);
                if (!pad.connected) continue;
                names += (names.empty() ? L"" : L", ") + std::wstring(pad.name.begin(), pad.name.end());
                gyro |= pad.has_gyro;
            }
            frontend.gamepads = names;
            frontend.gyro_pad = gyro;
            frontend.invalidate();
        }
        {   // BUTTON PROMPTS: a pad's buttons named and drawn as the pad last pressed has them (or as chosen)
            const int last = g_pads.last_used();
            const nico::PadStyle style = nico::pad_style_of(frontend.settings.button_prompts, last >= 0 && g_pads.pad(last).playstation);
            if (style != nico::pad_style()) {
                nico::set_pad_style(style);
                frontend.invalidate();   // the key help: the other pad's buttons
            }
        }
        if (frontend.active()) frontend.flight_devices(g_pads.devices());   // (DOGFIGHT's rows: listening, the LIVE bars)
        if (frontend.active()) {   // (STICK DEAD ZONE, STICK RESPONSE and FLIGHT STICK DEAD ZONE: the LIVE bar)
            float pad = -1, joy = -1;
            for (int i = 0; i < Gamepads::MAX; i++) {
                const PadState& p = g_pads.pad(i);
                if (!p.connected) continue;
                float& v = p.joystick ? joy : pad;
                v = std::max(v, p.raw_push);
            }
            frontend.stick_push(pad, joy);
        }
        const bool keys_listening = frontend.listening_keys();
        {   // KEYS waiting for a key or button: a joystick's or the mouse's (the keyboard's come as keys)
            static keys::Listener listener;   // (asked every refresh: it keeps what is held)
            const int heard = listener.hear(g_pads.joysticks());
            if (heard && frontend.listening_keys()) frontend.heard_input(heard);
        }
        for (PadKey k : g_pads.take_keys()) {   // the menus, as keys (START resumes from the pause menu)
            static const int VK[] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_ESCAPE, 'Q', 'E', 'G'};
            bool resume = frontend.screen() == Frontend::Screen::Pause;
            if (keys_listening) continue;   // a pad's button is heard as itself, not as the menu's key (nor the one just heard)
            if (frontend.active()) {
                frontend.key(k == PadKey::Start ? (resume ? VK_ESCAPE : VK_RETURN) : VK[int(k)]);
                pad_in_menu = true;
            }
        }
        if (pad_pause && g_opt.menu && !frontend.active()) {
            open_pause(frontend);
            pad_in_menu = true;
        }
        join_update();
        bool f9 = GetForegroundWindow() == presenter.hwnd() && (GetAsyncKeyState(VK_F9) & 0x8000);
        if (f9 && !f9_was_down && built) {   // debug snapshot of the scene on screen
            CreateDirectoryA("out/snap", nullptr);
            std::string base = "out/snap/snap_" + std::to_string(built->frame);
            save_snapshot((base + ".bin").c_str(), *built, layers_shown->vram);
            dump_scene(*scene, layers_shown->back.data(), layers_shown->front.data(), (base + ".txt").c_str());
            presenter.capture_next(base + ".bmp");
            if (FILE* f = fopen((base + ".ram").c_str(), "wb")) {   // the game's RAM too (taken while it runs)
                fwrite(g_ram, 1, RAM_SIZE, f);
                fclose(f);
            }
            printf("Snapshot saved to %s.bin (lever %d %d)\n", base.c_str(), int(g_inputs.p[0].gun_x), int(g_inputs.p[0].gun_y));
        }
        f9_was_down = f9;
        // The 3D frame to draw. While interpolating, the picture shows the game
        // as it was at `shown_time`: a frame period plus the frames' lateness
        // before this image's moment on screen, so the next frame is always
        // here before it is needed and the motion stays even; a new frame is
        // taken once the picture reaches the one built. Otherwise at once.
        // While interpolating the frames come from the preparation thread
        // (their lateness includes its work), otherwise straight from the game
        bool interpolating = g_opt.interp && g_opt.replay.empty() && !g_opt.shot_frame;
        // (SYNC TO MONITOR's too: this thread then keeps up with every refresh, and takes each in its turn)
        const bool prepared = interpolating || (g_opt.sync_monitor && g_opt.replay.empty() && !g_opt.shot_frame);
        if (prepared != prep.on()) prep.set_on(prepared);   // a frame it made earlier is not one to go back to
        double display = display_clock.tick();
        std::shared_ptr<const R3DFrameState> latest;
        std::shared_ptr<Prepared> ready, before;
        if (prepared) {
            ready = prep.newest();
            before = prep.before();
        } else {
            std::lock_guard<std::mutex> lock(g_r3d_mutex);
            latest = g_r3d_latest;
        }
        if (ready && built && ready->state->frame < built->frame) ready.reset();   // made before the switch
        if (ready) latest = ready->state;
        if (latest && latest != seen) {
            if (seen) next_period = std::clamp(latest->time - seen->time, 1.0 / 240, 0.1);
            // How long after its vblank the frame was ready to take, plus how
            // far ahead of now this image's moment is: from the preparation
            // thread, when it finished; from the game, when this loop saw it
            double late = ready ? ready->ready_at - latest->time + (display - display_clock.last) : display - latest->time;
            // It rises at once with 1.5 ms to spare and eases down 1.7 ms per
            // second, so that later frames by a little do not each step the
            // motion back
            late = std::clamp(late, 0.0, 0.05);
            lateness = late > lateness ? late + 0.0015 : std::max(lateness - 0.00003, late);
            // DOGFIGHT: the stage was loaded in a hurry, unseen, and the flight's
            // first frames come late (its scene is built for the first time).
            // Measured afresh half a second in: eased down from there, the
            // picture ran more than two frames behind for many seconds, and
            // every other frame of the flight was skipped (motion in steps)
            static int was_flying = 0, settle = 0;
            const int flying = g_dogfight.load();
            if (flying == 2 && was_flying != 2) settle = 30;
            was_flying = flying;
            if (settle > 0 && --settle == 0) lateness = late + 0.0015;
            seen = latest;
        }
        // The frame to go to after the one shown is the next one, not the
        // newest: each frame's vertices know where they were one frame before,
        // so going two frames on in one step shows half the motion and then a
        // jump. It happens when the picture runs more than a frame behind (a
        // long scene build, a display that misses a refresh now and then):
        // DOGFIGHT's ships moved in steps
        if (ready && before && before != ready && built && before->state->frame > built->frame) {
            ready = before;
            latest = ready->state;
        }
        double shown_time = display - lateness - next_period - 0.0005;
        bool take = latest && latest != built && (!interpolating || !built || shown_time >= built->time);
        // The 2D layers of each vblank are kept in a few copies: while the 3D
        // frames are interpolated, those of the 3D frame drawn are shown (the
        // picture runs behind the game; the preparation thread composes them
        // with it), unless the game stopped drawing 3D; otherwise the newest
        {   // DOGFIGHT's cockpit images, once loaded (they are in place long before it is flown)
            std::vector<RgbaImage> images = native_images.take_new_images();
            if (!images.empty()) renderer.add_native_images(images);
        }
        uint64_t newest_2d = snapshots.poll();
        bool follow = prepared && latest && newest_2d != ~0ull && newest_2d <= latest->vblank + 4;
        double scene_from = qpc_seconds(), scene_seconds = 0;   // 2D composition and 3D scene build here (CPU)
        const uint64_t shown_before = shown;
        // (shown = ~0: composed again here, as after a change of settings in the pause menu)
        uint64_t compose_up_to = !follow ? (newest_2d != shown ? newest_2d : ~0ull)
                                         : shown == ~0ull && built ? built->vblank : ~0ull;
        if (compose_up_to != ~0ull) snapshots.take(compose_up_to, own_layers);
        if (compose_up_to != ~0ull && own_layers.frame != ~0ull) {
            std::lock_guard<std::mutex> lock(prep.work_mutex());
            composer.compose(own_layers);
            if (!own_layers.sky_pictures.empty()) renderer.add_sky_pictures(own_layers.sky_pictures);
            own_layers.sky_pictures.clear();
            apply_2d(own_layers);
            layers_prep.reset();
            scene_seconds += qpc_seconds() - scene_from;
        }
        if (take) {
            if (built) frame_period = std::clamp(latest->time - built->time, 1.0 / 240, 0.1);
            built_from = built ? built->vblank : ~0ull;
            scene_from = qpc_seconds();
            if (ready) {   // made ready by the preparation thread, with the 2D layers of its vblank
                prep.give_pictures(ready->serial, renderer);
                built_prep = ready;
                scene = &ready->scene;
                // (a frame number going back a long way is the game restarted from a saved state)
                const Layers2D& l = ready->layers;
                if (follow && l.frame != ~0ull && (shown == ~0ull || l.frame > shown || shown - l.frame > 8)) {
                    apply_2d(l);
                    layers_prep = ready;
                }
            } else {
                std::lock_guard<std::mutex> lock(prep.work_mutex());
                builder.set_fov_widened(g_wide_applied);
                builder.set_view_wide(g_opt.max_aspect > 4.0f / 3.0f + 0.01f ? std::max(1.0f, g_wide_view.load()) : 1.0f);
                builder.build(*latest, own_scene);
                built_prep.reset();
                scene = &own_scene;
            }
            scene_seconds += qpc_seconds() - scene_from;
            built = latest;
            renderer.set_scene(scene);
            debug_spot_log(*scene, renderer, built->frame);   // SWT_SPOTLOG (app_debug.cpp)
            debug_film(*built, layers_shown->vram);   // SWT_FILM (app_debug.cpp)
        }
        int y0, y1, tex_dirty_rows = 0;
        if (g_texture_ram.take_dirty(tex_rows, y0, y1)) {
            renderer.upload_texture_rows(tex_rows, y0, y1);
            tex_dirty_rows = y1 - y0;
        }

        bool shot = g_opt.shot_frame && shown != ~0ull && shown >= g_opt.shot_frame;   // --shot N: screenshot and exit
        // A replayed scene is captured after a second on screen, once temporal
        // anti-aliasing (DLAA) has settled
        static uint64_t replay_presents = 0;
        if (shot && !g_opt.replay.empty() && replay_presents++ < 60) shot = false;
        debug_shots(shown, presenter);   // SWT_SHOTS (app_debug.cpp)
        if (shot) {
            presenter.capture_next("out/capture.bmp");
            g_texture_ram.dump("out/texture_ram.bin");
            dump_scene(*scene, layers_shown->back.data(), layers_shown->front.data(), "out/scene.txt");
            if (built && g_opt.replay.empty()) {
                CreateDirectoryA("out/snap", nullptr);
                save_snapshot("out/snap/shot.bin", *built, layers_shown->vram);
            }
        }
        // The game makes ~57 frames per second; in between, the 3D scene is
        // drawn part way from the previous frame to the one built, at shown_time
        // on the game's own evenly spaced timeline
        static const char* fixed_interp = swt_env("SWT_INTERP");   // debugging aid: fixed position, e.g. 0.5
        if ((interpolating || fixed_interp) && built) {
            double now = qpc_seconds();
            double t = std::clamp((shown_time - built->time) / frame_period + 1.0, 0.0, 1.0);
            if (fixed_interp) t = std::clamp(atof(fixed_interp), 0.0, 1.0);
            renderer.set_interpolation(float(t));
            // The back layers move with the 3D when their 2D frames are those
            // of the two 3D frames it goes between
            bool paired = shift_to == built->vblank && shift_from == built_from;
            renderer.set_back_shift(paired ? float(1 - t) : 0.0f);
            if (g_pacing_log) pacing_sample(now, display, built->time - frame_period * (1 - t), *built);
        }
        static int film_presents = 0;
        if (!film.empty() && ++film_presents == 3) {
            char path[64];
            snprintf(path, sizeof(path), "out/film_out/%04zu.bmp", film_pos);
            presenter.capture_next(path);
        }
        // The menus' own backdrop (not the pause menu over the game) covers the
        // whole window: the 3D image under it is not drawn. It was, at the
        // monitor's refresh rate with every effect on, for nobody to see (issue #90)
        const bool menu_covers = frontend.active() && !frontend.over_game() && ui.visible();
        const bool rendered = !menu_covers || dogfight_unveil;
        bool recorded = false;
        presenter.frame([&](VkCommandBuffer cmd, VkImageView view, VkExtent2D extent) {
            recorded = true;
            ++image_id;
            if (rendered) renderer.record(cmd, view, extent, image_id);   // (DOGFIGHT's first frames: under LOADING)
            ui.record(cmd, view, extent, menu_covers);
            if (toast_shown) toast_layer.record(cmd, view, extent);   // over the menus too: their backdrop is opaque
        });
        if (dogfight_unveil) unveil_presents++;
        // A resize can return before the callback and leave last_frame() stale.
        const auto& f = presenter.last_frame();
        if (recorded && presents_csv) {
            presents_csv.row(image_id, f.present_id, rendered && built ? built->frame : 0,
                             rendered ? renderer.scene_serial() : 0, rendered,
                             rendered ? uint32_t(renderer.interpolation() * 1'000'000 + 0.5f) : 0,
                             ns(loop_from), ns(qpc_seconds()), ns(f.fence), ns(f.acquire), ns(f.record),
                             ns(f.present), uint32_t(f.result));
        }
        if (recorded && g_frame_log) {
            double t = interpolating && built ? std::clamp((shown_time - built->time) / frame_period + 1.0, 0.0, 1.0) : 1;
            frame_log("P %llu %.6f %.6f %.6f %.4f %llu %llu %.6f %d %d %.3f %d %.3f %.3f %.3f %.3f %.3f %.6f\n",
                      (unsigned long long)f.present_id, loop_from, display, shown_time, t,
                      (unsigned long long)(built ? built->frame : 0), (unsigned long long)(latest ? latest->frame : 0),
                      latest ? latest->time : 0.0, int(take), int(shown != shown_before), scene_seconds * 1000,
                      tex_dirty_rows, f.fence * 1000, f.acquire * 1000, f.record * 1000, f.present * 1000,
                      (qpc_seconds() - loop_from) * 1000, lateness);
        }
        if (recorded && (g_frame_log || waits_csv) && f.present_id) presented_id = f.present_id;
        if (!film.empty() && film_presents >= 4) {   // next snapshot of the sequence
            film_presents = 0;
            if (++film_pos >= film.size() || !load_snapshot(film[film_pos].c_str())) break;
        }
        if (shot) {
            printf("Capture saved to out/capture.bmp (frame %llu, %zu polygons, %zu of %zu vertices moving)\n",
                   (unsigned long long)shown, scene->polygons, scene->moving, scene->vertices.size());
            break;
        }
        presents++;
        scene_total += scene_seconds;
        ULONGLONG now = GetTickCount64();
        if (now - last_title >= 1000) {
            // Where the time goes, in ms per frame: the game thread (CPU, without
            // its waits), the preparation thread (per game frame), this thread's
            // scene work and command recording, and the time blocked on the GPU
            // and the display (vsync)
            VkPresenter::Timing t = presenter.take_timing();
            uint64_t game_us = g_game_busy_us.exchange(0), game_n = g_game_frames.exchange(0);
            double per = t.frames ? 1000.0 / t.frames : 0;   // seconds summed over the presents -> ms per present
            double game_ms = game_n ? double(game_us) / 1000.0 / double(game_n) : 0;
            double scene_ms = presents ? scene_total * 1000.0 / double(presents) : 0;
            uint64_t prep_total = prep.take_us(), prep_n = prep.take_frames();
            double prep_ms = prep_n ? double(prep_total) / 1000.0 / double(prep_n) : 0;
            char title[256];
            snprintf(title, sizeof(title),
                     "Star Wars Trilogy Native by snicolast - %llu Hz display - frame %llu - %zu polygons | ms/frame: game %.1f, "
                     "prep %.1f, scene %.1f, render %.1f, GPU %.1f",
                     (unsigned long long)(presents * 1000 / (now - last_title)), (unsigned long long)(shown == ~0ull ? 0 : shown),
                     scene->polygons, game_ms, prep_ms, scene_ms, t.record * per, (t.gpu_wait + t.present) * per);
            SetWindowTextA(presenter.hwnd(), title);
            static ULONGLONG last_log = now;
            if (now - last_log >= 5000) {   // the same, in the log, every 5 s
                last_log = now;
                printf("[timing] frame %llu  %zu polygons  ms/frame: game %.2f  prep %.2f  scene %.2f  render %.2f  "
                       "GPU wait %.2f  present %.2f  (%llu Hz display)\n",
                       (unsigned long long)(shown == ~0ull ? 0 : shown), scene->polygons, game_ms, prep_ms, scene_ms, t.record * per,
                       t.gpu_wait * per, t.present * per, (unsigned long long)(presents * 1000 / (now - last_title)));
                fflush(stdout);
            }
            presents = 0;
            scene_total = 0;
            last_title = now;
        }
    }
    // The GPU stopped answering: written down before anything else is asked of it
    const std::string gpu_failure = presenter.failure();
    if (!gpu_failure.empty()) crash_log_write(gpu_failure);
    // Orderly exit: park the game thread, stop the audio, then the video
    stop_threads();
    g_quit = true;
    if (g_opt.replay.empty())
        for (int i = 0; i < 100 && !g_parked; i++) Sleep(10);   // a frame takes ~17 ms; 1 s is plenty
    g_audio.stop();
    stats_save();
    if (r3d_catalog_on()) r3d_catalog_write();   // SWT_MODEL_CATALOG: out/model_catalog.txt
    gun_outputs_end();   // "mame_stop" to the light guns' programs
    fflush(stdout);
    ui.shutdown();
    if (toast_shown) toast_layer.shutdown();
    toast.shutdown();
    frontend.shutdown();
    renderer.shutdown();
    presenter.shutdown();
    g_pads.shutdown();
    if (!gpu_failure.empty())   // (the window is gone: nothing covers it)
        MessageBoxA(nullptr, "The graphics driver stopped answering, and the game had to close. Updating the graphics driver may fix it.\n\n"
                             "The details are in save\\crash.txt, in the game's folder.",
                    "Star Wars Trilogy Native", MB_OK | MB_ICONERROR);
    if (restart) {   // RESTART NOW: the same program, command line and folder, straight to the main menu
        printf("[menu] restarting\n");
        fflush(stdout);
#ifdef _WIN32
        SetEnvironmentVariableA("SWT_RESTARTED", "1");
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = GetCommandLineW();
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else {
            printf("[menu] could not start the game again (%lu)\n", GetLastError());
        }
#else
        setenv("SWT_RESTARTED", "1", 1);
        std::string exe = mac_exe_path();
        execv(exe.c_str(), argv);   // (returns only if it failed)
        printf("[menu] could not start the game again\n");
#endif
    }
    ExitProcess(0);
}
