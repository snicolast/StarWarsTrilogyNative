// Star Wars Trilogy's own part of the Model 3 board it runs on. The board
// itself (memory, devices, interrupts, the frame's timeline, the game
// thread) is the engine's kit (NicoEngine's model3/board, docs/MODEL3_BOARD.md);
// this is what the kit leaves to the game (model3::BoardGame): the lever's
// force feedback board, the I/O board's ports as this cabinet has them, the
// music board beside the sound board, the widened field of view, the boot
// run through unseen, DOGFIGHT's scene in place of the game's, and the
// debugging aids (--trace, --diff, --frames' report). The game's flow under
// the menu is in game_flow.cpp, the sight's hooks in aim_hooks.cpp; the
// window, the renderer and the menus are in app.cpp; runtime.h is the seam.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <atomic>
#include <mutex>

#include "board.h"
#include "disk_writer.h"
#include "inputs.h"
#include "fns.h"
#include "../dogfight/dogfight.h"
#include "runtime.h"
#include "drive_board.h"
#include "../video/tilegen.h"
#include "../audio/engine_sound.h"
#include "../audio/explosion_sound.h"
#include "options.h"
#include "stats.h"
#include "env_switches.h"
#include "game_flow.h"
#include "telemetry.h"
#include "gun_outputs.h"

extern Options g_opt;   // app.cpp: command line and menu settings

std::map<uint32_t, uint64_t> g_trace_hits;   // function -> hit count

// --diff FN@FRAME: on the first call of FN at or after FRAME, saves the CPU
// state and RAM before and after running it (out/diff_before.bin,
// out/diff_after.bin) plus every device read (out/diff_mmio.bin), then exits.
// tools/diff_unicorn.py replays the call on an independent PowerPC emulator.
uint32_t g_diff_fn = 0xFFFFFFFF;
uint64_t g_diff_frame = 0;
bool g_diff_active = false;
std::vector<uint32_t> g_diff_mmio;   // (address, size, value) triples
void diff_run(Ctx& c, uint32_t fn);

// ---- Shared with the window side (app.cpp): see runtime.h ----
std::vector<uint8_t> g_drive_rom;
std::string g_data_dir = "data";
int g_frame_limit = INT32_MAX;   // --frames; with --headless, 600 by default
bool g_collect_stats = false;    // the run ends with report()
CabinetSound g_sound;
AudioOut g_audio;
AutoInput g_auto;
std::atomic<float> g_wide_view{1.0f}, g_wide_applied{1.0f};   // widescreen culling (runtime.h)
LARGE_INTEGER g_qpf, g_start_time;
// The WARNING notice and the copyright line shown at power-on are run through
// at full speed with nothing on screen: the game appears at the SEGA logo.
std::atomic<bool> g_boot_skip{false};
std::atomic<int> g_arcade_entry{0};
std::atomic<bool> g_skip_attract{false}, g_game_over_menu{false}, g_in_attract{false};
std::atomic<int> g_debug_jump{-1};

double qpc_seconds() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return double(now.QuadPart) / double(freq.QuadPart);
}

// Shared with the game's flow (game_flow.h)
uint64_t g_frame = 0;   // the game's vblanks (the board's)
DriveBoard g_drive;     // force feedback board of the joystick (its own Z80)

