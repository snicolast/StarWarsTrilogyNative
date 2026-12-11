// OPTIONS > CONTROLS' STICK DEAD ZONE, STICK RESPONSE and FLIGHT STICK DEAD ZONE
// (src/runtime/stick_shape.h): their defaults give what the sticks gave
// before them, LINEAR with STICK AIM LEVER is MAME's (straight, the whole
// lever at 85%), and a pad's sight skips the game's dead band in the lever's
// middle and comes back from it (on a table shaped as the game's, made up here)
#include "stick_shape.h"

#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(c)                                               \
    do {                                                       \
        if (!(c)) {                                            \
            printf("FAILED line %d: %s\n", __LINE__, #c);      \
            failures++;                                        \
        }                                                      \
    } while (0)

static bool near(float a, float b, float e = 1e-5f) { return std::fabs(a - b) <= e; }

// The lever value (0..255) the game reads for x (inputs.cpp set_player_aim)
static int lever_value(float x) {
    const int v = int(std::floor(128.0f + (x - 0.5f) * 255.0f + 0.5f));
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

int main() {
    const float dead = stick::DEAD_DEFAULT / 100.0f;
    // The defaults: the sight's speed and the lever's tilt as before the options
    for (float m = 0.0f; m <= 1.0f; m += 0.01f) {
        const float old_t = m < 0.15f ? 0.0f : std::fmin((m - 0.15f) / (0.92f - 0.15f), 1.0f);
        const float sight = stick::response(stick::travel(m, dead, stick::full_at(false, stick::CURVE)), false, stick::CURVE);
        CHECK(near(sight, 0.3f * old_t + 0.7f * old_t * old_t));
        const float old_a = m < 0.15f ? 0.0f : std::fmin((m - 0.15f) / (0.95f - 0.15f), 1.0f);
        const float lever = stick::response(stick::travel(m, dead, stick::full_at(true, stick::CURVE)), true, stick::CURVE);
        CHECK(near(lever, old_a * (0.2f + 0.8f * old_a)));
        // a flight stick: 4% and the whole tilt at 95%, straight
        const float old_j = m < 0.04f ? 0.0f : std::fmin((m - 0.04f) / (0.95f - 0.04f), 1.0f);
        CHECK(near(stick::joystick_axis(m, stick::JOY_DEAD_DEFAULT / 100.0f), old_j));
        CHECK(near(stick::joystick_axis(-m, stick::JOY_DEAD_DEFAULT / 100.0f), -old_j));
    }
    // LINEAR with LEVER: MAME's (joystick_deadzone 0.15, joystick_saturation 0.85, straight)
    auto mame = [&](float m) { return stick::response(stick::travel(m, dead, stick::full_at(true, stick::LINEAR)), true, stick::LINEAR); };
    CHECK(mame(0.14f) == 0.0f);
    CHECK(near(mame(0.5f), 0.5f));
    CHECK(near(mame(0.85f), 1.0f) && mame(1.0f) == 1.0f);
    // No dead zone: the stick answers from the middle
    CHECK(stick::travel(0.01f, 0.0f, 0.92f) > 0.0f);
    // LINEAR moving the sight: half way, half the speed
    CHECK(near(stick::response(0.5f, false, stick::LINEAR), 0.5f));

    // The game's dead band: no step for the lever's values 123..132 (as its table, made up)
    float steps[256];
    for (int v = 0; v < 256; v++) steps[v] = v < 123 ? float(v - 123) : v > 132 ? float(v - 132) : 0.0f;
    int first = 0, last = 0;
    CHECK(stick::dead_band(steps, first, last) && first == 123 && last == 132);
    float flat[256];
    for (int v = 0; v < 256; v++) flat[v] = float(v - 128);
    CHECK(!stick::dead_band(flat, first, last));   // (no band: the lever as it is)
    stick::dead_band(steps, first, last);
    // The middle stays the middle; the ends stay the ends
    CHECK(near(stick::lever_past_band(0.5f, first, last), 0.5f));
    CHECK(lever_value(stick::lever_past_band(0.0f, first, last)) == lever_value(0.0f));
    CHECK(lever_value(stick::lever_past_band(1.0f, first, last)) == 255);
    // Just off the middle the sight moves: the lever already past the band
    CHECK(lever_value(stick::lever_past_band(0.5f + 0.0005f, first, last)) == 133);
    CHECK(lever_value(stick::lever_past_band(0.5f - 0.0005f, first, last)) == 122);
    // Never back into the band, always on the same way, and back again
    float was = 0;
    for (int i = 0; i <= 1000; i++) {
        const float x = float(i) / 1000.0f, l = stick::lever_past_band(x, first, last);
        const int v = lever_value(l);
        CHECK(l >= was);
        CHECK(x == 0.5f || v < first || v > last);
        CHECK(near(stick::sight_past_band(l, first, last), x, 2e-4f));
        was = l;
    }
    CHECK(near(stick::sight_past_band(0.5f + 2.0f / 255.0f, first, last), 0.5f));   // (in the band: the middle)

    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("stick_shape: all passed\n");
    return 0;
}
