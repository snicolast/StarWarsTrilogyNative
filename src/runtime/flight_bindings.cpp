// DOGFIGHT's own axes and buttons (flight_bindings.h)
#include "flight_bindings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "settings.h"   // NicoEngine's device names and input codes (its frame/)

namespace flight {
namespace {

constexpr const char* AXIS_ID[AXES] = {"pitch", "roll", "yaw", "throttle"};
constexpr const char* AXIS_LABEL[AXES] = {"PITCH", "ROLL", "YAW", "THROTTLE"};
constexpr const char* BUTTON_ID[BUTTONS] = {"fire", "lock", "view", "brake"};
constexpr const char* BUTTON_LABEL[BUTTONS] = {"FIRE", "TARGET LOCK", "COCKPIT VIEW", "BRAKING TURN"};

constexpr float DEAD = 0.04f, FULL = 0.95f;   // as a flight stick's lever (gamepad.cpp): its springs centre it well
// Listening: a centred axis is taken past this from where it was, and as far
// out from the middle (a stick let go, springing back to it, is not a move)
constexpr float TAKEN = 0.6f;
constexpr float THROTTLE_SPAN = 1.2f;         // ... a throttle, over this much of its travel (2 the whole)
constexpr double THROTTLE_REST = 0.35;        // ... then still at an end for so long

std::vector<nico::DeviceName> names_of(const std::vector<Device>& all) {
    std::vector<nico::DeviceName> out;
    for (const Device& d : all) out.push_back({d.name, d.vendor, d.product});
    return out;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

}   // namespace

const char* axis_label(int axis) { return axis >= 0 && axis < AXES ? AXIS_LABEL[axis] : ""; }
const char* button_label(int button) { return button >= 0 && button < BUTTONS ? BUTTON_LABEL[button] : ""; }

bool Bindings::any() const {
    for (const AxisBinding& a : axes)
        if (a.set()) return true;
    for (int b : buttons)
        if (b) return true;
    return false;
}

std::vector<std::string> labels(const std::vector<Device>& all) { return nico::device_labels(names_of(all)); }

int device_of(const std::string& name, const std::vector<Device>& all) {
    if (name.empty()) return -1;
    const std::vector<bool> named = nico::devices_named(name, names_of(all));
    for (size_t i = 0; i < named.size(); i++)
        if (named[i]) return int(i);
    return -1;
}

bool names_axes(const Bindings& b, int device, const std::vector<Device>& all) {
    if (device < 0 || device >= int(all.size())) return false;
    for (const AxisBinding& a : b.axes)
        if (a.set() && device_of(a.device, all) == device) return true;
    return false;
}

bool names_buttons(const Bindings& b, int device, const std::vector<Device>& all) {
    if (device < 0 || device >= int(all.size())) return false;
    for (int code : b.buttons)
        if (nico::is_joy_input(code) && device_of(nico::input_device(code), all) == device) return true;
    return false;
}

float value(int axis, const AxisBinding& b, const std::vector<Device>& all, bool* ok) {
    if (ok) *ok = false;
    if (!b.set()) return 0;
    const int d = device_of(b.device, all);
    if (d < 0 || b.axis >= int(all[size_t(d)].axes.size())) return 0;
    if (ok) *ok = true;
    const float v = std::clamp(all[size_t(d)].axes[size_t(b.axis)], -1.0f, 1.0f);
    if (axis == THROTTLE) {   // pushed forward (-1 on a throttle lever) is full
        float t = 0.5f - 0.5f * v;
        if (b.invert) t = 1 - t;
        return std::clamp((t - 0.02f) / 0.96f, 0.0f, 1.0f);   // (the very ends: a little short of the stops)
    }
    const float m = std::fabs(v);
    float out = m < DEAD ? 0.0f : std::copysign(std::min((m - DEAD) / (FULL - DEAD), 1.0f), v);
    return b.invert ? -out : out;
}

std::string axis_text(const AxisBinding& b) {
    if (!b.set()) return "";
    return "AXIS " + std::to_string(b.axis) + "  -  " + b.device + (b.invert ? "  (INV)" : "");
}

bool load(const char* path, Bindings& b) {
    b = Bindings{};
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        std::string s = line;
        if (const size_t hash = s.find('#'); hash != std::string::npos && s.find('@') == std::string::npos) s.resize(hash);   // (a comment; a device's " #2" stays)
        const size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(s.substr(0, eq)), v = trim(s.substr(eq + 1));
        for (int a = 0; a < AXES; a++) {
            if (key == AXIS_ID[a]) {   // "AXIS 1 @ T.16000M"
                int n = -1;
                const size_t at = v.find('@');
                if (at != std::string::npos && sscanf(v.c_str(), "AXIS %d", &n) == 1 && n >= 0 && n < 64)
                    b.axes[a].axis = n, b.axes[a].device = trim(v.substr(at + 1));
            } else if (key == std::string(AXIS_ID[a]) + "_invert") {
                b.axes[a].invert = atoi(v.c_str()) != 0;
            }
        }
        for (int k = 0; k < BUTTONS; k++)
            if (key == BUTTON_ID[k] && !v.empty()) b.buttons[k] = std::max(0, nico::input_from_name(v));
    }
    fclose(f);
    return true;
}

bool save(const char* path, const Bindings& b) {
    FILE* f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "# DOGFIGHT's own axes and buttons (OPTIONS > CONTROLS). An empty line: the usual ones\n[dogfight]\n");
    for (int a = 0; a < AXES; a++) {
        if (b.axes[a].set()) fprintf(f, "%s = AXIS %d @ %s\n", AXIS_ID[a], b.axes[a].axis, b.axes[a].device.c_str());
        else fprintf(f, "%s =\n", AXIS_ID[a]);
        fprintf(f, "%s_invert = %d\n", AXIS_ID[a], b.axes[a].invert ? 1 : 0);
    }
    for (int k = 0; k < BUTTONS; k++)
        if (b.buttons[k]) fprintf(f, "%s = %s\n", BUTTON_ID[k], nico::input_name(b.buttons[k]).c_str());
        else fprintf(f, "%s =\n", BUTTON_ID[k]);
    const bool ok = ferror(f) == 0;
    fclose(f);
    return ok;
}

