// Keyboard, mouse and gamepads, and where they aim (moved from app.cpp)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

#include "../dogfight/dogfight.h"
#include "gamepad.h"
#include "inputs.h"
#include "key_bindings.h"
#include "settings.h"   // NicoEngine's pad_style (its frame/): BUTTON PROMPTS
#include "options.h"
#include "mouse_confine.h"
#include "runtime.h"
#include "../video/r3d_renderer.h"
#include "../video/r3d_scene.h"
#include "../video/tilegen.h"

#include "app_internal.h"
#include "ppc_rt.h"
#include "env_switches.h"

// Keyboard and mouse (only while the window is active):
//   5 = coin, 1 = start, mouse = the lever (left button fires, right is the
//   second trigger), 6 / 2 = the second coin slot and start, F2 = test, F3 = service
keys::Table g_keys = {};      // OPTIONS > GUNS > KEYS (save/controls.ini, app.cpp): besides the keys below
flight::Bindings g_flight;    // OPTIONS > CONTROLS > DOGFIGHT (save/dogfight_controls.ini, app.cpp): DOGFIGHT's own axes and buttons
bool g_menu_open = false;     // a menu has the controls
bool g_block_buttons = false; // after a menu closes: buttons ignored until released
static int g_p1_pad = -1;            // the gamepad aiming for player 1; -1: the mouse (whichever moved last)

bool g_pointer_sight = true;   // Star Wars Trilogy: the game's sight goes where the mouse / light gun points
static const bool g_narrow_aim = swt_env_on("SWT_NARROW_AIM");   // the lever over the 4:3 area only
void pointer_sight(float gx, float gy, float& fx, float& fy);

// Window pixels -> fraction of the 4:3 game screen (accounting for the black bars)
static void aim_at(HWND hwnd, POINT pt) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    ScreenLayout lay = compute_layout(float(rc.right), float(rc.bottom), g_opt.max_aspect);
    if (g_pointer_sight && !g_narrow_aim) {
        // The lever is set so that the game's sight lands under the pointer
        // (a light gun such as a Sinden shoots where it points)
        float fx, fy;
        pointer_sight((pt.x - lay.ox) / lay.scale - lay.game_x0, (pt.y - lay.oy) / lay.scale, fx, fy);
        set_player_aim(0, fx, fy);
        return;
    }
    // The lever's whole travel spans the whole (wider) view once the sight's
    // yaw is widened (rt_aim_yaw); SWT_NARROW_AIM: the original 4:3 area only
    float x = g_narrow_aim ? (pt.x - lay.ox - lay.game_x0 * lay.scale) / (SCREEN_W * lay.scale)
                           : (pt.x - lay.ox) / (lay.view_w * lay.scale);
    float y = (pt.y - lay.oy) / (SCREEN_H * lay.scale);
    set_player_aim(0, x, y);
}

void poll_keyboard_mouse(HWND hwnd) {
    // Scripted input (--auto) takes over the controls
    if (GetForegroundWindow() != hwnd || !g_auto.events.empty() || g_arcade_entry) {
        if (g_auto.events.empty() && !g_arcade_entry)   // in the background: no gun stays held
            for (PlayerInputs& pl : g_inputs.p) pl.trigger = pl.offscreen = pl.event = false;
        mouse_confine::update(hwnd, false);
        return;
    }
    // (DOGFIGHT too: a click outside the window, on another monitor, took the
    // focus away, and with it the controls)
    mouse_confine::update(hwnd, (g_pointer_sight && g_p1_pad < 0 && !g_menu_open) || g_dogfight == 2);
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (g_menu_open) {
        g_inputs.test = g_inputs.service = false;
        for (PlayerInputs& pl : g_inputs.p) pl.coin = pl.start = pl.trigger = pl.offscreen = pl.event = false;
        return;
    }
    PlayerInputs& p1 = g_inputs.p[0];
    p1.coin = down('5');
    p1.start = down('1');
    g_inputs.p[1].coin = down('6');
    g_inputs.p[1].start = down('2');
    g_inputs.test = down(VK_F2);
    g_inputs.service = down(VK_F3);
    POINT cursor;
    GetCursorPos(&cursor);
    static POINT last_cursor{-100000, -100000};
    if (cursor.x != last_cursor.x || cursor.y != last_cursor.y) g_p1_pad = -1;   // the mouse moved: it aims again
    last_cursor = cursor;
    p1.trigger = down(VK_LBUTTON);
    p1.offscreen = down(VK_RBUTTON);
    POINT pt;
    GetCursorPos(&pt);
    ScreenToClient(hwnd, &pt);
    if (g_p1_pad < 0) aim_at(hwnd, pt);
    // Arrow keys: the lever at full tilt; Space / Ctrl are the triggers, E or
    // the middle mouse button the EVENT button
    p1.event = down('E') || down(VK_MBUTTON);
    int kx = down(VK_RIGHT) - down(VK_LEFT), ky = down(VK_DOWN) - down(VK_UP);
    if (kx || ky) set_player_aim(0, 0.5f + 0.5f * kx, 0.5f + 0.5f * ky);
    if (down(VK_SPACE)) p1.trigger = true;
    if (down(VK_CONTROL)) p1.offscreen = true;
    // The player's own keys and buttons (KEYS): a joystick's, the pads', the keyboard's
    {
        const std::vector<nico::Joystick>& sticks = g_pads.joysticks();
        if (keys::held(g_keys, keys::COIN, sticks)) p1.coin = true;   // (atomic: no |=)
        if (keys::held(g_keys, keys::START, sticks)) p1.start = true;
        if (keys::held(g_keys, keys::EVENT, sticks)) p1.event = true;
        if (keys::held(g_keys, keys::FIRE, sticks)) p1.trigger = true;
        if (keys::held(g_keys, keys::FIRE2, sticks)) p1.offscreen = true;
    }
    if (g_block_buttons) {   // the click that closed the menu does not fire
        bool held = false;
        for (PlayerInputs& pl : g_inputs.p) held |= pl.trigger || pl.offscreen;
        if (held) for (PlayerInputs& pl : g_inputs.p) pl.trigger = pl.offscreen = pl.event = false;
        else g_block_buttons = false;
    }
}

