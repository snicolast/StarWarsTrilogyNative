#include "gamepad.h"

#include <cstdlib>
#include "inputs.h"
#include "env_switches.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <cstdio>

#include <SDL3/SDL.h>

namespace {

constexpr float SCREEN_ASPECT = 496.0f / 384.0f;   // the sight moves as many pixels up as across
constexpr float STICK_DEAD = 0.15f, STICK_FULL = 0.92f;   // the menus' and DOGFIGHT's (the aim's: STICK DEAD ZONE, stick_shape.h)
constexpr float TRIGGER_DOWN = 0.35f;
constexpr float RUMBLE_STRENGTH[4] = {0.0f, 0.45f, 0.75f, 1.0f};

// Flight sticks SDL knows (T.16000M, Warthog...) may also have a gamepad
// mapping: those are flight sticks first
bool flight_stick(uint32_t id) { return SDL_GetJoystickTypeForID(id) == SDL_JOYSTICK_TYPE_FLIGHT_STICK; }

// One axis of a flight stick, -1..1 with its dead zone (FLIGHT STICK DEAD ZONE for
// the lever; DOGFIGHT's own 4%), straight (no curve: the stick's position is the lever's)
float raw_axis(SDL_Joystick* j, int axis) { return std::max(-1.0f, float(SDL_GetJoystickAxis(j, axis)) / 32767.0f); }
float flight_axis(SDL_Joystick* j, int axis, float dead = 0.04f) { return stick::joystick_axis(raw_axis(j, axis), dead); }

// 1..10 around 5 = 1: each step about 19% faster (stick) or 32% (gyroscope)
float speed_step(int v, float per_doubling) { return std::exp2(float(v - 5) / per_doubling); }

// A stick as it is, -1..1 each way, and its distance from the middle
void stick_raw(SDL_Gamepad* p, SDL_GamepadAxis ax, SDL_GamepadAxis ay, float& sx, float& sy, float& m) {
    sx = std::max(-1.0f, float(SDL_GetGamepadAxis(p, ax)) / 32767.0f), sy = std::max(-1.0f, float(SDL_GetGamepadAxis(p, ay)) / 32767.0f);
    m = std::sqrt(sx * sx + sy * sy);
}

// NicoEngine: these sticks, STICK DEAD ZONE, STICK RESPONSE and JOYSTICK DEAD
// ZONE go to the engine's lever module (modules/lever.cpp's TO DO note) when
// Star Wars Trilogy's controls move there, as The Lost World's did.
//
// A stick with a round dead zone, its travel mapped to 0..1 (stick_shape.h):
// by default on a curve that is gentle near the centre (fine aim) and steep
// at the edge (fast moves). Not too gentle: with a cube the first half of
// the stick barely moved the sight, and together with the game's own sight
// trailing the lever it felt like lag (half way now gives a third of the
// speed, was a fifth). `lever`: STICK AIM LEVER's tilt, not a speed
void pad_stick(SDL_Gamepad* p, SDL_GamepadAxis ax, SDL_GamepadAxis ay, float& x, float& y, float& tilt,
               float dead = STICK_DEAD, int response = stick::CURVE, bool lever = false) {
    float sx, sy, m;
    stick_raw(p, ax, ay, sx, sy, m);
    float t = stick::travel(m, dead, lever ? stick::full_at(true, response) : stick::full_at(false, response));
    if (t <= 0) return;
    float c = stick::response(t, lever, response);
    x += sx / m * c;
    y += sy / m * c;
    tilt = std::max(tilt, t);
}

}  // namespace

bool Gamepads::init() {
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    // The focus is the window's business (poll's `focused`); SDL has no window
    // of its own to judge it by
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    // XInput has no way to the motors in an Xbox One / Series pad's triggers;
    // SDL's raw input driver reaches them through Windows.Gaming.Input (its
    // default correlation). Bluetooth pads go through SDL's HIDAPI driver,
    // which drives them on its own when their firmware allows
    if (trigger_rumble) SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        printf("[gamepad] SDL could not initialize gamepads: %s\n", SDL_GetError());
        return false;
    }
    ok_ = true;
    last_poll_ = SDL_GetTicksNS();
    return true;   // the pads already plugged in arrive as SDL_EVENT_GAMEPAD_ADDED
}

void Gamepads::shutdown() {
    if (!ok_) return;
    for (Slot& s : slot_) {
        if (s.pad) SDL_CloseGamepad(s.pad);
        if (s.joy) SDL_CloseJoystick(s.joy);
    }
    SDL_Quit();
    ok_ = false;
}