namespace {

constexpr double FRAME_HZ = 57.524;   // Model 3 refresh rate

[[noreturn]] void exit_from_game_thread(int code);

// Debugging aid: SWT_MIDILOG=path writes the bytes the game sends to the sound
// board, a line for each frame that has any: the frame, the top state and
// its step, the triggers held (1 the first, 2 the second), then the bytes.
// (To find which commands play which sound: the DOGFIGHT mode sends them itself)
void midi_log(uint8_t v) {
    static FILE* f = getenv("SWT_MIDILOG") ? fopen(getenv("SWT_MIDILOG"), "w") : nullptr;
    static uint64_t frame = ~0ull;
    if (!f) return;
    if (frame != g_frame) {
        frame = g_frame;
        fprintf(f, "\n%llu %u %d %d:", (unsigned long long)g_frame, (unsigned)rd32(0x2210E8), int(int16_t(rd16(0x221136))),
                int(g_inputs.p[0].trigger) | int(g_inputs.p[0].offscreen) << 1);
    }
    fprintf(f, " %02X", v);
    fflush(f);
}

// Dumps the Real3D and 2D layer memories (for the tools: real3d_view.py, tilegen_view.py)
void dump_video_memory() {
    CreateDirectoryA("out", nullptr);   // CreateDirectory does not create the parent
    CreateDirectoryA("out/real3d", nullptr);
    struct Region { uint32_t base, size; const char* name; };
    const Region regions[] = {
        {0x8C000000, 0x01000000, "culling_lo"}, {0x8E000000, 0x01000000, "culling_hi"},
        {0x98000000, 0x01000000, "polygon"},
    };
    std::shared_ptr<const R3DFrameState> latest;
    {
        std::lock_guard<std::mutex> lock(g_r3d_mutex);
        latest = g_r3d_latest;
    }
    for (auto& r : regions) {   // the 3D memories are taken from the last closed frame (consistent state)
        if (!latest) break;
        uint32_t top = 0;
        for (auto& [key, page] : latest->pages)
            if ((key << 16) >= r.base && (key << 16) < r.base + r.size) top = std::max(top, (key << 16) + 0x10000 - r.base);
        if (!top) continue;
        std::vector<uint8_t> buf(top, 0);
        for (auto& [key, page] : latest->pages)
            if ((key << 16) >= r.base && (key << 16) < r.base + top) memcpy(&buf[(key << 16) - r.base], page->data(), 0x10000);
        std::string path = std::string("out/real3d/") + r.name + ".bin";
        if (FILE* f = fopen(path.c_str(), "wb")) { fwrite(buf.data(), 1, buf.size(), f); fclose(f); }
        else fprintf(stderr, "[warning] could not write %s\n", path.c_str());
        printf("  %-12s %08X  %u KB\n", r.name, r.base, top / 1024);
    }
    std::vector<uint8_t> tilegen(0x200000);
    model3::board_read(0xF1000000, tilegen.data(), tilegen.size());
    if (FILE* f = fopen("out/real3d/tilegen.bin", "wb")) { fwrite(tilegen.data(), 1, tilegen.size(), f); fclose(f); }
    printf("  %-12s %08X  %u KB\n", "tilegen", 0xF1000000u, unsigned(tilegen.size() / 1024));
    g_texture_ram.dump("out/real3d/texture_ram.bin");
    printf("  texture_ram  (2048 x 2048, 16 bits)\n");
}

// SWT_TILEGEN_DUMP=first,last,step: the tilegen memory of those frames to
// out/real3d/tilegen_<frame>.bin (to follow the 2D layers during the boot)
constexpr uint32_t TILEGEN_DUMP_SIZE = 0x190000;
void tilegen_dump_frame(uint64_t frame) {
    static int first = -1, last = 0, step = 1;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char* e = swt_env("SWT_TILEGEN_DUMP")) sscanf(e, "%d,%d,%d", &first, &last, &step);
        if (step < 1) step = 1;
    }
    if (first < 0 || frame < uint64_t(first) || frame > uint64_t(last) || (frame - first) % step) return;
    CreateDirectoryA("out", nullptr);
    CreateDirectoryA("out/real3d", nullptr);
    std::vector<uint8_t> buf(TILEGEN_DUMP_SIZE, 0);
    model3::board_read(0xF1000000u, buf.data(), buf.size());
    char path[64];
    snprintf(path, sizeof path, "out/real3d/tilegen_%llu.bin", (unsigned long long)frame);
    if (FILE* f = fopen(path, "wb")) { fwrite(buf.data(), 1, buf.size(), f); fclose(f); }
}