// Gamepads (gamepad.h), after the keyboard and mouse: their buttons are added
// to player 1's (the game has one lever). Every pad shares player 1 with the
// mouse, and whichever moved last aims: a cabinet's yoke works next to a
// second USB board for coin and EVENT, whichever of the two Windows lists
// first (issue #125). START joins the game, takes player 1's sight from the
// mouse or, pressed by the pad that plays, pauses it; BACK pauses. Returns true when a pad asks for the pause menu.
Gamepads g_pads;
GamepadSettings g_pad_settings;

// The aim assist's targets: a box around each enemy the game placed on
// screen, from the point it stands on up the body, sized with its distance.
// In world units (SWT_AIM_BOX=up,half_width,half_height to try others)
// Star Wars Trilogy: the targets come from the 3D scene. The enemies are
// drawn in their own full-screen viewport (not the world's): the models of
// 100 polygons or more there (TIE fighters, walkers; the small ones are
// lasers, sparks and debris). Screen positions in Model 3 pixels
struct SceneTargets {
    std::vector<std::array<float, 3>> enemies;   // x, y, half size
    float sight_x = 0, sight_y = 0;
    bool sight = false;
    int kind = 0;   // which sight: 0 space (turned by the lever, 1000 units away), 1 the snow's, 2 Hoth base's
    float lever_x = 0.5f, lever_y = 0.5f;   // player 1's aim (lever 0..1) when the frame was made
    uint32_t serial = 0;                    // one more each game frame
};
static std::mutex g_scene_targets_mutex;
static SceneTargets g_scene_targets;

// The lever's curve: set_player_aim's 0..255 goes through the game's
// calibration (struct 0x221520: x max +0x10, min +0x12, centre +0x14; y the
// odd bytes) and its table (pointer at +0x08 / +0x0C, one 256-byte table of
// signed steps in ROM at 0x1884A8 for both axes: a dead zone of 11 in the
// middle, gentle near it and at the ends, steeper between), and the sight
// moves with the step. Here: the step for each lever value, negated so it
// grows with the lever (-127..128); false while the game has not set it up
static bool lever_steps(int axis, float (&out)[256]) {
    const uint32_t cal = 0x221520;
    uint32_t table = rd32(cal + (axis ? 0x0C : 0x08));
    if (table == 0 || table > RAM_SIZE - 256) return false;
    int hi = rd8(cal + 0x10 + axis), lo = rd8(cal + 0x12 + axis), c = rd8(cal + 0x14 + axis);
    if (!(lo < c && c < hi)) return false;
    for (int v = 0; v < 256; v++) {   // fn_00004120
        int idx = v < c ? (std::max(v, lo) - lo) * 127 / (c - lo) : (std::min(v, hi) - c) * 127 / (hi - c) + 128;
        out[v] = -float(int8_t(rd8(table + uint32_t(idx))));
        if (v > 0 && out[v] < out[v - 1]) return false;   // not the table expected
    }
    return true;
}

// The lever (0..1) that puts the step at `step` (-127..128), the curve read backwards
static float lever_for_step(const float (&steps)[256], float step) {
    if (step <= steps[0]) return 0.0f;
    if (step >= steps[255]) return 1.0f;
    int a = 0, b = 255;   // the last value below the step, the first above it
    while (a < 255 && steps[a + 1] < step) a++;
    while (b > 0 && steps[b - 1] > step) b--;
    float v = b - a <= 1 ? float(a) + (step - steps[a]) / std::max(steps[b] - steps[a], 1e-3f)
              : a < 128 && b > 128 ? 128.0f              // the dead zone: the lever's middle
                                   : 0.5f * float(a + b);   // another flat run: its middle
    return std::clamp(0.5f + (v - 128.0f) / 255.0f, 0.0f, 1.0f);   // set_player_aim's 128 + (x - 0.5) * 255
}