int Gamepads::slot_of(uint32_t id) const {
    for (int i = 0; i < MAX; i++)
        if ((slot_[i].pad || slot_[i].joy) && slot_[i].id == id) return i;
    return -1;
}

int Gamepads::free_slot() const {
    for (int i = 0; i < MAX; i++)
        if (!slot_[i].pad && !slot_[i].joy) return i;
    return -1;
}

int Gamepads::connected() const {
    int n = 0;
    for (const PadState& p : state_) n += p.connected;
    return n;
}

void Gamepads::open(uint32_t id) {
    if (slot_of(id) >= 0 || flight_stick(id)) return;   // flight sticks: open_joystick
    int i = free_slot();
    if (i < 0) return;
    SDL_Gamepad* p = SDL_OpenGamepad(id);
    if (!p) return;
    Slot& s = slot_[i];
    s = Slot{};
    s.pad = p;
    s.id = id;
    s.nintendo = SDL_GetGamepadButtonLabel(p, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_B;
    PadState& st = state_[i];
    float x = st.aim_x, y = st.aim_y;
    st = PadState{};
    st.aim_x = x, st.aim_y = y;
    st.connected = true;
    st.playstation = SDL_GetGamepadButtonLabel(p, SDL_GAMEPAD_BUTTON_SOUTH) == SDL_GAMEPAD_BUTTON_LABEL_CROSS;
    const char* name = SDL_GetGamepadName(p);
    st.name = name ? name : "Gamepad";
    st.has_gyro = SDL_GamepadHasSensor(p, SDL_SENSOR_GYRO) && SDL_SetGamepadSensorEnabled(p, SDL_SENSOR_GYRO, true);
    if (st.has_gyro && SDL_GamepadHasSensor(p, SDL_SENSOR_ACCEL)) SDL_SetGamepadSensorEnabled(p, SDL_SENSOR_ACCEL, true);
    changed_ = true;
    s.trigger_motors = SDL_GetBooleanProperty(SDL_GetGamepadProperties(p), SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false);
    printf("[gamepad] %d: %s%s%s\n", i + 1, st.name.c_str(), st.has_gyro ? " (with gyroscope)" : "",
           s.trigger_motors ? " (trigger rumble)" : "");
}

// A joystick SDL has no gamepad mapping for (or a flight stick): it needs a
// stick (two axes) and a button. Wheels, throttles on their own, guitars,
// drums and dance mats are left alone
void Gamepads::open_joystick(uint32_t id) {
    if (slot_of(id) >= 0 || (SDL_IsGamepad(id) && !flight_stick(id))) return;
    const bool throttle = SDL_GetJoystickTypeForID(id) == SDL_JOYSTICK_TYPE_THROTTLE;   // (for DOGFIGHT's own axes only)
    switch (SDL_GetJoystickTypeForID(id)) {
    case SDL_JOYSTICK_TYPE_WHEEL: case SDL_JOYSTICK_TYPE_GUITAR:
    case SDL_JOYSTICK_TYPE_DRUM_KIT: case SDL_JOYSTICK_TYPE_DANCE_PAD: return;
    default: break;
    }
    int i = free_slot();
    if (i < 0) return;
    SDL_Joystick* j = SDL_OpenJoystick(id);
    if (!j) return;
    if (SDL_GetNumJoystickAxes(j) < (throttle ? 1 : 2) || (!throttle && SDL_GetNumJoystickButtons(j) < 1)) {
        SDL_CloseJoystick(j);
        return;
    }
    Slot& s = slot_[i];
    s = Slot{};
    s.joy = j;
    s.id = id;
    s.aux = throttle;
    PadState& st = state_[i];
    float x = st.aim_x, y = st.aim_y;
    st = PadState{};
    st.aim_x = x, st.aim_y = y;
    st.connected = !throttle;   // (a throttle of its own plays nothing by itself: not a pad)
    st.joystick = true;
    const char* name = SDL_GetJoystickName(j);
    st.name = name ? name : "Joystick";
    changed_ = true;
    printf("[gamepad] %d: %s (%s: %d axes, %d buttons, %d hats)\n", i + 1, st.name.c_str(), throttle ? "throttle" : "joystick",
           SDL_GetNumJoystickAxes(j), SDL_GetNumJoystickButtons(j), SDL_GetNumJoystickHats(j));
}

void Gamepads::close(uint32_t id) {
    int i = slot_of(id);
    if (i < 0) return;
    if (slot_[i].pad) SDL_CloseGamepad(slot_[i].pad);
    if (slot_[i].joy) SDL_CloseJoystick(slot_[i].joy);
    slot_[i] = Slot{};
    state_[i].connected = false;
    state_[i].fire = state_[i].reload = state_[i].event = false;
    changed_ = true;
    printf("[gamepad] %d disconnected\n", i + 1);
}

// Gravity, low-passed from the accelerometer, and how much the pad shakes
void Gamepads::accel_sample(Slot& s, const float* a) {
    float m = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if (m < 1.0f) return;
    float d = 0;
    for (int k = 0; k < 3; k++) {
        float n = a[k] / m;
        d += std::fabs(n - s.gravity[k]);
        s.gravity[k] += (n - s.gravity[k]) * 0.05f;
    }
    s.shake += (d - s.shake) * 0.1f;
}

// One gyroscope reading (rad/s): calibration while the pad lies still, then
// sight motion. The turn left/right is taken around the up direction of the
// room ("player space"), so it works the same with the pad flat or upright
void Gamepads::gyro_sample(Slot& s, const float* w, uint64_t time_ns) {
    float dt = s.gyro_time ? float(double(time_ns - s.gyro_time) * 1e-9) : 0.0f;
    s.gyro_time = time_ns;
    if (dt <= 0 || dt > 0.05f) return;
    // Still: slow turning (after the bias) and a steady accelerometer. Half a
    // second of that and the average reading becomes the bias, refined as long
    // as the pad stays put; anything else starts the count again
    float off = 0;
    for (int k = 0; k < 3; k++) off = std::max(off, std::fabs(w[k] - s.bias[k]));
    bool still = off < (s.calibrated ? 0.04f : 0.15f) && s.shake < 0.01f;
    if (still) {
        s.still_time += dt;
        s.still_count++;
        for (int k = 0; k < 3; k++) s.still_sum[k] += w[k];
        if (s.still_time > 0.5f) {
            float keep = s.calibrated ? 0.8f : 0.0f;
            for (int k = 0; k < 3; k++) s.bias[k] = keep * s.bias[k] + (1 - keep) * s.still_sum[k] / float(s.still_count);
            s.calibrated = true;
            s.still_time = 0, s.still_count = 0;
            for (float& v : s.still_sum) v = 0;
        }
    } else {
        s.still_time = 0, s.still_count = 0;
        for (float& v : s.still_sum) v = 0;
    }
    float pitch = w[0] - s.bias[0], wy = w[1] - s.bias[1], wz = w[2] - s.bias[2];
    float yaw = wy * s.gravity[1] + wz * s.gravity[2];
    float most = std::sqrt(wy * wy + wz * wz);
    yaw = std::copysign(std::min(std::fabs(yaw) * 1.41f, most), yaw);
    // Very slow turns are scaled down: the hand's tremor does not shake the sight
    float m = std::sqrt(pitch * pitch + yaw * yaw), tight = 0.03f;
    if (m < tight) pitch *= m / tight, yaw *= m / tight;
    // A screen width per ~45 degrees at speed 5; counter-clockwise is positive
    float k = speed_step(set_.gyro_speed, 2.5f) / 0.8f * dt;
    s.gyro_dx -= yaw * k;
    s.gyro_dy -= pitch * k * SCREEN_ASPECT;
}

void Gamepads::poll(const GamepadSettings& set, bool focused, bool menu) {
    if (!ok_) return;
    set_ = set;
    uint64_t t = SDL_GetTicksNS();
    float dt = std::clamp(float(double(t - last_poll_) * 1e-9), 0.0f, 0.05f);
    last_poll_ = t;
    now_ = double(t) * 1e-9;
    SDL_Event e;
#ifndef _WIN32   // the window's events share the queue: they stay for VkPresenter::pump, which also pumps it
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_LAST - 1) > 0) {
#else
    while (SDL_PollEvent(&e)) {
#endif
        switch (e.type) {
        case SDL_EVENT_GAMEPAD_ADDED: open(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED: close(e.gdevice.which); break;
        case SDL_EVENT_JOYSTICK_ADDED: open_joystick(e.jdevice.which); break;
        case SDL_EVENT_JOYSTICK_REMOVED: close(e.jdevice.which); break;
        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: {
            int i = slot_of(e.gsensor.which);
            if (i < 0) break;
            if (e.gsensor.sensor == SDL_SENSOR_GYRO) gyro_sample(slot_[i], e.gsensor.data, e.gsensor.sensor_timestamp);
            else if (e.gsensor.sensor == SDL_SENSOR_ACCEL) accel_sample(slot_[i], e.gsensor.data);
            break;
        }
        default: break;
        }
    }
    for (int i = 0; i < MAX; i++) {
        Slot& s = slot_[i];
        PadState& st = state_[i];
        st.aimed = st.start = st.back = false;
        if (s.joy && s.aux) continue;   // (a throttle of its own: read_joysticks only)
        if (s.joy) poll_joystick(s, st, set, focused, menu);
        if (!s.pad) continue;
        SDL_Gamepad* p = s.pad;
        float gdx = s.gyro_dx, gdy = s.gyro_dy;
        s.gyro_dx = s.gyro_dy = 0;
        // Buttons and triggers, with what changed since the last poll
        bool now_down[32] = {};
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; b++) now_down[b] = SDL_GetGamepadButton(p, SDL_GamepadButton(b));
        bool lt = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > int(TRIGGER_DOWN * 32767);
        bool rt = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > int(TRIGGER_DOWN * 32767);
        auto down = [&](SDL_GamepadButton b) { return now_down[b]; };
        auto pressed = [&](SDL_GamepadButton b) { return now_down[b] && !s.buttons[b]; };
        bool lt_pressed = lt && !s.left_trigger, rt_pressed = rt && !s.right_trigger;
        float lx = 0, ly = 0, ltilt = 0;   // the left stick alone, for the menus and DOGFIGHT (their own dead zone)
        pad_stick(p, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, lx, ly, ltilt);
        {
            float sx, sy, ml, mr;   // (how far they are pushed, for the menu's LIVE bar)
            stick_raw(p, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, sx, sy, ml);
            stick_raw(p, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, sx, sy, mr);
            st.raw_push = focused ? std::min(std::max(ml, mr), 1.0f) : 0.0f;
        }
        {
            float rx = 0, ry = 0, rtilt = 0;
            pad_stick(p, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, rx, ry, rtilt);
            bool live = focused && !menu;
            st.fly[0] = live ? lx : 0, st.fly[1] = live ? ly : 0, st.fly[2] = live ? rx : 0, st.fly[3] = live ? ry : 0;
            // The engines on the shoulder buttons (left slower, right faster), the cannons on the right trigger
            st.fly_triggers[0] = live && now_down[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] ? 1.0f : 0.0f;
            st.fly_triggers[1] = live && now_down[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] ? 1.0f : 0.0f;
            st.fly_fire = live && SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000;
            st.fly_accept = live && now_down[SDL_GAMEPAD_BUTTON_SOUTH];
            st.fly_back = live && now_down[SDL_GAMEPAD_BUTTON_EAST];
            st.fly_lock = live && now_down[SDL_GAMEPAD_BUTTON_WEST];
            st.fly_view = live && now_down[SDL_GAMEPAD_BUTTON_NORTH];
            st.fly_drift = live && SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8000;
            st.fly_dpad[0] = live ? float(now_down[SDL_GAMEPAD_BUTTON_DPAD_RIGHT]) - float(now_down[SDL_GAMEPAD_BUTTON_DPAD_LEFT]) : 0;
            st.fly_dpad[1] = live ? float(now_down[SDL_GAMEPAD_BUTTON_DPAD_DOWN]) - float(now_down[SDL_GAMEPAD_BUTTON_DPAD_UP]) : 0;
        }
        // The aim: both sticks, with STICK DEAD ZONE and STICK RESPONSE
        const float dead = float(std::clamp(set.dead, 0, stick::DEAD_MOST)) / 100.0f;
        float ax = 0, ay = 0, tilt = 0;
        pad_stick(p, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, ax, ay, tilt, dead, set.response);
        pad_stick(p, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, ax, ay, tilt, dead, set.response);
        const float inv_x = set.invert & 1 ? -1.0f : 1.0f, inv_y = set.invert & 2 ? -1.0f : 1.0f;   // not in the menus
        ax *= inv_x, ay *= inv_y;
        bool any = lt || rt || tilt > 0 || std::fabs(gdx) + std::fabs(gdy) > 0.002f;
        for (int b = 0; b < 32; b++) any |= now_down[b];
        if (any && focused) st.last_used = now_;

        if (!focused) {
            st.fire = st.reload = st.event = false;
            s.full_tilt = 0;
        } else if (menu) {
            st.fire = st.reload = st.event = false;
            s.full_tilt = 0;
            SDL_GamepadButton accept = s.nintendo ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH;
            SDL_GamepadButton back = s.nintendo ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST;
            if (pressed(SDL_GAMEPAD_BUTTON_NORTH)) keys_.push_back(PadKey::Page);
            if (pressed(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) || lt_pressed) keys_.push_back(PadKey::TabPrev);
            if (pressed(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) || rt_pressed) keys_.push_back(PadKey::TabNext);
            // Direction: the d-pad or the left stick past half way, repeated while held
            int dir = down(SDL_GAMEPAD_BUTTON_DPAD_UP) ? 0 : down(SDL_GAMEPAD_BUTTON_DPAD_DOWN) ? 1
                    : down(SDL_GAMEPAD_BUTTON_DPAD_LEFT) ? 2 : down(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) ? 3 : -1;
            if (dir < 0 && std::max(std::fabs(lx), std::fabs(ly)) > 0.35f)
                dir = std::fabs(ly) >= std::fabs(lx) ? (ly < 0 ? 0 : 1) : (lx < 0 ? 2 : 3);
            menu_keys(s, pressed(accept), pressed(back) || pressed(SDL_GAMEPAD_BUTTON_BACK), pressed(SDL_GAMEPAD_BUTTON_START), dir);
        } else {
            s.dir = -1;
            st.fire = rt || down(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) || down(SDL_GAMEPAD_BUTTON_SOUTH);
            st.reload = lt || down(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) || down(SDL_GAMEPAD_BUTTON_EAST);
            st.event = down(SDL_GAMEPAD_BUTTON_WEST);   // Star Wars' EVENT button: X
            st.start = pressed(SDL_GAMEPAD_BUTTON_START);
            st.back = pressed(SDL_GAMEPAD_BUTTON_BACK);
            // Sticks: screen widths per second, up to 70% faster after a moment at full tilt
            float speed = 1.8f * speed_step(set.stick_speed, 4.0f);   // the sight crosses the whole (wider) view
            s.full_tilt = tilt >= 1.0f ? s.full_tilt + dt : 0.0f;
            speed *= 1.0f + 0.7f * std::clamp((s.full_tilt - 0.12f) / 0.3f, 0.0f, 1.0f);
            float dx = ax * speed * dt, dy = ay * speed * dt * SCREEN_ASPECT;
            bool gyro = set.gyro && st.has_gyro;
            if (!gyro) gdx = gdy = 0;
            // Not the gyroscope's drift and tremor while the pad lies on the desk
            bool moved = tilt > 0 || std::fabs(gdx) + std::fabs(gdy) > 0.0005f;
            if (pressed(SDL_GAMEPAD_BUTTON_LEFT_STICK) || pressed(SDL_GAMEPAD_BUTTON_RIGHT_STICK)) {
                st.aim_x = st.aim_y = 0.5f;
                st.aimed = true;
            }
            float pull_x = 0, pull_y = 0;
            assist(s, st, set, dt, tilt, dx, dy, gdx, gdy, pull_x, pull_y);
            dx += gdx + pull_x, dy += gdy + pull_y;
            // STICK AIM LEVER (or SWT_PAD_ABSOLUTE): the stick is the lever itself
            // (absolute position, back to the centre when let go), as on the cabinet.
            // By default the sticks move the sight as in Lost World and the lever
            // follows it (the sight stays where it is left)
            static const bool absolute_env = swt_env_on("SWT_PAD_ABSOLUTE");
            st.sight_aim = !set.lever && !absolute_env;
            if (set.lever || absolute_env) {
                // Gentle near the centre, still the whole travel at the edge
                // (CURVE); LINEAR: straight, the whole lever at 85%, as MAME's
                float lvx = 0, lvy = 0, ltilt2 = 0;
                pad_stick(p, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, lvx, lvy, ltilt2, dead, set.response, true);
                pad_stick(p, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, lvx, lvy, ltilt2, dead, set.response, true);
                lvx *= inv_x, lvy *= inv_y;
                float tx = std::clamp(0.5f + 0.5f * lvx, 0.0f, 1.0f), ty = std::clamp(0.5f + 0.5f * lvy, 0.0f, 1.0f);
                if (set.response == stick::LINEAR) {   // (as MAME: where the stick is, at once)
                    st.aim_x = tx, st.aim_y = ty;
                } else {
                    // A real lever takes a moment to swing over: the position follows
                    // the stick at most LEVER_SPEED per second (centre to side in 1/6 s
                    // at STICK SPEED 5; each step about 19% faster or slower). The
                    // game's sight already trails the lever, so more than this felt late
                    const float LEVER_SPEED = 3.0f * speed_step(set.stick_speed, 4.0f);
                    float step = LEVER_SPEED * dt;
                    st.aim_x += std::clamp(tx - st.aim_x, -step, step);
                    st.aim_y += std::clamp(ty - st.aim_y, -step, step);
                }
                if (moved) st.aimed = true;
            } else if (dx != 0 || dy != 0) {
                st.aim_x = std::clamp(st.aim_x + dx, 0.0f, 1.0f);
                st.aim_y = std::clamp(st.aim_y + dy, 0.0f, 1.0f);
                if (moved) st.aimed = true;
            }
        }
        std::copy(std::begin(now_down), std::end(now_down), std::begin(s.buttons));
        s.left_trigger = lt, s.right_trigger = rt;
    }
    read_joysticks(focused);
}