void report() {
    printf("\n================ REPORT ================\n");
    printf("Frames: %llu  cycles: %llu  MSR: %08X\n", (unsigned long long)g_frame,
           (unsigned long long)g_ctx.cycles, g_ctx.msr);
    model3::board_report();
    printf("\nSound: %u notes restarted on stopped voices (they used to be lost)\n", unsigned(Scsp::restarted()));
    g_sound.close_wav();
    if (!g_trace_hits.empty()) {
        printf("\nTraced functions (times called):\n");
        for (auto& [fn, n] : g_trace_hits) printf("  fn_%08X  %llu\n", fn, (unsigned long long)n);
    }
    if (FILE* f = fopen("out/ram.bin", "wb")) {   // for analysis with the tools
        fwrite(g_ram, 1, RAM_SIZE, f);
        fclose(f);
    }
    printf("\nVideo memories dumped to out/real3d/:\n");
    dump_video_memory();
    fflush(stdout);
}

}  // namespace

bool load_rom(const std::string& name, std::vector<uint8_t>& out, bool required) {
    std::string path = g_data_dir + "/" + name;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        if (required) fprintf(stderr, "Cannot find %s (run tools/romtool.py first)\n", path.c_str());
        return false;
    }
    fseek(f, 0, SEEK_END);
    out.resize(ftell(f));
    fseek(f, 0, SEEK_SET);
    fread(out.data(), 1, out.size(), f);
    fclose(f);
    return true;
}

// ---- Differential testing (--diff) ----
void diff_save(const char* path, const Ctx& c, uint32_t fn) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    uint32_t hdr[8] = {0x4C574446 /*LWDF*/, fn, c.cr, c.xer, c.lr, c.ctr, c.msr, c.fpscr};
    fwrite(hdr, 4, 8, f);
    fwrite(c.r, 4, 32, f);
    for (int i = 0; i < 32; i++) fwrite(&c.f[i].u, 8, 1, f);
    uint8_t bank = 0;
    model3::board_read(0xF0100008, &bank, 1);
    fwrite(&bank, 1, 1, f);
    fwrite(g_ram, 1, RAM_SIZE, f);
    fclose(f);
}

void diff_run(Ctx& c, uint32_t fn) {
    if (g_frame < g_diff_frame) return;
    g_diff_active = true;
    model3::board_hold_events(true);   // run the function once, with events held off
    model3::board_log_reads(&g_diff_mmio);
    diff_save("out/diff_before.bin", c, fn);
    for (int i = 0; i < g_fn_count; i++)
        if (g_fn_table[i].addr == fn) {
            g_fn_table[i].fn(c);
            break;
        }
    model3::board_log_reads(nullptr);
    diff_save("out/diff_after.bin", c, fn);
    if (FILE* f = fopen("out/diff_mmio.bin", "wb")) {
        fwrite(g_diff_mmio.data(), 4, g_diff_mmio.size(), f);
        fclose(f);
    }
    printf("diff: fn_%08X at frame %llu saved (%zu device reads)\n", fn,
           (unsigned long long)g_frame, g_diff_mmio.size() / 3);
    exit_from_game_thread(0);
}