// The pointer at game pixels gx, gy (Model 3 pixels from the 4:3 area's
// corner; beyond 0..496 in the wider view) -> the lever (0..1) that puts the
// game's sight there (a light gun such as a Sinden shoots where it points).
// The model: at full tilt the sight is `reach` pixels from the middle; on
// the ground (Hoth, Endor) it moves with the lever's step, reaching the
// sides of the view (the snow; Hoth base's goes 244.8 / 248 of it, 188.8 /
// 192 down: fn_000E2998's multipliers; measured, within 2 px); in space
// its yaw and pitch do (28 and 21 per step, 0x10000 = 360 degrees) through a
// projection of 22.5 degrees each side (x; y measured: tan 0.314), short of
// the edges (Yavin measured, within 2 px). x spans the widened view (the hooks widen the sight with it).
// What the real sight differs from it (other stages, the camera) is measured
// on the frames it is found, once the pointer holds still (it trails the
// lever), as a gain away from the middle and an offset near it, both kept
// within a share of the reach so a wrong reading cannot throw the sight
// across a wide screen (issue #150: fixed pixel limits, too small at 21:9).
// Without the sight (a cutscene) the model alone aims
void pointer_sight(float gx, float gy, float& fx, float& fy) {
    struct Axis { float gain = 1, bias = 0; };
    static Axis axes[2];
    static int kind = 0;   // the last sight found (SceneTargets::kind)
    static uint32_t serial = 0;
    static double seen_at = 0;
    SceneTargets t;
    {
        std::lock_guard<std::mutex> lock(g_scene_targets_mutex);
        t.sight = g_scene_targets.sight, t.kind = g_scene_targets.kind;
        t.sight_x = g_scene_targets.sight_x, t.sight_y = g_scene_targets.sight_y;
        t.lever_x = g_scene_targets.lever_x, t.lever_y = g_scene_targets.lever_y;
        t.serial = g_scene_targets.serial;
    }
    if (t.sight) kind = t.kind;
    const bool angular = kind == 0;
    const float wide = std::clamp(g_wide_applied.load(), 1.0f, 3.0f);
    constexpr double UNIT = 6.283185307179586 / 65536.0;
    const double tan_max[2] = {std::tan(128 * 28 * UNIT), std::tan(128 * 21 * UNIT)};
    const double tan_view[2] = {0.41421356, 0.314};
    float steps[2][256];
    for (int a = 0; a < 2; a++)
        if (!lever_steps(a, steps[a]))
            for (int v = 0; v < 256; v++) steps[a][v] = float(v - 128);   // straight until the game sets its table up
    // The sight's distance from the middle (pixels) at a step, without the
    // measured gain, and its inverse
    auto reach = [&](int a) {
        float r = float((a ? SCREEN_H : SCREEN_W * wide) / 2 * sight_reach(a));
        if (kind == 2) r *= a ? 188.8f / 192 : 244.8f / 248;
        return angular ? float(r * tan_max[a] / tan_view[a]) : r;
    };
    auto offset_at = [&](int a, float step) {
        float u = std::clamp(step / 128.0f, -1.0f, 1.0f);
        return reach(a) * (angular ? float(std::tan(u * std::atan(tan_max[a])) / tan_max[a]) : u);
    };
    auto step_for = [&](int a, float offset) {
        float u = std::clamp(offset / reach(a), -1.0f, 1.0f);
        return 128.0f * (angular ? float(std::atan(u * tan_max[a]) / std::atan(tan_max[a])) : u);
    };
    auto step_at = [&](int a, float lever) {   // the step the lever gave
        float v = std::clamp(128 + (lever - 0.5f) * 255, 0.0f, 255.0f);
        int i = std::min(int(v), 254);
        return steps[a][i] + (v - i) * (steps[a][i + 1] - steps[a][i]);
    };
    double now = qpc_seconds();
    static float last_fx = -1, last_fy = -1;
    static double still_since = 0;
    if (t.serial != serial) {
        serial = t.serial;
        if (t.sight && now - still_since > 0.25) {
            const float lever[2] = {t.lever_x, t.lever_y}, seen[2] = {t.sight_x - SCREEN_W / 2, t.sight_y - SCREEN_H / 2};
            for (int a = 0; a < 2; a++) {
                Axis& ax = axes[a];
                float r = reach(a), model = offset_at(a, step_at(a, lever[a]));
                float e = seen[a] - (ax.bias + ax.gain * model);
                // Small steps, a dead band (the lever also moves the ship, in
                // the trench the whole view: a correction that never rests
                // would shake the picture), readings far off left out
                if (std::fabs(e) < 2.0f || std::fabs(e) > 0.2f * r) continue;
                if (std::fabs(model) > 0.3f * r)
                    ax.gain = std::clamp(ax.gain + 0.12f * e / model, 0.8f, 1.25f);
                else
                    ax.bias = std::clamp(ax.bias + 0.12f * e, -0.08f * r, 0.08f * r);
            }
            seen_at = now;
        } else if (!t.sight && now - seen_at > 1.0) {   // no sight for a while: back to the model
            for (Axis& ax : axes) ax.bias *= 0.95f, ax.gain += (1.0f - ax.gain) * 0.05f;
        }
    }
    const float want[2] = {gx - SCREEN_W / 2, gy - SCREEN_H / 2};
    float f[2];
    for (int a = 0; a < 2; a++) f[a] = lever_for_step(steps[a], step_for(a, (want[a] - axes[a].bias) / axes[a].gain));
    fx = f[0], fy = f[1];
    if (std::fabs(fx - last_fx) > 0.004f || std::fabs(fy - last_fy) > 0.004f) {
        still_since = now;
        last_fx = fx, last_fy = fy;
    }
    static const bool log = swt_env_on("SWT_GUN_LOG");
    static double logged = 0;
    if (log && now - logged > 0.25) {
        logged = now;
        printf("[gun] pointer %.1f %.1f  sight %s%s %.1f %.1f  gain %.3f %.3f  bias %.1f %.1f  lever %.3f %.3f\n", gx, gy,
               t.sight ? "yes" : "no", angular ? " (space)" : "", t.sight_x, t.sight_y, axes[0].gain, axes[1].gain, axes[0].bias,
               axes[1].bias, fx, fy);
    }
}