// The pads and joysticks as plain joysticks, for the keys of OPTIONS >
// GUNS > KEYS: each one's name, maker and product, and its buttons by
// SDL's numbers (a pad's raw ones, not its gamepad buttons)
void Gamepads::read_joysticks(bool focused) {
    std::vector<nico::Joystick> all;
    std::vector<flight::Device> devices;
    uint32_t ids[MAX] = {};
    for (int i = 0; i < MAX; i++) {
        const Slot& s = slot_[i];
        SDL_Joystick* j = s.pad ? SDL_GetGamepadJoystick(s.pad) : s.joy;
        if (!j) continue;
        nico::Joystick stick;
        const char* name = SDL_GetJoystickName(j);
        stick.name = name ? name : "";
        stick.vendor = SDL_GetJoystickVendor(j), stick.product = SDL_GetJoystickProduct(j);
        const int buttons = std::max(0, SDL_GetNumJoystickButtons(j));
        stick.down.assign(size_t(buttons), false);
        // (the same device at the last poll: what it held then)
        const nico::Joystick* was = nullptr;
        for (size_t k = 0; k < joysticks_.size(); k++)
            if (joystick_ids_[k] == s.id) was = &joysticks_[k];
        for (int b = 0; b < buttons && focused; b++) {
            stick.down[size_t(b)] = SDL_GetJoystickButton(j, b);
            if (stick.down[size_t(b)] && (!was || size_t(b) >= was->down.size() || !was->down[size_t(b)])) stick.pressed.push_back(b);
        }
        if (!stick.pressed.empty() && s.pad) last_used_id_ = s.id;   // (a pad, not a flight stick: BUTTON PROMPTS)
        // ... and its axes as they are, for DOGFIGHT's own axes
        flight::Device dev;
        dev.name = stick.name, dev.vendor = stick.vendor, dev.product = stick.product;
        dev.slot = i, dev.pad = s.pad != nullptr, dev.joystick = s.pad == nullptr;
        const int axes = std::max(0, SDL_GetNumJoystickAxes(j));
        dev.axes.assign(size_t(axes), 0.0f);
        for (int a = 0; a < axes && focused; a++) dev.axes[size_t(a)] = std::max(-1.0f, float(SDL_GetJoystickAxis(j, a)) / 32767.0f);
        devices.push_back(std::move(dev));
        ids[all.size()] = s.id;
        all.push_back(std::move(stick));
    }
    joysticks_ = std::move(all);
    devices_ = std::move(devices);
    std::copy(std::begin(ids), std::end(ids), std::begin(joystick_ids_));
}