// ---- The video: the game's field of view, the boot's screens ----
namespace {

// Star Wars Trilogy culls what is outside its own 4:3 field of view, so a
// widescreen window showed empty sides. Its viewport records (32 of 0x160
// bytes at 0x1E3940; the Real3D viewport node is at +0x40) keep the frustum
// the game culls with: +0x130..+0x13C the left/right plane normals (-sin, cos,
// sin, cos of the half angle), +0x150/+0x154 the left/right tangents (-t, t),
// from which it also builds the node's projection. For full-width viewports the
// horizontal half angle is widened here so the game keeps what the wider view
// shows (and the node too); the scene builder divides the widening back out
// of the projection. Up to 6:1 (WIDESCREEN 48:9, three monitors) = 4.5 times
// 4:3. SWT_NO_WIDE_CULL turns it off
void widen_fov() {
    static const bool off = swt_env_on("SWT_NO_WIDE_CULL");
    // In the lightsaber duels (top state 10..13) only the world's viewports
    // (priority 0) are widened: the player's arms and sabre (priority 1),
    // widened, were dropped by the game now and then (they flickered)
    uint32_t top_state = rd32(0x2210E8);
    static const bool duel_wide = swt_env_on("SWT_DUEL_WIDE_CULL");
    bool duel = swt_playing() && top_state >= 10 && top_state <= 13 && !duel_wide;
    float want = off ? 1.0f : std::clamp(g_wide_view.load(), 1.0f, 4.5f);
    struct Slot { float base = 0, wrote = 0, factor = 1; };
    static Slot slots[32];
    auto rdf = [](uint32_t a) { uint32_t u = rd32(a); float f; memcpy(&f, &u, 4); return f; };
    auto wrf = [](uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(a, u); };
    for (int n = 0; n < 32; n++) {
        uint32_t s = 0x1E3940 + uint32_t(n) * 0x160;
        uint32_t size = rd32(s + 0x40 + 0x14 * 4), pos = rd32(s + 0x40 + 0x1A * 4);
        bool full = (size & 0xFFFF) >= 495 * 4 && (pos & 0xFFFF) < 8;
        if (duel && ((rd32(s + 0x40) >> 3) & 3) != 0) full = false;
        float t = rdf(s + 0x154);
        Slot& sl = slots[n];
        if (t != sl.wrote || t <= 0) sl = {t, 0, 1};   // set (again) by the game
        float f = full && sl.base > 0 && sl.base < 10 ? want : 1.0f;
        if (f == 1 && sl.factor == 1) {   // as the game set it
            sl.wrote = t;
            continue;
        }
        if (f == sl.factor || sl.base <= 0 || sl.base >= 10) continue;
        float tw = sl.base * f, a = std::atan(tw), sn = std::sin(a), cs = std::cos(a);
        wrf(s + 0x130, -sn), wrf(s + 0x134, cs), wrf(s + 0x138, sn), wrf(s + 0x13C, cs);
        wrf(s + 0x150, -tw), wrf(s + 0x154, tw);
        // (not the viewport node copy at +0x40: the Real3D nodes the scene is
        // drawn from keep the 4:3 projection, the renderer widens the view)
        sl.wrote = tw, sl.factor = f;
    }
    g_wide_applied = want;
}


// The SEGA logo is the first boot screen that fills the screen (grey backdrop);
// the ones before it are a few lines of text on black
bool boot_logo_up() {
    static std::vector<uint32_t> back(BACK_W * SCREEN_H), front(SCREEN_W * SCREEN_H), raw(SCREEN_W * SCREEN_H);
    TileGen::compose(g_video_vram.data(), {.back = back.data(), .front = front.data(), .front_raw = raw.data()});
    int lit = 0;
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) {
            uint32_t b = back[y * BACK_W + BACK_MARGIN + x], f = raw[y * SCREEN_W + x];
            lit += ((f >> 24) && (f & 0xFFFFFF)) || ((b >> 24) && (b & 0xFFFFFF));
        }
    return lit * 4 > SCREEN_W * SCREEN_H;
}


ULONGLONG g_boot_ms = GetTickCount64();

// Exit from the game thread itself: nothing else pushes audio, so it is
// stopped here before the process goes away
[[noreturn]] void exit_from_game_thread(int code) {
    disk_flush();   // the EEPROM's last words (written by the disk writer's thread)
    fflush(stdout);
    g_audio.stop();
    ExitProcess(code);
}
}  // namespace

