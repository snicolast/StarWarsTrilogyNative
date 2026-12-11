// How far a stick is pushed, as the aim gets it: OPTIONS > CONTROLS >
// STICK DEAD ZONE, STICK RESPONSE and FLIGHT STICK DEAD ZONE (gamepad.cpp reads
// the sticks through these, the menu draws its LIVE bar with them), and the
// game's own dead band in the lever's middle, which a pad's sight skips
// (app_input.cpp). Plain numbers, nothing of SDL or of the game: tried by
// itself (tests/stick_shape_test.cpp).
//
// MAME (model3.cpp, swtrilgy) reads a joystick as the lever itself: straight,
// with its own 15% dead zone and the whole lever at 85% of the stick
// (joystick_deadzone, joystick_saturation; PORT_SENSITIVITY changes nothing
// for a joystick, only for a mouse). STICK RESPONSE LINEAR with STICK AIM
// LEVER is that. The game adds its own curve on top in either (its table,
// app_input.cpp lever_steps: a dead band of 10 of the 256 in the middle,
// gentle by the centre and at the ends).
//
// NicoEngine: Star Wars Trilogy's controls are still its own (gamepad.cpp,
// app_input.cpp). When they move to the engine's lever module
// (modules/lever.cpp, as The Lost World's went to its light_guns), these
// settings and this file go with them (the engine's modules/lever.cpp has a
// TO DO note that lists them; its input/stick.h is the light guns' dead zone).
#pragma once
#include <algorithm>
#include <cmath>

namespace stick {

// A pad's sticks (STICK DEAD ZONE, % of their travel; 15: the feel before the option)
constexpr int DEAD_DEFAULT = 15, DEAD_MOST = 30;
// A flight stick's or a yoke's (FLIGHT STICK DEAD ZONE): their springs centre them
// well; a cabinet's worn yoke may need more
constexpr int JOY_DEAD_DEFAULT = 4, JOY_DEAD_MOST = 20;

// STICK RESPONSE: CURVE gentle by the centre and steep at the edge (fine aim,
// fast turns: the feel before the option); LINEAR as far as the stick is
// pushed (MAME's)
enum Response { CURVE = 0, LINEAR = 1 };

// Where along the stick's travel (0..1) the sight gets its whole speed (STICK
// AIM SIGHT) or the lever its whole tilt (LEVER): LINEAR's lever at 85%, MAME's
inline float full_at(bool lever, int response) { return lever ? (response == LINEAR ? 0.85f : 0.95f) : 0.92f; }

// A stick's distance from the middle (0..1) past the dead zone (`dead`, a
// share of the travel) as 0..1 up to `full`; 0 inside the dead zone
inline float travel(float m, float dead, float full) {
    if (m < dead) return 0.0f;
    return std::min((m - dead) / std::max(full - dead, 0.05f), 1.0f);
}

// That travel as the aim takes it: STICK AIM SIGHT's speed (half way a third
// of the whole, issue reports of lag with a cube) or LEVER's tilt (half way a
// little over a third: the game's own table is gentle by the middle too); LINEAR straight
inline float response(float t, bool lever, int response) {
    if (response == LINEAR) return t;
    return lever ? t * (0.2f + 0.8f * t) : 0.3f * t + 0.7f * t * t;
}

// One axis of a flight stick, -1..1 with its own dead zone (no curve: the
// stick's position is the lever's), the whole tilt a little before the stop
inline float joystick_axis(float v, float dead) {
    const float m = std::fabs(v);
    if (m < dead) return 0.0f;
    return std::copysign(std::min((m - dead) / std::max(0.95f - dead, 0.05f), 1.0f), v);
}

// The game's dead band: the run of lever values (0..255) round the middle
// where its table gives the sight no step. `steps`: the step at each lever
// value (app_input.cpp lever_steps). false: no such run at the middle
inline bool dead_band(const float (&steps)[256], int& first, int& last) {
    if (steps[128] != 0.0f) return false;
    first = last = 128;
    while (first > 1 && steps[first - 1] == 0.0f) first--;
    while (last < 254 && steps[last + 1] == 0.0f) last++;
    return last > first && first > 1 && last < 254;   // (one value alone is the middle of a straight table)
}

// A pad's sight (STICK AIM SIGHT) as the lever (both 0..1, set_player_aim's:
// lever value 128 + (x - 0.5) * 255), past the game's dead band: the middle
// is the band's (the sight in the middle), and away from it the lever starts
// at the band's edge, so the sight moves as soon as the stick does instead of
// stopping for the band. The rest of the travel is squeezed to make room
inline float lever_past_band(float x, int first, int last) {
    const float v = 128.0f + (x - 0.5f) * 255.0f;
    float out;
    if (v > 128.0f) {
        const float edge = float(last) + 0.5f;   // (the first value past the band, rounded as the game reads it)
        out = edge + (v - 128.0f) * (255.5f - edge) / 127.5f;
    } else if (v < 128.0f) {
        const float edge = float(first) - 0.5f;
        out = edge - (128.0f - v) * (edge - 0.5f) / 127.5f;
    } else {
        out = 128.0f;
    }
    return std::clamp(0.5f + (out - 128.0f) / 255.0f, 0.0f, 1.0f);
}

// ... and back: the lever (the mouse aimed last) as the pad's sight
inline float sight_past_band(float lever, int first, int last) {
    const float v = 128.0f + (lever - 0.5f) * 255.0f;
    const float hi = float(last) + 0.5f, lo = float(first) - 0.5f;
    float out;
    if (v >= hi) out = 128.0f + (v - hi) * 127.5f / (255.5f - hi);
    else if (v <= lo) out = 128.0f - (lo - v) * 127.5f / (lo - 0.5f);
    else out = 128.0f;   // (in the band: the middle)
    return std::clamp(0.5f + (out - 128.0f) / 255.0f, 0.0f, 1.0f);
}

}   // namespace stick