int Gamepads::last_used() const {
    int first = -1;
    for (int i = 0; i < MAX; i++) {
        if (!state_[i].connected) continue;
        if (last_used_id_ && slot_[i].id == last_used_id_) return i;
        if (first < 0) first = i;
    }
    return first;
}

// Accept, back and START pressed, and the direction held (0 up, 1 down,
// 2 left, 3 right, -1 none), repeated while held
void Gamepads::menu_keys(Slot& s, bool accept, bool back, bool start, int dir) {
    if (accept) keys_.push_back(PadKey::Accept);
    if (back) keys_.push_back(PadKey::Back);
    if (start) keys_.push_back(PadKey::Start);
    if (dir != s.dir || (dir >= 0 && now_ >= s.next_repeat)) {
        if (dir >= 0) {
            static const PadKey DIRS[4] = {PadKey::Up, PadKey::Down, PadKey::Left, PadKey::Right};
            keys_.push_back(DIRS[dir]);
            s.next_repeat = now_ + (dir != s.dir ? 0.4 : 0.11);
        }
        s.dir = dir;
    }
}

// A flight stick or other plain joystick. Its stick is the lever: the sight
// goes where the stick is held and back to the centre when it is let go, with
// no curve, speed-up or aim assist (the hand already does what the cabinet's
// yoke asked of it). Buttons by number: 1 fire, 2 the other trigger, 3 EVENT
// (Star Wars; Lost World: reload too), 4 BACK (coin), 5 START. In the menus
// the hat or the stick past half way move, 1 accepts, 2 goes back
void Gamepads::poll_joystick(Slot& s, PadState& st, const GamepadSettings& set, bool focused, bool menu) {
    SDL_Joystick* j = s.joy;
    bool now_down[32] = {};
    int nb = std::min(SDL_GetNumJoystickButtons(j), 32);
    for (int b = 0; b < nb; b++) now_down[b] = SDL_GetJoystickButton(j, b);
    auto pressed = [&](int b) { return now_down[b] && !s.buttons[b]; };
    // The lever: FLIGHT STICK DEAD ZONE; DOGFIGHT keeps its own
    const float dead = float(std::clamp(set.joy_dead, 0, stick::JOY_DEAD_MOST)) / 100.0f;
    float x = flight_axis(j, 0, dead), y = flight_axis(j, 1, dead);
    st.raw_push = focused ? std::max(std::fabs(raw_axis(j, 0)), std::fabs(raw_axis(j, 1))) : 0.0f;
    {   // DOGFIGHT: the throttle lever (third axis, pushed forward = -1) and the twist (fourth), where there are any
        int axes = SDL_GetNumJoystickAxes(j);
        bool live = focused && !menu;
        st.fly[0] = live ? flight_axis(j, 0) : 0, st.fly[1] = live ? flight_axis(j, 1) : 0;
        st.fly[2] = live && axes > 3 ? flight_axis(j, 3) : 0;
        st.has_throttle = axes > 2;
        if (axes > 2) st.fly_throttle = 0.5f - 0.5f * float(SDL_GetJoystickAxis(j, 2)) / 32767.0f;
    }
    uint8_t hat = SDL_GetNumJoystickHats(j) > 0 ? SDL_GetJoystickHat(j, 0) : SDL_HAT_CENTERED;
    bool any = x != 0 || y != 0 || hat != SDL_HAT_CENTERED;
    for (bool d : now_down) any |= d;
    if (any && focused) st.last_used = now_;

    st.fly_fire = focused && !menu && now_down[0];
    st.fly_lock = focused && !menu && now_down[1];
    st.fly_view = focused && !menu && now_down[2];
    st.fly_drift = focused && !menu && now_down[3];
    st.fly_dpad[0] = focused && !menu ? float(bool(hat & SDL_HAT_RIGHT)) - float(bool(hat & SDL_HAT_LEFT)) : 0;
    st.fly_dpad[1] = focused && !menu ? float(bool(hat & SDL_HAT_DOWN)) - float(bool(hat & SDL_HAT_UP)) : 0;
    if (!focused) {
        st.fire = st.reload = st.event = false;
    } else if (menu) {
        st.fire = st.reload = st.event = false;
        int dir = hat & SDL_HAT_UP ? 0 : hat & SDL_HAT_DOWN ? 1 : hat & SDL_HAT_LEFT ? 2 : hat & SDL_HAT_RIGHT ? 3 : -1;
        if (dir < 0 && std::max(std::fabs(x), std::fabs(y)) > 0.5f)
            dir = std::fabs(y) >= std::fabs(x) ? (y < 0 ? 0 : 1) : (x < 0 ? 2 : 3);
        menu_keys(s, pressed(0), pressed(1) || pressed(3), pressed(4), dir);
    } else {
        s.dir = -1;
        st.fire = now_down[0];
        st.reload = now_down[1];
        st.event = now_down[2];
        st.back = pressed(3);
        st.start = pressed(4);
        if (set.invert & 1) x = -x;
        if (set.invert & 2) y = -y;
        float ax = 0.5f + 0.5f * x, ay = 0.5f + 0.5f * y;
        // Aims once moved from where it was (the mouse may have the sight now:
        // a resting stick does not take it back)
        if (std::fabs(ax - s.stick_x) + std::fabs(ay - s.stick_y) > 0.004f) {
            st.aim_x = s.stick_x = ax, st.aim_y = s.stick_y = ay;
            st.aimed = true;
        }
    }
    std::copy(std::begin(now_down), std::end(now_down), std::begin(s.buttons));
}