// DOGFIGHT (src/dogfight): its frames, published as the game's are. The set
// is the game's last frame (its Real3D memory: viewports, textures' places,
// the star field); the scene is the simulation's
static void dogfight_publish(double time) {
    auto state = std::make_shared<R3DFrameState>();
    state->time = state->flushed = time;
    state->vblank = g_frame;
    state->extra = dogfight_scene();   // (native_scene, r3d_state.h)
    model3::board_publish(std::move(state));
}

void dogfight_begin() {
    dogfight_reset();
    g_sound.hold_music(dogfight_opening());   // (the music begins when the opening's black lifts)
    g_dogfight = 2;
    dogfight_publish(qpc_seconds());
    printf("[dogfight] flying (frame %llu, %d ships)\n", (unsigned long long)g_frame, dogfight_ships());
    fflush(stdout);
}

// Its sounds are the game's own: the commands the game sends to the sound
// board for each, as seen in a game of Yavin (SWT_MIDILOG): A0, a sound or
// a voice, and how. The player's cannons are A0 23 with 01 and 00 in turn
// (twice each: the four cannons, side by side); what the enemy fighters do
// comes on voices 12 to 22: 0A is a TIE fighter's shot, 02 and 03 are two
// explosions (02 the louder: a kill; 03: a hit on a fighter that takes more)
// and 08 is a shot striking something it does not harm (and the enemy's
// striking the player's shield); all heard by ear. 09, 0B and 0E gave no sound alone.
// SWT_DOGFIGHT_SOUND=laser,hit,kill gives others, each as hex bytes ("" none): to try them out
static void dogfight_sounds(int which) {
    static std::vector<uint8_t> bytes[3];
    static const bool given = [] {
        const char* e = getenv("SWT_DOGFIGHT_SOUND");
        for (int k = 0; e && k < 3; k++) {
            unsigned v;
            int n;
            while (sscanf(e, " %2x%n", &v, &n) == 1) bytes[k].push_back(uint8_t(v)), e += n;
            if (*e == ',') e++;
        }
        return e != nullptr;
    }();
    if (given) {
        for (int k = 0; k < 3; k++)
            if (which >> k & 1)
                for (uint8_t b : bytes[k]) g_sound.midi_write(b);
        return;
    }
    if (which & DOGFIGHT_SOUND_LOCK) {   // (a short chime of the game's, heard as "like a coin going in")
        const uint8_t m[3] = {0xA0, 0x24, 0x10};
        for (uint8_t b : m) g_sound.midi_write(b);
    }
    static unsigned shots = 0, kills = 0, hits = 0, ties = 0;
    if (which & DOGFIGHT_SOUND_TIE) {   // an enemy's shot
        const uint8_t m[3] = {0xA0, uint8_t(0x1C + (ties++ & 3)), 0x0A};
        for (uint8_t b : m) g_sound.midi_write(b);
    }
    // The friends' voices: A0 2E and which line (heard by ear: 17 "thanks, that
    // was too close", 21 "that's it", 33 "... I can't shake him")
    if (which & (DOGFIGHT_VOICE_THANKS | DOGFIGHT_VOICE_CHEER | DOGFIGHT_VOICE_HELP)) {
        const uint8_t m[3] = {0xA0, 0x2E, uint8_t(which & DOGFIGHT_VOICE_THANKS ? 0x17 : which & DOGFIGHT_VOICE_CHEER ? 0x21 : 0x33)};
        for (uint8_t b : m) g_sound.midi_write(b);
    }
    if (which & DOGFIGHT_SOUND_HURT) {   // the player's ship struck: the shield's sound and, with it, the lesser explosion
        const uint8_t m[6] = {0xA0, 0x12, 0x08, 0xA0, 0x13, 0x03};
        for (uint8_t b : m) g_sound.midi_write(b);
    }
    if (which & DOGFIGHT_SOUND_LASER) {
        const uint8_t m[3] = {0xA0, 0x23, uint8_t(shots++ >> 1 & 1 ? 0x00 : 0x01)};
        for (uint8_t b : m) g_sound.midi_write(b);
    }
    if (which & DOGFIGHT_SOUND_KILL) {
        const uint8_t m[3] = {0xA0, uint8_t(0x14 + (kills & 3)), 0x02};
        kills++;
        explosion_sound_loud();   // (heard as a near one, however far: every fall counts)
        for (uint8_t b : m) g_sound.midi_write(b);
    } else if (which & (DOGFIGHT_SOUND_HIT | DOGFIGHT_SOUND_DAMAGE)) {
        const uint8_t m[3] = {0xA0, uint8_t(0x18 + (hits++ & 3)), uint8_t(which & DOGFIGHT_SOUND_DAMAGE ? 0x03 : 0x08)};
        for (uint8_t b : m) g_sound.midi_write(b);
    }
}

