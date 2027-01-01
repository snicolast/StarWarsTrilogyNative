#include "options.h"

#include <cmath>
#include <cstdlib>
#include <cstring>


namespace {

// One command-line option. value_name is shown in the help; with Optional
// the value may be left out (an argument starting with '-' is not a value)
struct Entry {
    const char* name;         // nullptr: a section title in the help
    const char* value_name;   // nullptr: no value
    const char* help;
    bool optional = false;    // the value may be left out
    bool test = false;        // a test run: the menu is left out
    std::function<void(Options&, const char*)> set;   // value is nullptr when left out
};

using F = float Options::*;
using B = bool Options::*;

Entry section(const char* title) { return {nullptr, nullptr, title, false, false, {}}; }
Entry flag(const char* name, B field, const char* help, bool test = false) {
    return {name, nullptr, help, false, test, [field](Options& o, const char*) { o.*field = true; }};
}
Entry off(const char* name, B field, const char* help) {
    return {name, nullptr, help, false, false, [field](Options& o, const char*) { o.*field = false; }};
}
Entry zero(const char* name, F field, const char* help) {
    return {name, nullptr, help, false, false, [field](Options& o, const char*) { o.*field = 0; }};
}
Entry num(const char* name, int Options::*field, const char* help, bool test = false) {
    return {name, "N", help, false, test, [field](Options& o, const char* v) { o.*field = atoi(v); }};
}
Entry real(const char* name, F field, const char* help) {
    return {name, "F", help, false, false, [field](Options& o, const char* v) { o.*field = float(atof(v)); }};
}
// Strength F after the name, 1 when left out
Entry strength(const char* name, F field, const char* help) {
    return {name, "[F]", help, true, false, [field](Options& o, const char* v) { o.*field = v ? float(atof(v)) : 1; }};
}
Entry text(const char* name, const char* value_name, std::string Options::*field, const char* help, bool test = false) {
    return {name, value_name, help, false, test, [field](Options& o, const char* v) { o.*field = v; }};
}
Entry custom(const char* name, const char* value_name, const char* help, bool test,
             std::function<void(Options&, const char*)> set) {
    return {name, value_name, help, false, test, std::move(set)};
}

// The order is the order of the help
const std::vector<Entry>& table() {
    static const std::vector<Entry> t = {
        section("Run"),
        off("--no-menu", &Options::menu, "straight to the arcade game, no menu (Esc quits)"),
        flag("--headless", &Options::headless, "no window and full speed, with a report at the end", true),
        num("--frames", &Options::frame_limit, "stop after N frames (600 with --headless)", true),
        text("--rom", "ZIP", &Options::rom_zip, "path to swtrilgy.zip (or SWT_ROM_ZIP; by default next to the exe)"),
        text("--data", "DIR", &Options::data_dir, "folder with the ROM already extracted by tools/romtool.py (data)"),
        flag("--boot", &Options::show_boot, "show the power-on screens before the SEGA logo"),
        off("--no-trigger-rumble", &Options::trigger_rumble,
            "no rumble in the triggers of Xbox One / Series pads (they are then read through XInput)"),
        section("Picture"),
        real("--scale", &Options::supersample, "internal 3D resolution multiplied by F (1)"),
        num("--msaa", &Options::msaa, "samples per pixel (4; 1 = no MSAA)"),
        custom("--aa", "msaa|fxaa|dlaa|dlss|dlss_balanced|dlss_performance|dlss_ultra|none",
               "antialiasing: msaa (default), fxaa (cheap, for older cards), dlaa, dlss (quality upscaling), dlss_balanced, "
               "dlss_performance, dlss_ultra (all NVIDIA) or none", false,
               [](Options& o, const char* v) {
                   static const char* const DLSS[5] = {"", "dlss", "dlss_balanced", "dlss_performance", "dlss_ultra"};
                   o.dlss = 0;
                   for (int m = 1; m < 5; m++)
                       if (strcmp(v, DLSS[m]) == 0) o.dlss = m;
                   if (strcmp(v, "dlss_quality") == 0) o.dlss = 1;
                   o.dlaa = o.dlss || strcmp(v, "dlaa") == 0;
                   o.fxaa = strcmp(v, "fxaa") == 0;
                   if (strcmp(v, "none") == 0 || strcmp(v, "off") == 0 || o.fxaa) o.msaa = 1;
               }),
        custom("--dlss-model", "auto|k|m|l", "DLSS's model (preset): auto (K, M for dlss_performance, L for dlss_ultra; "
               "K without FP8, RTX 20/30), k, m or l", false,
               [](Options& o, const char* v) {
                   o.dlss_model = (v[0] == 'k' || v[0] == 'K') ? 1 : (v[0] == 'm' || v[0] == 'M') ? 2
                                  : (v[0] == 'l' || v[0] == 'L') ? 3 : 0;
               }),
        num("--aniso", &Options::aniso, "anisotropic filtering (8; 0 = no mipmaps, original look)"),
        custom("--aspect", "A:B", "widest 3D view: 16:9 (default), 21:9, 32:9, 48:9, 4:3, auto (the window's shape) or a number", false,
               [](Options& o, const char* v) {
                   const char* colon = strchr(v, ':');
                   o.max_aspect = strcmp(v, "auto") == 0 ? 6.0f
                                  : colon            ? float(atof(v) / atof(colon + 1))
                                                     : float(atof(v));
               }),
        real("--light-gain", &Options::light_gain, "multiply the sunlight and the ambient light (1)"),
        strength("--bloom", &Options::bloom, "glow around bright things, strength F (1)"),
        zero("--no-bloom", &Options::bloom, "no glow"),
        strength("--ao", &Options::ao, "ambient occlusion, strength F (1, the maximum)"),
        zero("--no-ao", &Options::ao, "no ambient occlusion"),
        strength("--haze", &Options::haze, "distance haze that hides the draw distance (1)"),
        zero("--no-haze", &Options::haze, "no distance haze"),
        real("--saturation", &Options::saturation, "colour saturation (0.8; 1 = original)"),
        real("--gamma", &Options::gamma, "gamma (1 = original; higher is brighter)"),
        off("--no-sun", &Options::sun, "no sun in the drawn sky"),
        off("--no-shadows", &Options::shadows, "no sun shadows"),
        custom("--rt", "off|shadows|ao", "ray tracing: sun shadows, and ambient occlusion (ao, the default)", false,
               [](Options& o, const char* v) {
                   o.ray_tracing = strcmp(v, "off") == 0 ? 0 : strcmp(v, "shadows") == 0 ? 1 : 2;
               }),
        custom("--no-rt", nullptr, "no ray tracing (as --rt off)", false, [](Options& o, const char*) { o.ray_tracing = 0; }),
        custom("--explosions", "arcade|enhanced", "the arcade's explosions, or new ones with sparks and debris (enhanced, the default; Yavin)", false,
               [](Options& o, const char* v) { o.explosions = strcmp(v, "enhanced") == 0; }),
        off("--no-hdr", &Options::hdr, "clipped lighting like the original"),
        off("--no-sharpen", &Options::sharpen, "no adaptive sharpening of the 3D image"),
        off("--no-interp", &Options::interp, "game frames as they are, not interpolated"),
        custom("--sync-to-monitor", nullptr, "one frame of the game for each refresh of a monitor at about 57.5 Hz, nothing "
               "drawn between them (with vsync)", false,
               [](Options& o, const char*) { o.sync_monitor = true, o.interp = false; }),
        flag("--letterbox", &Options::letterbox, "keep the black bars of the cutscenes"),
        flag("--pixel2d", &Options::pixel_2d, "2D layers without xBR upscaling"),
        flag("--hud-centre", &Options::hud_centre, "the HUD stays in the 4:3 area"),
        section("Sound"),
        real("--volume", &Options::volume, "output gain (5)"),
        real("--music", &Options::music, "music gain (5)"),
        custom("--speakers", "stereo|surround|headphones",
               "stereo (default), 4.0 surround (separate rears) or headphones", false,
               [](Options& o, const char* v) {
                   o.speakers = strcmp(v, "surround") == 0 ? 1 : strcmp(v, "headphones") == 0 ? 2 : 0;
               }),
        num("--rear-boost", &Options::rear_boost, "extra dB on the rear speakers (roars and effects; 6)"),
        off("--linear-samples", &Options::cubic_samples, "linear interpolation of the samples, like the original SCSP"),
        text("--wav", "FILE", &Options::wav_path, "record the sound to a WAV"),
        section("Light guns"),
        num("--outputs-port", &Options::outputs_port,
            "GUN OUTPUTS (light gun recoil for Hook Of The Reaper or QMamehook) on TCP port N, whatever the menu says (8000)"),
        text("--outputs-log", "FILE", &Options::outputs_log, "write every change of GUN OUTPUTS to FILE (frame name = value)"),
        section("Debugging and tests"),
        custom("--shot", "N", "save frame N to out/capture.bmp and the scene to out/scene.txt, then exit", true,
               [](Options& o, const char* v) { o.shot_frame = strtoull(v, nullptr, 10); }),
        text("--replay", "FILE", &Options::replay,
             "show a snapshot (F9) or play back a folder of them (SWT_FILM)", true),
        custom("--view-model", "A,B,...[@YAW[,PITCH]]",
               "those models (hex addresses, out/model_catalog.txt) alone before the camera, turning unless YAW is given", true,
               [](Options& o, const char* v) {
                   o.view_models.clear();
                   o.view_yaw = std::nanf(""), o.view_pitch = 20;
                   const char* at = strchr(v, '@');
                   for (const char* p = v; *p && (!at || p < at);) {
                       char* end = nullptr;
                       uint32_t a = uint32_t(strtoul(p, &end, 16));
                       if (end == p) break;
                       o.view_models.push_back(a);
                       p = *end == ',' ? end + 1 : end;
                   }
                   if (at) sscanf(at + 1, "%f,%f", &o.view_yaw, &o.view_pitch);
               }),
        custom("--auto", "coin@F,start@F", "press buttons on the given frames", true,
               [](Options& o, const char* v) { o.auto_scripts.push_back(v); }),
        custom("--aim", "X,Y", "gun fixed at ADC values X,Y (calibration)", true,
               [](Options& o, const char* v) {
                   o.aim_x = o.aim_y = 128;
                   sscanf(v, "%d,%d", &o.aim_x, &o.aim_y);
                   o.fixed_aim = true;
               }),
        text("--diff", "FN@FRAME", &Options::diff,
             "save the state before and after FN on that frame (tools/diff_unicorn.py)"),
        custom("--trace", "A,B,...", "count the calls to those functions (hex addresses)", false,
               [](Options& o, const char* v) { o.traces.push_back(v); }),
    };
    return t;
}

const Entry* find(const char* name) {
    for (const Entry& e : table())
        if (e.name && strcmp(e.name, name) == 0) return &e;
    return nullptr;
}

}  // namespace

