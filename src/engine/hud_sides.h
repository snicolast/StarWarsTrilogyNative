// Star Wars Trilogy's HUD out to the sides of a wider picture, as the engine
// draws it (game_scene.h: bands, side, side_rows). The same rules as the
// game's own window (src/runtime/app_2d.cpp, the renderer's compose.frag and
// r3d.vert): on top the score goes to the left edge and the level to the
// right one; below, the dialogue box (and the credits) to the left and the
// shield to the right, 24 rows lower, its 3D ring with it; the blaster's
// OVERHEAT gauge (a column left of x 48, on foot) to the left. In the duels
// SUCCESS / FAILURE to the left and the enemy's bar to the right. Compiled by
// the engine only (docs/NICOENGINE.md).
#pragma once
#include <atomic>
#include <cstdint>
#include <vector>

#include "nico_frame.h"
#include "r3d_scene.h"

namespace game {

// Whether the HUD goes out now, and the frames that decide it, from frame to
// frame of the game running (the game's own window keeps them in Compose2D)
struct HudSides {
    // What the game is at, told before each frame (live_game.cpp,
    // live_before_build): its top state (-1: not playing), a duel, how many
    // phase results screens have begun. A frame by itself: none of them
    std::atomic<int> game_stage{-1}, game_results{0};
    std::atomic<bool> game_duel{false};
    std::atomic<bool> out{false};
    int stage = -1;
    bool held = false, held_once = false;
    int frames = 0, results = 0, misses = 0;
};
inline HudSides& hud_sides() {
    static HudSides s;
    return s;
}

// Whether the top band looks like a HUD in the picture the board draws over
// the 3D image (`over`): the score on the left, a gap, the level on the
// right; held for the whole phase being played, as the game's own window
// holds it (issues #57, #82, #90: the game blinks the top HUD off when the
// player is hit or blocks a shot, and blinks SUCCESS / FAILURE after a duel;
// a briefing in the top band's centre, the phase's results screen and a top
// band that has not looked like a HUD for a second and a half let it go)
inline bool hud_out(const nico::Picture* over) {
    HudSides& h = hud_sides();
    auto lit = [&](int x0, int x1) {
        int n = 0;
        if (!over || over->w < 496 || over->h < 38 || over->pixels.size() < size_t(over->w) * over->h) return n;
        for (int y = 8; y < 38; y++)
            for (int x = x0; x < x1; x++) n += (over->pixels[size_t(y) * over->w + size_t(x)] >> 24) != 0;
        return n;
    };
    bool band = lit(303, 318) < 8 && lit(20, 290) > 300 && lit(325, 460) > 150;
    // The duels: SUCCESS / FAILURE at the left, the enemy's bar and name at
    // the right (3D: r3d_screen.cpp tags it), not on the duel's briefing
    if (h.game_duel && lit(20, 460) < 20) band = true;
    const int stage = h.game_stage;
    const int results = h.game_results;
    if (stage != h.stage) h.stage = stage, h.held = h.held_once = false, h.frames = h.misses = 0;
    if (results != h.results) h.results = results, h.held = false, h.frames = h.misses = 0;
    if (stage >= 0) {
        if (lit(303, 318) >= 8) {
            h.held = false, h.frames = h.misses = 0;
        } else if (band) {
            h.frames++, h.misses = 0;
            if (!h.held_once || h.frames >= 30) h.held = h.held_once = true;
        } else {
            h.frames = 0;
            if (h.held && ++h.misses >= 90) h.held = false, h.misses = 0;
        }
        band = h.held;
    }
    return h.out = band;
}

// The bands of the screen that go out, and how many rows lower each one's
// right end goes. Rows in no band stay as they are; in one, what is outside
// its ends and its middle is empty (what went out leaves a gap)
inline void hud_bands(const nico::Picture* over, std::vector<nico::Band>& out, std::vector<float>& down) {
    out.clear();
    down.clear();
    if (!hud_out(over)) return;
    out = {
        {0, 52, 311, 311},     // the score to the left, the level to the right
        {52, 278, 48, 496},    // the OVERHEAT gauge to the left, the rest stays
        {278, 321, 48, 48},    // the gauge; the shield's top to the right, lower
        {321, 384, 380, 380},  // the dialogue box to the left, the shield to the right, lower
    };
    down = {0, 0, 24, 24};
}

// The HUD's 3D the builder tags (r3d_screen.cpp: the duels' top and the
// shield's ring), while the HUD goes out
inline int hud_side(const R3DVertex& x) {
    if (!hud_sides().out) return 0;
    return (x.flags & R3D_HUD_LEFT) ? -1 : (x.flags & R3D_HUD_RIGHT) ? 1 : 0;
}
inline float hud_rows(const R3DVertex& x) { return (x.flags & R3D_HUD_LOWER) ? 24.0f : 0.0f; }

}   // namespace game