// The battle's music: a piece for each round, from the stage's own (the
// one the game began for Yavin) and two more streams of the music board's
// table (Dsb2::play), dealt anew for each run, the first never the piece
// just heard. 3 and 18: two of the table's busiest, steadiest loops (picked
// by measure: loud all through, many onsets a second; not yet by ear).
// SWT_DOGFIGHT_MUSIC=own,3,18 deals others ("own": the stage's own; the
// table's 0 is the Main Title, 1..22 the rest)
static int g_df_song = -1, g_df_piece = -1;   // (the song dealt for and the piece playing; -1 none yet)
static void dogfight_music() {
    static std::vector<int> pool = [] {
        std::vector<int> p;
        const char* e = getenv("SWT_DOGFIGHT_MUSIC");
        if (!e) e = "own,3,18";
        for (const char* c = e; *c;) {
            int v, n = 0;
            if (strncmp(c, "own", 3) == 0) p.push_back(-1), n = 3;
            else if (sscanf(c, "%d%n", &v, &n) == 1 && v >= 0 && v < 23) p.push_back(v);
            c += n ? n : 1;
            while (*c == ',' || *c == ' ') c++;
        }
        if (p.empty()) p.push_back(-1);
        return p;
    }();
    static std::vector<int> order;
    static uint32_t seed = uint32_t(time(nullptr)) ^ uint32_t(GetTickCount64());
    auto deal = [&](size_t n) { seed = seed * 1664525u + 1013904223u; return size_t(seed >> 8) % n; };
    const int now = dogfight_song();
    if (now != g_df_song) {
        if (now == 1 || order.empty()) {   // a new run: the pieces dealt again
            order = pool;
            for (size_t k = order.size(); k > 1; k--) std::swap(order[k - 1], order[deal(k)]);
            if (order.size() > 1 && order[0] == g_df_piece) std::swap(order[0], order[1 + deal(order.size() - 1)]);
        }
        const int piece = now == 0 ? -1 : order[size_t(now - 1) % order.size()];
        if (piece != g_df_piece || now == 1) g_sound.play_music(piece);   // (the same piece again: it plays on, unless a run begins)
        g_df_piece = piece, g_df_song = now;
    }
    g_sound.music_level(dogfight_music_level());
}