// Aim assist on the target under the sight, or within a few pixels of it:
// the sticks (and less so the gyroscope) slow down over it, the sight
// follows it as it moves, and while a stick is moving it is drawn gently
// towards its middle. `dx`, `dy` (sticks) and `gx`, `gy` (gyroscope) are
// scaled in place; `px`, `py` is the pull to add
void Gamepads::assist(Slot& s, const PadState& st, const GamepadSettings& set, float dt, float tilt, float& dx,
                      float& dy, float& gx, float& gy, float& px, float& py) {
    static const float STRENGTH[4] = {0.0f, 0.5f, 0.8f, 1.0f};
    float k = STRENGTH[std::clamp(set.assist, 0, 3)];
    const float W = 496, H = 384, MARGIN = 14;   // pixels of the game screen
    const AimTarget* best = nullptr;
    float best_d = MARGIN;
    for (const AimTarget& t : targets_) {   // distance from the sight to the box (0 inside)
        float ox = std::max({t.x0 - st.aim_x, 0.0f, st.aim_x - t.x1}) * W;
        float oy = std::max({t.y0 - st.aim_y, 0.0f, st.aim_y - t.y1}) * H;
        float d = std::sqrt(ox * ox + oy * oy);
        if (d < best_d || (d == 0 && best_d == 0 && (t.x1 - t.x0) * (t.y1 - t.y0) < (best->x1 - best->x0) * (best->y1 - best->y0)))
            best = &t, best_d = d;   // the smallest of the boxes the sight is in: the nearer one in front
    }
    if (k <= 0 || !best) {
        s.locked = false;
        return;
    }
    float near = 1 - best_d / MARGIN;   // 1 on the target, 0 at the edge of the margin
    float cx = (best->x0 + best->x1) / 2, cy = (best->y0 + best->y1) / 2;
    float slow = 1 - 0.55f * k * near;
    dx *= slow, dy *= slow;
    gx *= 1 - 0.3f * k * near, gy *= 1 - 0.3f * k * near;
    // Following: the target's motion since the last poll, if it is the same one
    if (s.locked && std::fabs(cx - s.lock_x) * W < 25 && std::fabs(cy - s.lock_y) * H < 25) {
        px += (cx - s.lock_x) * 0.7f * k * near;
        py += (cy - s.lock_y) * 0.7f * k * near;
    }
    if (tilt > 0) {
        float f = std::min(1.0f, 4.0f * dt) * 0.35f * k * near * tilt;
        px += (cx - st.aim_x) * f;
        py += (cy - st.aim_y) * f;
    }
    s.locked = true;
    s.lock_x = cx, s.lock_y = cy;
}