void collect_scene_targets(const R3DSceneBuilder& builder, R3DScene& scene) {
    static float radius = swt_env("SWT_AIM_RADIUS") ? float(atof(swt_env("SWT_AIM_RADIUS"))) : 5.0f;   // world units
    static const bool space_only = swt_env_on("SWT_SPACE_AIM_ONLY");
    static std::vector<uint32_t> sight_models;   // the models seen as the sight (its parts, each stage's)
    struct SightPart { uint32_t model; float x, y; const R3DViewport* vp; };
    std::vector<SightPart> sight_parts;   // this frame's models where the sight is drawn
    const R3DViewport* sight_vp = nullptr;
    SceneTargets t;
    int top = scene.viewports.empty() ? 0 : scene.viewports.back().priority;
    int low = scene.viewports.empty() ? 0 : scene.viewports.front().priority;
    const R3DViewport* world = nullptr;
    for (const R3DViewport& v : scene.viewports)
        if (v.world) world = &v;
    bool space = world && world->space;
    // On the ground (Hoth) the world viewport holds the terrain, and the
    // walkers are drawn in another viewport sharing its priority and
    // projection: each model of 100 polygons or more there is a target, boxed
    // by its own vertices on screen (the walkers are tall: their origin is at
    // their feet). Models that cover half the screen or reach behind the
    // camera are terrain pieces
    bool ground = world && !world->space && !space_only;
    auto project = [](const R3DViewport& v, const float* p, float& sx, float& sy) {
        const float* m = v.proj;
        float cw = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
        if (cw < 1.0f) return false;
        sx = v.x + ((m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12]) / cw + 1) / 2 * v.w;
        sy = v.y + ((m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]) / cw + 1) / 2 * v.h;
        return true;
    };
    for (const R3DViewport& v : scene.viewports) {
        if (v.x > 0.5f || v.w < SCREEN_W - 0.5f || v.build_index >= builder.instances().size()) continue;
        const float* m = v.proj;
        bool ground_targets = ground && v.shares_world && !v.world && v.priority == world->priority;
        for (const R3DInstance& in : builder.instances()[v.build_index]) {
            const float* p = in.origin;
            float cw = m[11] * p[2];   // = -z
            if (cw < 1.0f) continue;
            float sx = v.x + ((m[0] * p[0] + m[8] * p[2]) / cw + 1) / 2 * v.w;
            float sy = v.y + ((m[5] * p[1] + m[9] * p[2]) / cw + 1) / 2 * v.h;
            // The game's sight: 1000 units from the camera in the top
            // viewport in space (turned with the lever's yaw and pitch: its
            // depth alone falls short of 1000 away from the middle), 200
            // units ahead in a viewport under the HUD on the snow, 128 ahead
            // in the top viewport in Hoth's base (moved sideways there)
            // (never in the world or beside it: a piece of the Death Star's
            // trench 1000 units ahead was once taken for it)
            auto at = [&](float d, float tol) { return std::fabs(p[2] + d) < tol; };
            const float dist = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            auto sight_depth = [&](float tol) {
                return (p[2] < 0 && std::fabs(dist - 1000) < tol) || (ground && (at(200, tol) || at(128, tol)));
            };
            // (its other looks too, near it in its viewport: when a shot hits,
            // yellow and red rings are drawn with it, made smaller as well)
            bool hud = v.priority > low && !v.world && !v.shares_world;
            if (hud && in.polygons >= 4 && sight_depth(40.0f)) sight_parts.push_back({in.model, sx, sy, &v});
            if (hud && in.polygons >= 30 && !t.sight && sight_depth(2.0f)) {
                t.sight_x = sx, t.sight_y = sy, t.sight = true;
                t.kind = std::fabs(dist - 1000) < 2.0f ? 0 : at(128, 2.0f) ? 2 : 1;
                sight_vp = &v;
            } else if (space && !(v.world && !v.space) && v.priority < top && in.polygons >= 100 && sx > -SCREEN_W && sx < 2 * SCREEN_W &&
                       sy > -SCREEN_H && sy < 2 * SCREEN_H) {
                t.enemies.push_back({sx, sy, radius * std::fabs(m[0]) * v.w / 2 / cw});
            } else if (ground_targets && in.polygons >= 100) {
                float b[4] = {1e9f, 1e9f, -1e9f, -1e9f};
                bool ok = in.opaque[1] > in.opaque[0];
                for (uint32_t i = in.opaque[0]; ok && i < in.opaque[1]; i++) {
                    float x, y;
                    if (!project(v, scene.vertices[v.opaque_first + i].pos, x, y)) ok = false;
                    else b[0] = std::min(b[0], x), b[1] = std::min(b[1], y), b[2] = std::max(b[2], x), b[3] = std::max(b[3], y);
                }
                if (!ok || b[2] - b[0] > 0.5f * SCREEN_W || b[3] - b[1] > 0.5f * SCREEN_H || b[2] < 0 || b[0] > SCREEN_W ||
                    b[3] < 0 || b[1] > SCREEN_H)
                    continue;
                // the body, not the legs: the upper part of the box
                float cx = (b[0] + b[2]) / 2, cy = b[1] + (b[3] - b[1]) * 0.35f;
                t.enemies.push_back({cx, cy, std::max(b[2] - b[0], b[3] - b[1]) * 0.3f});
            }
        }
    }
    if (!t.sight && !space) t.enemies.clear();   // without the sight the walkers cannot be placed
    // The models of the sight learned: those round the sight, on screen (not
    // a stray model). When a shot hits, the sight is drawn bigger and a little
    // farther (not found then): round where it was a moment before
    static float last_x = 0, last_y = 0;
    static int last_prio = -1;
    static uint64_t last_seen = 0, frames = 0;
    frames++;
    if (t.sight) last_x = t.sight_x, last_y = t.sight_y, last_prio = sight_vp->priority, last_seen = frames;
    bool near_known = t.sight || (last_prio >= 0 && frames - last_seen < 60);
    for (const SightPart& sp : sight_parts) {
        if (!near_known || sp.vp->priority != last_prio || std::fabs(sp.x - last_x) > 100 || std::fabs(sp.y - last_y) > 100) continue;
        if (sp.x < -SCREEN_W * 0.5f || sp.x > SCREEN_W * 1.5f || sp.y < 0 || sp.y > SCREEN_H) continue;
        if (std::find(sight_models.begin(), sight_models.end(), sp.model) != sight_models.end()) continue;
        if (sight_models.size() >= 24) sight_models.erase(sight_models.begin());
        sight_models.push_back(sp.model);
    }
    // The sight drawn smaller (or bigger) round its centre: every copy of the
    // models found as the sight (also in a frame where it is not found, or
    // it would flick between the two sizes)
    float k = g_sight_scale;
    if (std::fabs(k - 1.0f) > 0.01f && !sight_models.empty())
        for (const R3DViewport& v : scene.viewports) {
            if (v.priority <= low || v.world || v.shares_world || v.build_index >= builder.instances().size()) continue;
            for (const R3DInstance& in : builder.instances()[v.build_index]) {
                if (std::find(sight_models.begin(), sight_models.end(), in.model) == sight_models.end()) continue;
                // Round the middle of its own vertices (not the model's origin:
                // a part placed from the middle of the screen would be pulled
                // in towards it, and the sight not reach the sides), and the
                // previous frame's place too (where the images between two game
                // frames are drawn from), or it pulsed between the two sizes
                auto shrink = [&](uint32_t first, uint32_t from, uint32_t to) {
                    double c[3] = {0, 0, 0}, cp[3] = {0, 0, 0};
                    uint32_t n = 0;
                    for (uint32_t i = from; i < to && first + i < scene.vertices.size(); i++, n++)
                        for (int a = 0; a < 3; a++) c[a] += scene.vertices[first + i].pos[a], cp[a] += scene.vertices[first + i].prev[a];
                    if (!n) return;
                    for (uint32_t i = from; i < to && first + i < scene.vertices.size(); i++) {
                        R3DVertex& vx = scene.vertices[first + i];
                        for (int a = 0; a < 3; a++) {
                            float m = float(c[a] / n), mp = float(cp[a] / n);
                            vx.pos[a] = m + (vx.pos[a] - m) * k;
                            vx.prev[a] = mp + (vx.prev[a] - mp) * k;
                        }
                    }
                };
                shrink(v.opaque_first, in.opaque[0], in.opaque[1]);
                shrink(v.trans_first, in.trans[0], in.trans[1]);
            }
        }
    PlayerAim aim = player_aim(0);
    t.lever_x = aim.x, t.lever_y = aim.y;
    std::lock_guard<std::mutex> lock(g_scene_targets_mutex);
    t.serial = g_scene_targets.serial + 1;
    g_scene_targets = std::move(t);
}