void dogfight_run() {
    const double tick = 1.0 / FRAME_HZ;
    double next = qpc_seconds();
    while (g_dogfight == 2 && !g_quit) {
        if (g_hold) {   // the pause menu
            Sleep(4);
            next = qpc_seconds();
            continue;
        }
        double now = qpc_seconds();
        if (now < next) {
            if (next - now > 0.002) Sleep(1);
            continue;
        }
        if (now - next > 0.25) next = now;   // far behind (the window dragged): no catching up
        dogfight_step(float(tick));
        const bool hush = dogfight_hush();   // (shot down: silence after the blasts)
        dogfight_sounds(dogfight_take_sounds());
        dogfight_music();
        g_sound.hold_music(dogfight_opening() || hush);
        g_sound.quiet_loops(hush);   // (the stage's engine hum the game left running)
        if (hush || dogfight_dark() >= 1.0f) engine_sound_off();   // (and on the black: the title, the menus)
        else engine_sound_set(dogfight_speed_part(), dogfight_push());
        model3::board_step_frame();   // the vblank the 2D layers go by, and their copy (blanked while flying: app.cpp, compose_2d)
        g_frame = model3::board_frame();
        dogfight_publish(next);
        next += tick;
        g_sound.run_frame(FRAME_HZ);   // the stage's music plays on
    }
    engine_sound_off();
    g_sound.play_music(-2);   // (the game's music board as it was)
    g_df_song = g_df_piece = -1;
    g_sound.music_level(1.0f);
    g_sound.hold_music(false);
    g_sound.quiet_loops(false);
    printf("[dogfight] left (frame %llu)\n", (unsigned long long)g_frame);
    fflush(stdout);
}

void set_unseen(bool unseen) {
    g_boot_skip = unseen;
    model3::board_set_fast(unseen);   // (and its idle loops skip ahead)
    g_sound.set_dsp_enabled(!unseen);
    g_sound.set_muted(unseen);
}

// ---- This game's part of the board (model3::BoardGame) ----
namespace {

class SwtBoard final : public model3::BoardGame {
public:
    bool read8(uint32_t a, uint8_t& v) override {
        // The I/O board's ports, as the controls stand at the moment they are read
        model3::BoardInputs& in = model3::board_inputs();
        if (a == 0xF0040004) {
            in.system = g_inputs.system_port(false);   // (bank 1, the EEPROM's, is the board's)
        } else if (a == 0xF0040008) {
            in.player[0] = g_inputs.player_port();
        } else if (a == 0xF004000C) {
            v = g_drive.reply();   // the force feedback board's reply
            return true;
        } else if (a == 0xF004003C) {   // ADC: 0 the lever's Y, 1 its X
            in.adc[0] = g_inputs.adc(0);
            in.adc[1] = g_inputs.adc(1);
        }
        return false;
    }
    bool write8(uint32_t a, uint8_t v) override {
        if (a == 0xF0040010) g_drive.command(v);   // command to the force feedback board
        return false;   // (the board keeps the byte, as it does every other)
    }
    void midi(uint8_t v) override {
        midi_log(v);
        gun_outputs_midi(v);   // the weapons' sounds: the shots (GUN OUTPUTS)
        g_sound.midi_write(v);
    }
    void vblank(uint64_t frame) override {
        g_drive.set_stick(uint8_t(g_inputs.p[0].gun_x), uint8_t(g_inputs.p[0].gun_y));
        g_drive.run_frame();
        ffb_frame();
        widen_fov();
        g_frame = frame;
        tilegen_dump_frame(g_frame);
        if (g_frame % 60 == 0) {
            static ULONGLONG last_ms = GetTickCount64();
            ULONGLONG now = GetTickCount64();
            double fps = now > last_ms ? 60000.0 / double(now - last_ms) : 0.0;
            last_ms = now;
            printf("  frame %llu  (pc ~%08X)  %.0f fps\n", (unsigned long long)g_frame, g_ctx.pc_hint, fps);
            fflush(stdout);
        }
        g_auto.apply(g_frame);
        attract_guard_frame();   // before the frame's picture is taken
        g_in_attract = in_attract();
        stats_frame();
        telemetry_frame(g_opt.telemetry);
        gun_outputs_frame();   // the light guns' recoil (GUN OUTPUTS)
    }
    void screen(uint64_t) override {
        bool boot_done = g_arcade_entry ? arcade_entry_frame() : (g_frame % 4 == 0 && boot_logo_up()) || g_frame > 3000;
        if (g_boot_skip && boot_done) {
#ifdef NICO_IN_ENGINE
            // The standalone menu requests PLAY at the logo. A phase selected
            // in the editor takes the same route without showing the logo.
            // debug_jump_frame clears the request on completion or timeout.
            if (g_debug_jump >= 0 && !g_arcade_entry) {
                g_arcade_entry = 1;
                return;
            }
#endif
            set_unseen(false);   // the sound fades in from silence; real-time pacing starts from here
            printf("[boot] start screens skipped in %.1f s (frame %llu)\n",
                   double(GetTickCount64() - g_boot_ms) / 1000.0, (unsigned long long)g_frame);
        }
    }
    void before_pace(uint64_t) override {
        if (g_dogfight == 2 && !g_boot_skip) {   // DOGFIGHT: the game stands still while it is flown
            dogfight_run();
            model3::board_resync();   // carry on at real speed from here, without catching up
        }
    }
    void sound_frame(double frame_hz) override {
        frame_log("G %llu %.6f\n", (unsigned long long)g_frame, qpc_seconds());
        if (g_frame >= uint64_t(g_frame_limit)) {
            report();
            exit_from_game_thread(0);
        }
        double t_sound = qpc_seconds();
        g_sound.run_frame(frame_hz);
        double scsp_ms, dsb_ms;
        uint32_t midi;
        g_sound.frame_times(scsp_ms, dsb_ms, midi);
        frame_log("A %llu %.3f %.3f %.3f %u\n", (unsigned long long)g_frame, (qpc_seconds() - t_sound) * 1000, scsp_ms, dsb_ms, midi);
    }
    void entered(Ctx& c, uint32_t fn) override {
        stats_enter(c, fn);
        if (fn == g_diff_fn && !g_diff_active) {
            diff_run(c, fn);
            return;
        }
        auto it = g_trace_hits.find(fn);
        if (it == g_trace_hits.end()) return;   // filter collision
        if (++it->second > 3) return;            // full detail only for the first 3
        printf("[trace] fn_%08X lr=%08X\n", fn, c.lr);
        for (int i = 0; i < 32; i++) printf("  r%-2d=%08X%s", i, c.r[i], i % 4 == 3 ? "\n" : "");
        for (int i = 3; i <= 10; i++) {
            uint32_t p = c.r[i];
            if (p < RAM_SIZE - 32 || p >= 0xFF000000) {
                printf("  [r%d]:", i);
                for (int k = 0; k < 8; k++) printf(" %08X", rd32(p + 4 * k));
                printf("\n");
            }
        }
    }
};
SwtBoard g_board;

}  // namespace

