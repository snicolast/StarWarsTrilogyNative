// Gamepads through SDL3's gamepad subsystem (no SDL window): Xbox,
// DualSense / DualShock 4, Switch Pro, Joy-Con and the rest SDL knows.
// The window thread polls them. In the game each pad aims like a light gun
// (the sticks move its sight, with a response curve and a speed-up at full
// tilt; the gyroscope moves it too on pads that have one; an aim assist
// slows it over the dinosaurs and follows them), fires, reloads
// and vibrates; in the menus it sends PadKeys. Every pad plays player 1
// (app_input.cpp: whichever moved last aims).
//
// Buttons (positions, so the same on every pad):
//   fire    R2, R1, bottom face button      reload  L2, L1, left / right face buttons
//   START   join the game (credit + start) or pause during one
//   BACK    pause (Share, View, -)           L3 / R3 sight to the centre
//   menus   d-pad or left stick, A to accept and B to go back (on Nintendo
//           pads the A and B they print), L1 / R1 change the settings tab
//
// Flight sticks (Thrustmaster T.Flight HOTAS, Logitech Extreme 3D and the
// other joysticks SDL does not know as a gamepad) are opened as plain
// joysticks: their stick is the lever itself (absolute, as on the cabinet's
// yoke), first button fire, second the other trigger, third EVENT, fourth
// coin (BACK), fifth START; the hat and the stick move in the menus.
// A throttle that is a USB device of its own (SDL's THROTTLE joysticks) is
// opened too, but plays nothing by itself: only DOGFIGHT's own axes and
// buttons (flight_bindings.h) and KEYS read it
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "controls.h"   // NicoEngine's nico::Joystick (its frame/)
#include "flight_bindings.h"
#include "stick_shape.h"

struct SDL_Gamepad;
struct SDL_Joystick;

struct GamepadSettings {
    int stick_speed = 5;   // 1..10: sight speed with the sticks
    bool gyro = false;     // the gyroscope moves the sight (off until turned on: it surprised stick players)
    int gyro_speed = 5;    // 1..10
    int rumble = 2;        // vibration: 0 off, 1 low, 2 medium, 3 high
    int assist = 1;        // aim assist: 0 off, 1 low, 2 medium, 3 high
    bool lever = false;    // the sticks are the flight lever itself (back to the centre when let go), as on the cabinet
    int invert = 0;        // the sticks' axes turned round: bit 0 x, bit 1 y
    int trigger_rumble = 100;   // the triggers' own motors (Xbox One / Series pads), % of the vibration's strength
    // OPTIONS > CONTROLS (stick_shape.h): the sticks' dead zone (% of their
    // travel), their response (stick::CURVE or LINEAR) and a flight stick's dead zone (%)
    int dead = stick::DEAD_DEFAULT;
    int response = stick::CURVE;
    int joy_dead = stick::JOY_DEAD_DEFAULT;
};

// Something to shoot at, as a box in fractions of the original 4:3 screen
struct AimTarget {
    float x0, y0, x1, y1;
};

// What the pads send to the menus (any pad)
enum class PadKey { Up, Down, Left, Right, Accept, Back, TabPrev, TabNext, Page, Start };   // Page: Y (G, a game's GitHub page)

struct PadState {
    bool connected = false, has_gyro = false;
    bool playstation = false;   // a DualShock or DualSense: cross, circle, square, triangle (DOGFIGHT's help draws them)
    std::string name;
    float aim_x = 0.5f, aim_y = 0.5f;   // sight, as a fraction of the original 4:3 screen
    bool aimed = false;                 // the sticks or the gyroscope moved it on purpose in the last poll
    bool fire = false, reload = false, event = false;  // held
    bool start = false, back = false;   // pressed since the last poll
    double last_used = -1e9;            // seconds (poll clock) of its last input
    // Flying (DOGFIGHT): the sticks as they are held, -1..1 with their dead
    // zone (left x, y, right x, y; a flight stick: its x, y and twist), the
    // engines (shoulder buttons: slower, faster) 0 or 1, and a flight stick's throttle lever 0..1 (has_throttle)
    float fly[4] = {}, fly_triggers[2] = {}, fly_throttle = 0;
    bool fly_fire = false;   // DOGFIGHT's cannons: right trigger (the shoulder buttons are its throttle); a flight stick's trigger
    bool fly_accept = false;   // ... its question and cards: A (not a shot: going on from a card fired once)
    bool fly_back = false;     // ... and back out of its question and records: B
    bool fly_drift = false;    // ... and its braking turn: left trigger; a flight stick's fourth button
    bool fly_view = false;     // ... and its cockpit shown or hidden: Y; a flight stick's third button
    float fly_dpad[2] = {};    // ... and its own menus (MENU, initials, records): the d-pad or a flight stick's hat, -1..1 (x right, y down)
    bool fly_lock = false;   // DOGFIGHT's target lock: X; a flight stick's second button
    bool has_throttle = false;
    bool joystick = false;   // a flight stick or other plain joystick, not a gamepad
    // How far it is pushed now, as it gives it (no dead zone), 0..1: a pad's
    // stick pushed the most, a joystick's axis (x or y) the most; the
    // menu's LIVE bar under STICK DEAD ZONE, STICK RESPONSE and FLIGHT STICK DEAD ZONE
    float raw_push = 0;
    // The sticks move the sight (STICK AIM SIGHT, a gamepad): it skips the
    // game's dead band in the lever's middle (app_input.cpp)
    bool sight_aim = false;
};