static void past_dead_band(float& x, float& y, bool to_lever);

static std::vector<AimTarget> aim_targets() {
    // The pad moves the lever (aim 0..1), and the lever moves the game's
    // sight over about 80% of the screen: each enemy is placed where the
    // aim has to go for the sight to reach it
    constexpr float K = 1.2f;
    SceneTargets t;
    {
        std::lock_guard<std::mutex> lock(g_scene_targets_mutex);
        t = g_scene_targets;
    }
    // The lever's x spans the wider view in widescreen (rt_aim_yaw)
    const float kx = K / (g_narrow_aim ? 1.0f : std::clamp(g_wide_applied.load(), 1.0f, 3.0f));
    PlayerAim a = player_aim(0);
    // (a pad's sight past the game's dead band: the targets where its own sight has to go)
    if (g_p1_pad >= 0 && g_pads.pad(g_p1_pad).sight_aim) past_dead_band(a.x, a.y, false);
    float ax = a.x * SCREEN_W, ay = a.y * SCREEN_H;
    float sx = t.sight ? t.sight_x : ax, sy = t.sight ? t.sight_y : ay;
    std::vector<AimTarget> out;
    for (const auto& e : t.enemies) {
        float x = ax + (e[0] - sx) * kx, y = ay + (e[1] - sy) * K, h = std::max(e[2], 4.0f);
        out.push_back({(x - h * kx) / SCREEN_W, (y - h * K) / SCREEN_H, (x + h * kx) / SCREEN_W, (y + h * K) / SCREEN_H});
    }
    return out;
}

// DOGFIGHT's controls: left stick (or a flight stick, the arrow keys, or the
// mouse away from the middle of the window when there is no pad) pitch and
// yaw, right stick's x (the twist, A / D) roll, the shoulder buttons (W / S) faster
// and slower, a flight stick's own lever the throttle itself; the cannons on
// the right trigger, a flight stick's trigger, the space bar or the mouse (A
// only goes on from the tutorial's cards and answers its question);
// the target lock on X, a flight stick's second button, T or the right mouse
// button; the cockpit shown or hidden on Y, the stick's third button or C;
// the braking turn on the left trigger, the stick's fourth button or Shift.
// The player's own axes and buttons (OPTIONS > CONTROLS > DOGFIGHT,
// g_flight) are added to these; a device whose axes they name gives only
// those axes (its usual ones off), a joystick whose buttons they name only
// those buttons; a pad's buttons stay as they are (its menus' too)
// DOGFIGHT's rumble on the pad being flown with: each event a kick of its
// own on the big (low) and small (high) motors and the triggers' for a
// moment, the strongest of those still going at each poll, over a steady
// hum while the braking turn is held or the engines push hard
static void dogfight_rumble(int pad, bool live) {
    struct Kick { float low, high, left, right, seconds; };
    static float low_k = 0, high_k = 0, left_k = 0, right_k = 0;   // the kicks still going ...
    static double until_k[4] = {};                                // ... and until when, each motor
    static bool sent = false;
    const int feel = dogfight_take_feel();
    const double now = qpc_seconds();
    if (!live || pad < 0) {
        if (sent && pad >= 0) g_pads.rumble(pad, 0, 0, 0), g_pads.rumble_triggers(pad, 0, 0, 0);
        sent = false, low_k = high_k = left_k = right_k = 0;
        return;
    }
    static const struct { int bit; Kick k; } KICKS[] = {
        {DOGFIGHT_FEEL_SHOT, {0.00f, 0.22f, 0.00f, 0.45f, 0.06f}},   // a bolt: a tick, the right trigger's buzz
        {DOGFIGHT_FEEL_HIT, {0.10f, 0.25f, 0.00f, 0.00f, 0.05f}},    // it struck
        {DOGFIGHT_FEEL_LOCK, {0.00f, 0.30f, 0.00f, 0.00f, 0.05f}},   // the lock took one
        {DOGFIGHT_FEEL_NEAR, {0.45f, 0.20f, 0.00f, 0.00f, 0.22f}},   // a blast close by
        {DOGFIGHT_FEEL_KILL, {0.65f, 0.35f, 0.00f, 0.00f, 0.20f}},   // shot down: a thump
        {DOGFIGHT_FEEL_HOT, {0.55f, 0.45f, 0.00f, 1.00f, 0.32f}},    // the cannons overheated: the trigger jams
        {DOGFIGHT_FEEL_HURT, {0.95f, 0.70f, 0.60f, 0.60f, 0.28f}},   // hit
        {DOGFIGHT_FEEL_DOWN, {1.00f, 1.00f, 1.00f, 1.00f, 0.45f}},   // the ship blowing up
    };
    float* k[4] = {&low_k, &high_k, &left_k, &right_k};
    for (const auto& e : KICKS) {
        if (!(feel & e.bit)) continue;
        const float v[4] = {e.k.low, e.k.high, e.k.left, e.k.right};
        for (int m = 0; m < 4; m++)
            if (v[m] > 0 && (v[m] >= *k[m] || now >= until_k[m])) *k[m] = v[m], until_k[m] = std::max(until_k[m], now + e.k.seconds);
    }
    float out[4];
    for (int m = 0; m < 4; m++) {
        if (now >= until_k[m]) *k[m] = 0;
        out[m] = *k[m];
    }
    // The steady hum: the braking turn shakes, the engines at full push a little
    if (dogfight_drifting()) out[0] = std::max(out[0], 0.30f), out[1] = std::max(out[1], 0.10f), out[2] = std::max(out[2], 0.35f);
    else if (const float push = dogfight_push(); push > 0.3f && dogfight_dark() <= 0 && dogfight_focus() < 0) out[0] = std::max(out[0], 0.10f * push);
    const bool any = out[0] > 0 || out[1] > 0 || out[2] > 0 || out[3] > 0;
    if (!any && !sent) return;
    g_pads.rumble(pad, out[0], out[1], 120);   // (sent again at the next poll while it lasts)
    g_pads.rumble_triggers(pad, out[2], out[3], 120);
    sent = any;
}