void board_setup() {
    model3::BoardConfig config;   // Step 2.1, a PowerPC 603ev at 166 MHz
    // The security board (315-5881 crypto chip) at 0xF01A0000: the game reads
    // 112 bytes through it and compares them with its copyright text at RAM
    // 0x1B1E80 ("===== STAR WARS =====..."); a mismatch prints "not correct"
    // and a screen of numbers (fn_000A3600). The board hands back that text
    config.security_text = 0x1B1E80;
    config.security_words = 0x38;
    config.frame_hz = FRAME_HZ;
    model3::board_init(config, {}, &g_board, "");   // (the ROMs: board_roms(), loaded by main(); the EEPROM: save/)
    g_realtime = false;   // (at full speed, as --headless runs, until the window asks for real time)
}

DWORD WINAPI game_thread(LPVOID) {
    g_drive.init(g_drive_rom);
    if (g_drive_rom.empty()) printf("No force feedback board program (epr-21119): the game will stop at FAILED FEEDBACK LEVER\n");
    // Test switches left set in the console (set SWT_...=1) change the game
    // in ways that look like bugs later on: listed, so a log shows them
    swt_env_log();
    printf("Running the boot code from 0xFFF00100...\n");
    model3::board_run();
    printf("The main program returned (unexpected)\n");
    report();
    return 0;
}