class Gamepads {
public:
    static constexpr int MAX = 4;

    bool init();   // false: no gamepads this run (the game works without them)
    void shutdown();
    // Trigger rumble asks SDL to open Xbox pads through raw input (with
    // Windows.Gaming.Input, which drives the trigger motors) instead of
    // XInput, which cannot: init() reads it (--no-trigger-rumble: off)
    bool trigger_rumble = true;
    // Reads the pads. `focused`: the window is in front (otherwise the pads
    // are idle); `menu`: a menu has the controls, so the d-pad, the left stick
    // and the buttons become PadKeys and the sight stays where it is
    void poll(const GamepadSettings& s, bool focused, bool menu);
    double now() const { return now_; }
    const PadState& pad(int i) const { return state_[i]; }
    int connected() const;
    bool changed() { bool c = changed_; changed_ = false; return c; }   // a pad came or went
    // Moves a pad's sight (it follows the mouse while the mouse aims)
    void set_aim(int i, float x, float y);
    std::vector<PadKey> take_keys();
    // What is on screen to shoot at, for the aim assist (each new game frame)
    void set_targets(std::vector<AimTarget> targets) { targets_ = std::move(targets); }
    // Vibration, 0..1 per motor, scaled by the settings' strength; the
    // triggers' own motors where the pad has them (Xbox One and later; also
    // scaled by TRIGGER RUMBLE, nothing on pads without them)
    void rumble(int i, float low, float high, int ms);
    void rumble_triggers(int i, float left, float right, int ms);
    // Every pad and joystick as a plain joystick (NicoEngine's nico::Joystick:
    // its name, maker, product and raw buttons, those pressed since the last
    // poll), for OPTIONS > GUNS > KEYS (key_bindings.h). Nothing held
    // while the window is in the background
    const std::vector<nico::Joystick>& joysticks() const { return joysticks_; }
    // The pad whose button was pressed last (the first connected until one
    // is; -1 none), for BUTTON PROMPTS: which pad's buttons the menus draw
    int last_used() const;
    // Every pad and joystick (a throttle of its own too) with its raw axes,
    // in the order of joysticks(), for DOGFIGHT's own axes (flight_bindings.h)
    const std::vector<flight::Device>& devices() const { return devices_; }

private:
    struct Slot {
        SDL_Gamepad* pad = nullptr;
        SDL_Joystick* joy = nullptr;   // a flight stick or other joystick that is no gamepad (pad null)
        bool aux = false;              // a throttle of its own: read as a device (devices(), joysticks()), not a pad
        uint32_t id = 0;
        bool nintendo = false;   // A on the right: accept and back swap
        bool trigger_motors = false;   // SDL can drive the motors in its triggers
        bool buttons[32] = {}, left_trigger = false, right_trigger = false;
        float full_tilt = 0;     // seconds with a stick held all the way
        // Gyroscope: sight motion gathered since the last poll, the bias
        // learnt while the pad lies still, and gravity (which way is up)
        float gyro_dx = 0, gyro_dy = 0;
        uint64_t gyro_time = 0;
        float bias[3] = {}, still_sum[3] = {};
        float still_time = 0;
        int still_count = 0;
        bool calibrated = false;
        float gravity[3] = {0, 1, 0}, shake = 0;
        // Aim assist: the middle of the target it was on at the last poll
        bool locked = false;
        float lock_x = 0, lock_y = 0;
        // Menu direction held, for the key repeat
        int dir = -1;
        double next_repeat = 0;
        float stick_x = 0.5f, stick_y = 0.5f;   // a joystick's lever at the last poll
    };
    void open(uint32_t id);
    void open_joystick(uint32_t id);
    void close(uint32_t id);
    int free_slot() const;
    void poll_joystick(Slot& s, PadState& st, const GamepadSettings& set, bool focused, bool menu);
    void menu_keys(Slot& s, bool accept, bool back, bool start, int dir);
    int slot_of(uint32_t id) const;
    void read_joysticks(bool focused);
    void gyro_sample(Slot& s, const float* w, uint64_t time_ns);
    void accel_sample(Slot& s, const float* a);
    void assist(Slot& s, const PadState& st, const GamepadSettings& set, float dt, float tilt, float& dx, float& dy,
                float& gx, float& gy, float& px, float& py);

    bool ok_ = false, changed_ = false;
    Slot slot_[MAX];
    PadState state_[MAX];
    std::vector<PadKey> keys_;
    std::vector<nico::Joystick> joysticks_;
    std::vector<flight::Device> devices_;
    uint32_t joystick_ids_[MAX] = {};   // each one's slot id, as joysticks_
    uint32_t last_used_id_ = 0;        // last_used's slot id (0: none yet)
    std::vector<AimTarget> targets_;
    GamepadSettings set_;
    double now_ = 0;
    uint64_t last_poll_ = 0;
};