// The joystick last flown with, for the help: its axes (-1 none), whether it
// has a lever, whether its usual axes and buttons are on (none of its own named)
struct StickSeen {
    int axes = -1;
    bool throttle = false, usual_axes = true, usual_buttons = true;
};

// The help's words for the keys and a flight stick (dogfight_prompts), as
// the player's own buttons and axes have them
static void dogfight_prompts_update(const flight::Bindings& own, const StickSeen& seen) {
    auto key_token = [](int code) {   // a key's name in braces, in capitals ("{F}", "{LEFT SHIFT}")
        std::string name = nico::input_name(code), out = "{";
        for (char ch : name) out += char(std::toupper(static_cast<unsigned char>(ch)));
        return out + "}";
    };
    auto button_token = [](int code) { return "{BUTTON " + std::to_string(nico::input_button(code)) + "}"; };
    DogfightPrompts keys, stick;   // (the keys' usual words: DogfightPrompts' own)
    // The keys: a key of the player's own for a button instead of the usual ones
    std::string* keys_words[flight::BUTTONS] = {&keys.fire, &keys.lock, &keys.view, &keys.brake};
    for (int b = 0; b < flight::BUTTONS; b++)
        if (own.buttons[b] > 0 && own.buttons[b] <= 255) *keys_words[b] = key_token(own.buttons[b]);
    if (own.buttons[flight::LOCK] > 0 && own.buttons[flight::LOCK] <= 255) keys.lock_short = keys.lock;
    if (own.buttons[flight::FIRE] > 0 && own.buttons[flight::FIRE] <= 255) keys.accept = keys.fire;
    // A flight stick: its buttons (the first four, or the player's own), its
    // lever, its twist; what it has not, the keys'
    static const char* const USUAL[flight::BUTTONS] = {"{BUTTON 0}", "{BUTTON 1}", "{BUTTON 2}", "{BUTTON 3}"};
    std::string* stick_words[flight::BUTTONS] = {&stick.fire, &stick.lock, &stick.view, &stick.brake};
    for (int b = 0; b < flight::BUTTONS; b++) {
        const int code = own.buttons[b];
        *stick_words[b] = nico::is_joy_input(code) ? button_token(code) : code > 0 ? key_token(code) : seen.usual_buttons ? std::string(USUAL[b]) : *keys_words[b];
    }
    stick.lock_short = stick.lock, stick.accept = stick.fire;
    stick.steer = "MOVE {STICK}";
    const flight::AxisBinding& roll = own.axes[flight::ROLL];
    stick.roll = roll.set() ? (roll.axis == 0 ? std::string("MOVE {STICK} SIDEWAYS") : "MOVE {AXIS " + std::to_string(roll.axis) + "}")
                 : seen.usual_axes && seen.axes > 3 ? std::string("MOVE {AXIS 3}") : keys.roll;
    if (own.axes[flight::THROTTLE].set() || (seen.usual_axes && seen.throttle)) stick.faster = "PUSH {THROTTLE} FORWARD", stick.slower = "PULL {THROTTLE} BACK";
    static DogfightPrompts was_keys, was_stick;
    static bool sent = false;
    if (sent && keys == was_keys && stick == was_stick) return;
    dogfight_set_prompts(keys, stick);
    was_keys = keys, was_stick = stick, sent = true;
}

