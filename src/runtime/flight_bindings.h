// OPTIONS > CONTROLS > DOGFIGHT - FLIGHT and DOGFIGHT - BUTTONS: the
// player's own axes for DOGFIGHT's pitch, roll, yaw and throttle (any
// joystick's, a throttle or pedals that are USB devices of their own too),
// and an input each for its cannons, target lock, cockpit view and braking
// turn (a key or a joystick's button: NicoEngine's input codes, as KEYS).
// Only DOGFIGHT reads them: the arcade game keeps the cabinet's yoke.
//
// Kept in save/dogfight_controls.ini, by the devices' names as NicoEngine's
// controls.ini names them ("T.16000M", " #2" after the second of two alike):
//   pitch = AXIS 1 @ T.16000M
//   pitch_invert = 1
//   fire = BUTTON 1 @ T.16000M
// A device whose axes they name gives DOGFIGHT only the axes it was given
// (its usual ones, a flight stick's x, y, lever and twist, off), and a
// joystick whose buttons they name only those buttons (its first four off):
// a stick, a throttle and pedals share the work, and what was left alone
// stays as it was
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace flight {

enum Axis { PITCH, ROLL, YAW, THROTTLE, AXES };
enum Button { FIRE, LOCK, VIEW, BRAKE, BUTTONS };

const char* axis_label(int axis);       // "PITCH", "ROLL", "YAW", "THROTTLE"
const char* button_label(int button);   // "FIRE", "TARGET LOCK", "COCKPIT VIEW", "BRAKING TURN"

struct AxisBinding {
    std::string device;   // as nico::device_labels names it ("" none)
    int axis = -1;        // SDL's number of the axis (-1 none)
    bool invert = false;
    bool set() const { return axis >= 0 && !device.empty(); }
    bool operator==(const AxisBinding&) const = default;
};

struct Bindings {
    AxisBinding axes[AXES];
    int buttons[BUTTONS] = {};   // NicoEngine's input codes (key_bindings.h), 0 none
    bool any() const;
    bool operator==(const Bindings&) const = default;
};

// A joystick plugged in (a gamepad too, by its raw axes), as Gamepads reads it
struct Device {
    std::string name;
    uint16_t vendor = 0, product = 0;
    std::vector<float> axes;   // -1..1 as they are now (0 while the window is in the background)
    int slot = -1;             // its place among Gamepads' pads
    bool pad = false;          // SDL knows it as a gamepad
    bool joystick = false;     // a plain joystick or flight stick (not a gamepad); a throttle of its own too
};

// Each device as the file names it (nico::device_labels), in the same order
std::vector<std::string> labels(const std::vector<Device>& all);
// The device a binding's name picks (-1: not plugged in)
int device_of(const std::string& name, const std::vector<Device>& all);
// Whether an axis binding names the device all[device] (its usual axes are
// then off), whether a button binding does (a joystick's usual buttons off)
bool names_axes(const Bindings& b, int device, const std::vector<Device>& all);
bool names_buttons(const Bindings& b, int device, const std::vector<Device>& all);

// An axis as DOGFIGHT gets it: PITCH, ROLL, YAW -1..1 with a small dead zone
// (+ nose up, right wing down, to the right), THROTTLE 0..1 (1 full). `ok`
// false: not set, or its device is not plugged in (0 then)
float value(int axis, const AxisBinding& b, const std::vector<Device>& all, bool* ok = nullptr);

// "AXIS 1  -  T.16000M", with "  (INV)" when inverted ("" not set)
std::string axis_text(const AxisBinding& b);

bool load(const char* path, Bindings& b);   // false: no file (b left empty)
bool save(const char* path, const Bindings& b);

// Listening for an axis (the settings' SET CONTROL): the axis moved the
// furthest from where it was when listening began. PITCH, ROLL, YAW: past
// 0.6 from there and from the middle (a stick let go after the control
// before, springing back, is not taken), the way it went is + (pulled back,
// to the right);
// THROTTLE: over most of its travel and then left at an end, that end full
class AxisListener {
public:
    void start(const std::vector<Device>& all);
    // Each refresh: true when it is taken (into `out`). `progress` 0..1 of
    // the way to it, `moving` the axis that moves most ("T.16000M  -  AXIS 1")
    bool hear(int axis, const std::vector<Device>& all, double now, AxisBinding& out, float* progress, std::string* moving);

private:
    struct Seen {
        std::string device;
        int axis;
        float start, low, high, last;
        double still_since;
    };
    std::vector<Seen> seen_;
    Seen* find(const std::string& device, int axis);
};

}   // namespace flight