void print_usage(FILE* out) {
    fprintf(out,
            "Usage: StarWarsTrilogy.exe [options]\n"
            "  no options: main menu and a Vulkan window at real speed (Esc pauses,\n"
            "              F11 or Alt+Enter full screen)\n");
    for (const Entry& e : table()) {
        if (!e.name) {
            fprintf(out, "%s:\n", e.help);
            continue;
        }
        std::string left = e.name;
        if (e.value_name) left += std::string(" ") + e.value_name;
        fprintf(out, "  %-28s %s\n", left.c_str(), e.help);
    }
}

bool options_disable_menu(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        const Entry* e = find(argv[i]);
        if (e && e->test) return true;
    }
    return false;
}

bool parse_options(Options& o, int argc, char** argv, int& exit_code) {
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0 || strcmp(a, "/?") == 0) {
            print_usage(stdout);
            exit_code = 0;
            return false;
        }
        const char* next = i + 1 < argc ? argv[i + 1] : nullptr;
        if (const Entry* e = find(a)) {
            if (!e->value_name) {
                e->set(o, nullptr);
            } else if (e->optional) {
                bool given = next && next[0] != '-';
                e->set(o, given ? next : nullptr);
                if (given) i++;
            } else if (next) {
                e->set(o, next);
                i++;
            } else {
                fprintf(stderr, "Missing value for %s\n", a);
                print_usage(stdout);
                exit_code = 1;
                return false;
            }
            continue;
        }
        fprintf(stderr, "Unknown option: %s\n", a);
        print_usage(stdout);
        exit_code = 1;
        return false;
    }
    return true;
}