static void dogfight_controls(bool focused) {
    DogfightControls& c = g_dogfight_controls;
    float pitch = 0, yaw = 0, roll = 0, throttle = 0;
    bool absolute = false, any_pad = false;
    bool fire = false, lock = false, view = false, drift = false, accept = false, back = false;
    float nav_x = 0, nav_y = 0;   // (the question before the flight and DOGFIGHT's menus: the left stick, the d-pad and the arrows alone)
    // (the help's buttons: the pad last touched, the first connected until one is)
    static int last_pad = -1;
    bool pad_touched = false, keys_touched = false, stick_touched = false;
    if (last_pad >= 0 && !g_pads.pad(last_pad).connected) last_pad = -1;
    for (int i = 0; i < Gamepads::MAX && last_pad < 0; i++)
        if (g_pads.pad(i).connected) last_pad = i;
    // The devices the player's own axes and buttons name: those only (a
    // device's usual axes off when one of its axes is named, a joystick's
    // usual buttons when one of its buttons is; a pad's buttons as they are)
    const std::vector<flight::Device>& devices = g_pads.devices();
    bool own_axes[Gamepads::MAX] = {}, own_buttons[Gamepads::MAX] = {};
    for (size_t d = 0; d < devices.size(); d++) {
        const int slot = devices[d].slot;
        if (slot < 0 || slot >= Gamepads::MAX) continue;
        own_axes[slot] = flight::names_axes(g_flight, int(d), devices);
        own_buttons[slot] = !devices[d].pad && flight::names_buttons(g_flight, int(d), devices);
    }
    static int stick_slot = -1;   // (the joystick last flown with)
    if (focused && !g_menu_open) {
        for (int i = 0; i < Gamepads::MAX; i++) {
            const PadState& pad = g_pads.pad(i);
            if (!pad.connected) continue;
            any_pad = true;
            const bool touched = std::fabs(pad.fly[0]) + std::fabs(pad.fly[1]) + std::fabs(pad.fly[2]) + std::fabs(pad.fly[3]) > 0.35f ||
                                 pad.fly_triggers[0] > 0 || pad.fly_triggers[1] > 0 || pad.fly_fire || pad.fly_accept || pad.fly_back || pad.fly_lock || pad.fly_view || pad.fly_drift ||
                                 pad.fly_dpad[0] != 0 || pad.fly_dpad[1] != 0;
            if (touched) {
                last_pad = i;
                if (pad.joystick || own_axes[i]) stick_touched = true;   // (a flight stick: its own help)
                else pad_touched = true;
                if (pad.joystick) stick_slot = i;
            }
            nav_x += pad.fly_dpad[0], nav_y += pad.fly_dpad[1];   // (its hat or d-pad: the menus, always)
            accept |= pad.fly_accept, back |= pad.fly_back;
            if (!own_axes[i]) {   // (the rest: only what the player gave it)
                yaw += pad.fly[0], pitch += pad.fly[1], roll += pad.fly[2];   // (stick back = nose up)
                nav_x += pad.fly[0], nav_y += pad.fly[1];
                if (pad.has_throttle) absolute = true, throttle = pad.fly_throttle;
            }
            if (!own_buttons[i]) {
                if (!absolute) throttle += pad.fly_triggers[1] - pad.fly_triggers[0];
                fire |= pad.fly_fire, lock |= pad.fly_lock, view |= pad.fly_view, drift |= pad.fly_drift;
            }
        }
        if (g_pad_settings.invert & 2) pitch = -pitch;
        {   // The player's own axes (their invert their own) and buttons
            static float was[flight::AXES] = {};
            for (int a = 0; a < flight::AXES; a++) {
                bool ok = false;
                const float v = flight::value(a, g_flight.axes[a], devices, &ok);
                if (!ok) continue;
                if (std::fabs(v - was[a]) > 0.2f) stick_touched = true, was[a] = v;
                if (a == flight::THROTTLE) absolute = true, throttle = v;
                else (a == flight::PITCH ? pitch : a == flight::ROLL ? roll : yaw) += v;
                if (a == flight::PITCH) nav_y += v;
                if (a == flight::YAW) nav_x += v;
            }
            bool* held[flight::BUTTONS] = {&fire, &lock, &view, &drift};
            for (int b = 0; b < flight::BUTTONS; b++)
                if (keys::code_held(g_flight.buttons[b], g_pads.joysticks())) {
                    *held[b] = true;
                    (nico::is_joy_input(g_flight.buttons[b]) ? stick_touched : keys_touched) = true;
                }
        }
        auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
        float kx = float(key(VK_RIGHT)) - float(key(VK_LEFT)), ky = float(key(VK_DOWN)) - float(key(VK_UP));
        yaw += kx, pitch += ky;
        nav_x += kx, nav_y += ky;
        roll += float(key('D')) - float(key('A'));
        if (!absolute) throttle += float(key('W')) - float(key('S'));
        fire |= key(VK_SPACE) || key(VK_LBUTTON);
        lock |= key('T') || key(VK_RBUTTON);
        view |= key('C');
        drift |= key(VK_SHIFT);
        accept = accept || fire || key(VK_RETURN);
        back |= key(VK_BACK);
        {   // a key of the flight's, or the mouse moved a little: the help shows the keys
            // (not in the first moments of a flight: the pointer kept in the window jumps into it then)
            static POINT was{};
            static ULONGLONG last = 0, begun = 0;
            const ULONGLONG ms = GetTickCount64();
            if (ms - last > 500) begun = ms;   // (a new flight, or back in front: begun again)
            last = ms;
            POINT now;
            GetCursorPos(&now);
            const bool moved = ms - begun > 500 && std::abs(now.x - was.x) + std::abs(now.y - was.y) > 4;
            was = now;
            keys_touched = keys_touched || moved || kx != 0 || ky != 0 || key('A') || key('D') || key('W') || key('S') || key(VK_SPACE) || key(VK_LBUTTON) ||
                           key('T') || key(VK_RBUTTON) || key('C') || key(VK_SHIFT) || key(VK_BACK);
        }
        if (!any_pad && kx == 0 && ky == 0) {   // the mouse (the lever it moves), past a dead zone round the middle
            auto axis = [](int adc) {
                float v = float(adc - 128) / 127.0f, m = std::fabs(v);
                return m < 0.12f ? 0.0f : std::copysign((m - 0.12f) / 0.88f, v);
            };
            yaw += axis(g_inputs.p[0].gun_x), pitch += axis(g_inputs.p[0].gun_y);
        }
    }
    c.pitch = std::clamp(pitch, -1.0f, 1.0f), c.yaw = std::clamp(yaw, -1.0f, 1.0f), c.roll = std::clamp(roll, -1.0f, 1.0f);
    c.absolute = absolute;
    if (pad_touched) c.pad = true, c.stick = false;
    else if (stick_touched) c.pad = false, c.stick = true;
    else if (keys_touched) c.pad = false, c.stick = false;
    if (last_pad < 0) c.pad = false;   // (no pad at all)
    StickSeen seen;
    for (const flight::Device& d : devices)
        if (d.slot == stick_slot && stick_slot >= 0) seen = {int(d.axes.size()), g_pads.pad(stick_slot).has_throttle, !own_axes[stick_slot], !own_buttons[stick_slot]};
    dogfight_prompts_update(g_flight, seen);
    c.playstation = nico::pad_style() == nico::PadStyle::PlayStation;   // (BUTTON PROMPTS, app.cpp)
    c.nav_x = std::clamp(nav_x, -1.0f, 1.0f), c.nav_y = std::clamp(nav_y, -1.0f, 1.0f);
    c.accept = accept;
    c.back = back;
    c.fire = fire;
    c.lock = lock;
    c.view = view;
    c.drift = drift;
    c.throttle = absolute ? throttle : std::clamp(throttle, -1.0f, 1.0f);
    dogfight_rumble(last_pad, focused && !g_menu_open);
}