AxisListener::Seen* AxisListener::find(const std::string& device, int axis) {
    for (Seen& s : seen_)
        if (s.device == device && s.axis == axis) return &s;
    return nullptr;
}

void AxisListener::start(const std::vector<Device>& all) {
    seen_.clear();
    const std::vector<std::string> names = labels(all);
    for (size_t d = 0; d < all.size(); d++)
        for (size_t k = 0; k < all[d].axes.size(); k++) {
            const float v = all[d].axes[k];
            seen_.push_back({names[d], int(k), v, v, v, v, 0});
        }
}

bool AxisListener::hear(int axis, const std::vector<Device>& all, double now, AxisBinding& out, float* progress, std::string* moving) {
    const std::vector<std::string> names = labels(all);
    float best = 0;
    Seen* most = nullptr;
    for (size_t d = 0; d < all.size(); d++)
        for (size_t k = 0; k < all[d].axes.size(); k++) {
            const float v = all[d].axes[k];
            Seen* s = find(names[d], int(k));
            if (!s) {   // (plugged in since: from where it is now)
                seen_.push_back({names[d], int(k), v, v, v, v, now});
                continue;
            }
            if (std::fabs(v - s->last) > 0.05f) s->still_since = now;
            s->last = v, s->low = std::min(s->low, v), s->high = std::max(s->high, v);
            // (a throttle's sweep crosses the middle; a stick let go only comes back to it)
            const bool swept = s->low < -0.1f && s->high > 0.1f;
            const float moved = axis == THROTTLE ? std::min((s->high - s->low) / THROTTLE_SPAN, swept ? 1.0f : 0.3f)
                                                 : std::min(std::fabs(v - s->start), std::fabs(v)) / TAKEN;
            if (moved > best) best = moved, most = s;
        }
    if (progress) *progress = std::clamp(best, 0.0f, 1.0f);
    if (moving) *moving = most && best > 0.08f ? most->device + "  -  AXIS " + std::to_string(most->axis) : std::string();
    if (!most || best < 1) return false;
    if (axis == THROTTLE) {   // over its travel: taken once left at an end, that end full
        const bool at_end = std::fabs(most->last) > 0.8f;
        if (!at_end || now - most->still_since < THROTTLE_REST) {
            if (progress) *progress = 0.9f;
            return false;
        }
        out = {most->device, most->axis, most->last > 0};   // (-1 is full without inverting: value())
        return true;
    }
    out = {most->device, most->axis, most->last < 0};   // (out from the middle: the way it went)
    return true;
}

}   // namespace flight