void Gamepads::set_aim(int i, float x, float y) {
    state_[i].aim_x = std::clamp(x, 0.0f, 1.0f);
    state_[i].aim_y = std::clamp(y, 0.0f, 1.0f);
}

std::vector<PadKey> Gamepads::take_keys() {
    std::vector<PadKey> k;
    k.swap(keys_);
    return k;
}

void Gamepads::rumble(int i, float low, float high, int ms) {
    if (slot_[i].joy) {   // the few flight sticks with a motor
        float k = RUMBLE_STRENGTH[std::clamp(set_.rumble, 0, 3)] * 65535.0f;
        SDL_RumbleJoystick(slot_[i].joy, Uint16(std::clamp(low, 0.0f, 1.0f) * k), Uint16(std::clamp(high, 0.0f, 1.0f) * k),
                           Uint32(ms));
    }
    if (!slot_[i].pad) return;
    float k = RUMBLE_STRENGTH[std::clamp(set_.rumble, 0, 3)] * 65535.0f;
    SDL_RumbleGamepad(slot_[i].pad, Uint16(std::clamp(low, 0.0f, 1.0f) * k), Uint16(std::clamp(high, 0.0f, 1.0f) * k),
                      Uint32(ms));
}

void Gamepads::rumble_triggers(int i, float left, float right, int ms) {
    Slot& s = slot_[i];
    if (!s.pad || set_.rumble <= 0 || set_.trigger_rumble <= 0) return;
    // (raw input knows a pad's trigger motors only once it has matched the
    // pad with Windows.Gaming.Input, after its first input: asked again then)
    if (!s.trigger_motors) {
        s.trigger_motors = SDL_GetBooleanProperty(SDL_GetGamepadProperties(s.pad), SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false);
        if (!s.trigger_motors) return;
        printf("[gamepad] %d: trigger rumble\n", i + 1);
    }
    float k = RUMBLE_STRENGTH[std::clamp(set_.rumble, 0, 3)] * std::clamp(set_.trigger_rumble, 0, 100) / 100.0f * 65535.0f;
    SDL_RumbleGamepadTriggers(s.pad, Uint16(std::clamp(left, 0.0f, 1.0f) * k), Uint16(std::clamp(right, 0.0f, 1.0f) * k),
                              Uint32(ms));
}