// DOGFIGHT: when the window stops being the one in front while flying, which
// window took its place is written to out/focus_log.txt (its title, class and
// program), with the time. Twice the controls went dead in a flight with
// nothing clicked; this says what took the focus
static void dogfight_focus_log(HWND hwnd, bool focused) {
#ifdef _WIN32   // (the window that took the focus: Windows only)
    static bool was = true;
    static HWND last = nullptr;
    if (focused) {
        if (!was)
            if (FILE* f = fopen("out/focus_log.txt", "a")) {
                fprintf(f, "  back in front\n");
                fclose(f);
            }
        was = true, last = nullptr;
        return;
    }
    HWND front = GetForegroundWindow();
    if (was == false && front == last) return;   // (said already)
    if (!front && was) return;                   // (between two windows: the next poll says which)
    was = false, last = front;
    (void)hwnd;
    char title[200] = "", cls[100] = "", exe[MAX_PATH] = "";
    if (front) {
        GetWindowTextA(front, title, sizeof(title));
        GetClassNameA(front, cls, sizeof(cls));
        DWORD pid = 0;
        GetWindowThreadProcessId(front, &pid);
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            DWORD n = sizeof(exe);
            if (!QueryFullProcessImageNameA(h, 0, exe, &n)) exe[0] = 0;
            CloseHandle(h);
        }
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    if (FILE* f = fopen("out/focus_log.txt", "a")) {
        fprintf(f, "%02d:%02d:%02d focus lost to: title \"%s\" class \"%s\" program \"%s\"\n", t.wHour, t.wMinute, t.wSecond, title, cls, exe);
        fclose(f);
    }
#else
    (void)hwnd, (void)focused;
#endif
}

// STICK AIM SIGHT: the game's table gives no step for the 10 lever values in
// its middle (lever_steps), so a pad's sight moving slowly across the middle
// stopped there a moment (a quarter of a second at a fine aim's speed). The
// pad's sight is set as the lever past that band (stick_shape.h), and the
// lever (the mouse aimed last) taken back as the pad's sight (`to_lever`
// false). Not in the duels, where the game turns the lever round
// (SWT_PAD_DEAD_BAND: the band kept, as before)
static void past_dead_band(float& x, float& y, bool to_lever) {
    static const bool keep = swt_env_on("SWT_PAD_DEAD_BAND");
    if (keep || g_swt_duel) return;
    float* v[2] = {&x, &y};
    for (int a = 0; a < 2; a++) {
        float steps[256];
        int first = 0, last = 0;
        if (!lever_steps(a, steps) || !stick::dead_band(steps, first, last)) continue;
        *v[a] = to_lever ? stick::lever_past_band(*v[a], first, last) : stick::sight_past_band(*v[a], first, last);
    }
}

bool poll_gamepads(HWND hwnd) {
    bool focused = GetForegroundWindow() == hwnd;
    if (g_dogfight == 2) dogfight_focus_log(hwnd, focused);
    g_pads.set_targets(aim_targets());
    g_pads.poll(g_pad_settings, focused, g_menu_open);
    if (g_dogfight == 2) dogfight_controls(focused);
    static bool blocked[Gamepads::MAX] = {}, fire_was[Gamepads::MAX] = {}, reload_was[Gamepads::MAX] = {};
    uint32_t connected = 0;
    for (int i = 0; i < Gamepads::MAX; i++)
        if (g_pads.pad(i).connected) connected |= 1u << i;
    if (g_p1_pad >= 0 && !(connected >> g_p1_pad & 1)) g_p1_pad = -1;   // unplugged: the mouse aims again
    if (g_menu_open) std::fill(std::begin(blocked), std::end(blocked), true);   // the button that closes it does not fire
    if (!focused || g_menu_open || !g_auto.events.empty()) return false;
    bool pause = false;
    for (int i = 0; i < Gamepads::MAX; i++) {
        const PadState& pad = g_pads.pad(i);
        if (!pad.connected) continue;
        PlayerInputs& pl = g_inputs.p[0];
        if (pad.aimed) g_p1_pad = i;
        if (g_p1_pad == i) {
            float x = pad.aim_x, y = pad.aim_y;
            if (pad.sight_aim) past_dead_band(x, y, true);
            set_player_aim(0, x, y);
        } else {   // the mouse aims: the pad's sight waits where the mouse is
            PlayerAim a = player_aim(0);
            if (pad.sight_aim) past_dead_band(a.x, a.y, false);
            g_pads.set_aim(i, a.x, a.y);
        }
        bool fire = pad.fire, reload = pad.reload;
        if (blocked[i]) {
            if (fire || reload) fire = reload = false;
            else blocked[i] = false;
        }
        if (fire) pl.trigger = true;
        if (reload) pl.offscreen = true;
        if (pad.event && !blocked[i]) pl.event = true;
        if (fire && !fire_was[i]) {
            g_pads.rumble(i, 0.2f, 0.5f, 70);
            g_pads.rumble_triggers(i, 0.0f, 1.0f, 90);
        } else if (reload && !reload_was[i]) {
            g_pads.rumble(i, 0.35f, 0.0f, 50);
            g_pads.rumble_triggers(i, 0.8f, 0.0f, 70);
        }
        fire_was[i] = fire, reload_was[i] = reload;
        // The lever's force feedback (game_flow.cpp ffb_frame): the jolts
        // on the pad that steers (SWT_NO_FFB_RUMBLE: none)
        static const bool no_ffb = swt_env_on("SWT_NO_FFB_RUMBLE");
        if (g_p1_pad == i && !no_ffb) {
            float s = std::min(1.0f, g_ffb_shake.exchange(0.0f) * 2.5f);
            if (s > 0.08f) g_pads.rumble(i, s, 0.6f * s, 60);
        }
        // One player: BACK is the coin. START starts the game after a coin
        // (within 30 s, once per coin) and otherwise opens the pause menu
        static double coin_at = -1;
        if (pad.back) {
            press_coin();
            coin_at = qpc_seconds();
        }
        if (pad.start) {
            if (coin_at >= 0 && qpc_seconds() - coin_at < 30) {
                press_start();
                coin_at = -1;
            } else {
                pause = true;
            }
        }
    }
    return pause;
}
