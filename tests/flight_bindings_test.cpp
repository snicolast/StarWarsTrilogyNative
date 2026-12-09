// DOGFIGHT's own axes and buttons (src/runtime/flight_bindings.h): an axis
// taken by moving it (a stick's, a throttle's either way round), what it then
// gives, and save/dogfight_controls.ini written and read back
#include "flight_bindings.h"
#include "settings.h"   // NicoEngine's input names (its frame/)

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace flight;

static int failures = 0;
#define CHECK(c)                                               \
    do {                                                       \
        if (!(c)) {                                            \
            printf("FAILED line %d: %s\n", __LINE__, #c);      \
            failures++;                                        \
        }                                                      \
    } while (0)

// Moves all[device].axes[axis] from `from` to `to` over 20 refreshes, then
// leaves it there (a second), until the listener takes it: whether it did
static bool move(AxisListener& listener, int role, std::vector<Device>& all, int device, int axis, float from, float to,
                 AxisBinding& out) {
    static double now = 0;
    for (int i = 0; i <= 80; i++) {
        all[size_t(device)].axes[size_t(axis)] = from + (to - from) * std::min(1.0f, float(i) / 20.0f);
        float progress = 0;
        std::string moving;
        if (listener.hear(role, all, now += 1.0 / 60.0, out, &progress, &moving)) return true;
    }
    return false;
}

int main() {
    std::vector<Device> all(2);
    all[0].name = "T.16000M", all[0].axes = {0, 0, 0, 0}, all[0].joystick = true, all[0].slot = 0;
    all[1].name = "TWCS Throttle", all[1].axes = {0, 0, 1, 0, 0}, all[1].joystick = true, all[1].slot = 1;
    CHECK(device_of("T.16000M", all) == 0);
    CHECK(device_of("TWCS Throttle", all) == 1);
    CHECK(device_of("Saitek X52", all) < 0);

    // PITCH: the stick pulled back; that way is nose up
    AxisListener listener;
    AxisBinding pitch;
    listener.start(all);
    CHECK(move(listener, PITCH, all, 0, 1, 0, 1, pitch));
    CHECK(pitch.device == "T.16000M" && pitch.axis == 1 && !pitch.invert);
    bool ok = false;
    all[0].axes[1] = 1;   // (taken on its way there)
    CHECK(value(PITCH, pitch, all, &ok) > 0.99f && ok);
    all[0].axes[1] = 0.02f;   // (in the dead zone)
    CHECK(value(PITCH, pitch, all) == 0);
    all[0].axes[1] = -1;
    CHECK(value(PITCH, pitch, all) < -0.99f);
    all[0].axes[1] = 0;

    // ROLL moved the other way (to the left: axis 0 going -1): taken inverted
    AxisBinding roll;
    listener.start(all);
    CHECK(move(listener, ROLL, all, 0, 0, 0, -1, roll));
    CHECK(roll.axis == 0 && roll.invert);
    all[0].axes[0] = -1;
    CHECK(value(ROLL, roll, all) > 0.99f);
    all[0].axes[0] = 0;

    // FLIGHT SETUP, the next control: the stick let go after PITCH springs
    // back to the middle (not taken), then is moved to the right for ROLL
    all[0].axes[1] = 1;
    listener.start(all);
    AxisBinding next;
    CHECK(!move(listener, ROLL, all, 0, 1, 1, 0, next));
    CHECK(move(listener, ROLL, all, 0, 0, 0, 1, next));
    CHECK(next.axis == 0 && !next.invert);
    all[0].axes[0] = 0;

        // THROTTLE: a stick let go (from one end back to the middle) is not it
    all[0].axes[3] = 1;
    listener.start(all);
    CHECK(!move(listener, THROTTLE, all, 0, 3, 1, 0, next));
    all[0].axes[3] = 0;

    // THROTTLE on a device of its own: back (+1) to forward (-1), left there: forward is full
    AxisBinding throttle;
    listener.start(all);
    CHECK(move(listener, THROTTLE, all, 1, 2, 1, -1, throttle));
    CHECK(throttle.device == "TWCS Throttle" && throttle.axis == 2 && !throttle.invert);
    CHECK(value(THROTTLE, throttle, all) > 0.99f);
    all[1].axes[2] = 1;
    CHECK(value(THROTTLE, throttle, all) < 0.01f);
    // ...and one the other way round (full at +1): inverted
    all[1].axes[2] = -1;
    listener.start(all);
    CHECK(move(listener, THROTTLE, all, 1, 2, -1, 1, throttle));
    CHECK(throttle.invert);
    CHECK(value(THROTTLE, throttle, all) > 0.99f);

    // Not plugged in: nothing, and not ok
    const AxisBinding gone{"Saitek X52", 1, false};
    CHECK(value(PITCH, gone, all, &ok) == 0 && !ok);

    // Its devices: named by a binding, their usual controls off
    Bindings b;
    CHECK(!b.any());
    CHECK(!names_axes(b, 0, all) && !names_buttons(b, 0, all));
    b.axes[PITCH] = pitch;
    b.axes[THROTTLE] = throttle;
    b.buttons[FIRE] = nico::input_from_name("BUTTON 0 @ T.16000M");
    b.buttons[VIEW] = nico::input_from_name("C");
    CHECK(b.any());
    CHECK(b.buttons[FIRE] > 0 && b.buttons[VIEW] > 0);
    CHECK(names_axes(b, 0, all) && names_axes(b, 1, all));
    CHECK(names_buttons(b, 0, all) && !names_buttons(b, 1, all));   // (the throttle: no button of its own named)
    CHECK(axis_text(pitch) == "AXIS 1  -  T.16000M");

    // The file: written, read back the same
    const char* path = "flight_bindings_test.ini";
    CHECK(save(path, b));
    Bindings read;
    CHECK(load(path, read));
    CHECK(read == b);
    std::remove(path);
    Bindings none;
    CHECK(!load(path, none) && !none.any());

    if (failures) {
        printf("flight_bindings: %d failed\n", failures);
        return 1;
    }
    printf("flight_bindings: all passed\n");
    return 0;
}
