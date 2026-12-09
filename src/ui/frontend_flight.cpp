// OPTIONS > CONTROLS > DOGFIGHT - FLIGHT and DOGFIGHT - BUTTONS: DOGFIGHT's
// own axes (pitch, roll, yaw, throttle) and buttons (fire, target lock,
// cockpit view, braking turn), as Sega Rally 2's WHEEL tab sets its wheel:
// a row each, Enter (A, a click) and the control is listened for (SET
// CONTROL, a window over the page) until one moves or is pressed; FLIGHT
// SETUP asks for all of them, one after the other. The panel shows what the
// axes give now. Only DOGFIGHT reads them (flight_bindings.h); app.cpp keeps
// them in save/dogfight_controls.ini and hands over the joysticks every refresh
#include "frontend.h"
#include "frontend_style.h"
#include "settings.h"   // NicoEngine's input names (its frame/)

#include <algorithm>
#include <cmath>
#include <cwctype>

using namespace frontend_style;

namespace {

constexpr uint32_t PAGE_TEXT = 0xEEF3FA, PAGE_DIM = 0x8A98AC, PAGE_FAINT = 0x56627A, PAGE_LINE = 0x3A4458;   // (the settings page's)
constexpr uint32_t GROUP_BLUE = 0x5FB2FF, NOTE = 0xE8C890, BAR = 0x1A2234;
constexpr int CONTROLS = int(flight::AXES) + int(flight::BUTTONS);   // (the rows that listen, in that order)

// Not the press that started the listening (a key's repeat, the pad's A)
constexpr double SETTLE = 0.25;

double seconds() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / double(freq.QuadPart);
}

std::wstring wide(const std::string& s) {   // (the devices' and inputs' names: plain ASCII)
    std::wstring out;
    for (unsigned char c : s) out += wchar_t(c);
    return out;
}

std::wstring upper(std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(std::towupper(c));
    return s;
}

// A button's input as the rows show it: "BUTTON 3  -  T.16000M", "F", "MOUSE 4"
std::wstring input_text(int code) {
    if (code <= 0) return L"";
    if (nico::is_joy_input(code)) return L"BUTTON " + std::to_wstring(nico::input_button(code)) + L"  -  " + upper(wide(nico::input_device(code)));
    return upper(wide(nico::input_label(code)));
}

// What each control asks the player to do while it listens, and more about it
struct Ask {
    const wchar_t* action;
    const wchar_t* more;
};
constexpr Ask ASK[CONTROLS] = {
    {L"PULL THE STICK ALL THE WAY BACK", L"Any device: a stick, a throttle of its own, pedals.  The way you move it is nose up"},
    {L"MOVE THE STICK ALL THE WAY RIGHT", L"Or the control you want to roll with (a twist, a rocker).  The way you move it rolls right"},
    {L"TWIST THE STICK RIGHT, OR PUSH THE RIGHT PEDAL", L"The way you move it turns the nose right"},
    {L"PULL THE THROTTLE BACK, THEN ALL THE WAY FORWARD", L"Leave it at the front: that end is full speed"},
    {L"PRESS THE BUTTON OR KEY TO FIRE", L"A joystick's button (a throttle's too), a key, or the mouse's middle, 4 or 5 button"},
    {L"PRESS THE BUTTON OR KEY FOR THE TARGET LOCK", L"A joystick's button (a throttle's too), a key, or the mouse's middle, 4 or 5 button"},
    {L"PRESS THE BUTTON OR KEY FOR THE COCKPIT VIEW", L"A joystick's button (a throttle's too), a key, or the mouse's middle, 4 or 5 button"},
    {L"PRESS THE BUTTON OR KEY FOR THE BRAKING TURN", L"A joystick's button (a throttle's too), a key, or the mouse's middle, 4 or 5 button"},
};

// The keys that stay what they are (the pause, the program's own)
bool kept_key(int vk) { return vk == VK_ESCAPE || vk == VK_F2 || vk == VK_F3 || vk == VK_F9 || vk == VK_F11 || vk == VK_F12; }

}   // namespace

void Frontend::flight_items(std::vector<Item>& all) const {
    static const wchar_t* const AXIS_ABOUT[flight::AXES] = {
        L"Nose up and down.  ", L"Right wing down, left wing down.  ", L"Nose left and right.  ",
        L"Speed: the throttle lever's place is the speed.  "};
    static const wchar_t* const BUTTON_ABOUT[flight::BUTTONS] = {
        L"The cannons, while held.  ", L"Takes the next enemy, from the nearest the nose outwards.  ",
        L"Shows or hides the cockpit.  ", L"While held: the engines cut and the ship turns tight.  "};
    const std::wstring axis_tail =
        L"Enter, then move the control you want for it: any stick, a throttle of its own, pedals.  Left / Right: invert.  "
        L"Del: the usual again.  A device given one keeps only the axes given to it.  Only DOGFIGHT uses these: the arcade game keeps the cabinet's yoke";
    const std::wstring button_tail =
        L"Enter, then press the button or key you want for it.  Del: the usual again.  The keys and a gamepad's buttons keep working; "
        L"a joystick given one keeps only the buttons given to it";
    const std::wstring usual = L".  USUAL: the gamepad's, a flight stick's own (its x, y, lever, twist and first four buttons) and the keys";
    for (int a = 0; a < flight::AXES; a++) {
        const flight::AxisBinding& b = flight.axes[a];
        const bool plugged = !b.set() || flight::device_of(b.device, fly_devices_) >= 0;
        all.push_back({Id(OPT_FLY_PITCH + a), wide(flight::axis_label(a)), b.set() ? upper(wide(flight::axis_text(b))) : std::wstring(L"USUAL"),
                       std::wstring(AXIS_ABOUT[a]) + axis_tail + (b.set() ? (plugged ? L"" : L".  Its device is not plugged in") : usual)});
    }
    for (int k = 0; k < flight::BUTTONS; k++) {
        const int code = flight.buttons[k];
        all.push_back({Id(OPT_FLY_FIRE + k), wide(flight::button_label(k)), code ? input_text(code) : std::wstring(L"USUAL"),
                       std::wstring(BUTTON_ABOUT[k]) + button_tail + (code ? L"" : usual)});
    }
    all.push_back({OPT_FLY_SETUP, L"FLIGHT SETUP", L"START",
                   L"All eight, one after the other: move or press each control as it asks.  Del skips one (it stays as it is), Esc stops "
                   L"(what was set stays)"});
    all.push_back({OPT_FLY_RESET, L"RESET TO DEFAULT", flight.any() ? std::wstring() : std::wstring(L"ALL USUAL"),
                   L"Every one of DOGFIGHT's axes and buttons back to the usual: the gamepad's, a flight stick's own and the keys"});
}

void Frontend::open_dogfight_controls() {
    options_from_pause_ = false;
    options_from_dogfight_ = true;
    open(Screen::Options);
    set_tab(CONTROLS_TAB);
    selected_ = std::max(1, index_of(OPT_FLY_PITCH));
    scroll_ = selected_ - 1;   // (its rows from the top, as many as fit)
    dirty_ = true;
}

void Frontend::flight_devices(const std::vector<flight::Device>& all) {
    fly_devices_ = all;
    if (screen_ != Screen::Options) return;
    if (listening_flight()) {
        if (fly_listen_ >= flight::AXES) return;   // (a button: heard_input, key)
        const double now = seconds();
        if (now - fly_listen_at_ < SETTLE) return;
        // From where the axes are once it has settled (a stick let go after
        // the control before has sprung back by then)
        if (!fly_listening_axes_) fly_axis_listener_.start(fly_devices_), fly_listening_axes_ = true;
        flight::AxisBinding b;
        float progress = 0;
        std::string moving;
        if (fly_axis_listener_.hear(fly_listen_, fly_devices_, now, b, &progress, &moving)) {
            flight_take_axis(b);
            return;
        }
        const std::wstring m = upper(wide(moving));
        if (std::fabs(progress - fly_progress_) > 0.01f || m != fly_moving_) fly_progress_ = progress, fly_moving_ = m, dirty_ = true;
        return;
    }
    // The panel's LIVE bars: drawn again when they move
    if (tab_ != CONTROLS_TAB) return;
    const std::vector<Item> list = items();
    if (selected_ <= 0 || selected_ >= int(list.size()) || !fly_row(list[size_t(selected_)].id)) return;
    for (int a = 0; a < flight::AXES; a++)
        if (std::fabs(flight::value(a, flight.axes[a], fly_devices_) - fly_live_[a]) > 0.01f) dirty_ = true;
}

void Frontend::flight_listen(int control, bool setup) {
    fly_listen_ = control;
    fly_setup_ = setup;
    fly_listen_at_ = seconds();
    fly_progress_ = 0;
    fly_moving_.clear();
    fly_listening_axes_ = false;   // (flight_devices, once settled)
    dirty_ = true;
}

void Frontend::flight_next() {
    if (fly_setup_ && fly_listen_ >= 0 && fly_listen_ + 1 < CONTROLS) {
        flight_listen(fly_listen_ + 1, true);
        return;
    }
    fly_listen_ = -1, fly_setup_ = false;
    dirty_ = true;
}

void Frontend::flight_take_axis(const flight::AxisBinding& b) {
    const int a = fly_listen_;
    if (a < 0 || a >= flight::AXES) return;
    // An axis is one control's: taken from wherever else it was
    std::wstring from;
    for (int o = 0; o < flight::AXES; o++)
        if (o != a && flight.axes[o].set() && flight.axes[o].device == b.device && flight.axes[o].axis == b.axis)
            flight.axes[o] = {}, from = wide(flight::axis_label(o));
    flight.axes[a] = b;
    fly_note_ = wide(flight::axis_label(a)) + L": " + upper(wide(flight::axis_text(b))) + (from.empty() ? L"" : L"  (was " + from + L"'s)");
    push(Action::FlightChanged);
    flight_next();
}

void Frontend::flight_take_button(int code) {
    const int k = fly_listen_ - flight::AXES;
    if (k < 0 || k >= flight::BUTTONS || code <= 0) return;
    std::wstring from;
    for (int o = 0; o < flight::BUTTONS; o++)
        if (o != k && flight.buttons[o] == code) flight.buttons[o] = 0, from = wide(flight::button_label(o));
    flight.buttons[k] = code;
    fly_note_ = wide(flight::button_label(k)) + L": " + input_text(code) + (from.empty() ? L"" : L"  (was " + from + L"'s)");
    push(Action::FlightChanged);
    flight_next();
}

void Frontend::flight_heard(int code) {
    if (code <= 0 || seconds() - fly_listen_at_ < SETTLE) return;
    if (fly_listen_ >= flight::AXES) {
        flight_take_button(code);
        return;
    }
    // An axis listens: a button skips it in the setup, or stops (a pad has no Esc)
    dirty_ = true;
    if (fly_setup_) flight_next();
    else fly_listen_ = -1;
}

void Frontend::flight_activate(const Item& it, int dir) {
    (void)dir;
    dirty_ = true;
    if (it.id == OPT_FLY_SETUP) {
        fly_note_.clear();
        flight_listen(0, true);
    } else if (it.id == OPT_FLY_RESET) {
        if (flight.any()) flight = {}, push(Action::FlightChanged);
    } else if (fly_axis_row(it.id) && !wrap_) {   // (the arrows: inverted or not)
        flight::AxisBinding& b = flight.axes[it.id - OPT_FLY_PITCH];
        if (b.set()) b.invert = !b.invert, push(Action::FlightChanged);
    } else {   // (the row itself: listened for)
        fly_note_.clear();
        flight_listen(int(it.id - OPT_FLY_PITCH), false);
    }
}

bool Frontend::flight_key(const Item& it, int vk) {
    if (listening_flight()) {   // SET CONTROL: Esc stops, Del skips (the setup) or clears, a key is a button's
        dirty_ = true;
        if (vk == VK_ESCAPE) {
            fly_listen_ = -1, fly_setup_ = false;
            return true;
        }
        if (vk == VK_DELETE) {
            if (!fly_setup_) {   // (none: the usual again)
                if (fly_listen_ < flight::AXES) flight.axes[fly_listen_] = {};
                else flight.buttons[fly_listen_ - flight::AXES] = 0;
                push(Action::FlightChanged);
            }
            flight_next();
            return true;
        }
        if (fly_listen_ >= flight::AXES && seconds() - fly_listen_at_ >= SETTLE && !kept_key(vk)) flight_take_button(vk);
        return true;
    }
    if (!fly_row(it.id)) return false;
    switch (vk) {
    case VK_RETURN: case VK_SPACE:
        wrap_ = true;   // (the row itself, not its arrows)
        flight_activate(it, +1);
        wrap_ = false;
        return true;
    case VK_LEFT: case 'A': case VK_RIGHT: case 'D':
        if (fly_axis_row(it.id)) flight_activate(it, vk == VK_LEFT || vk == 'A' ? -1 : 1);
        return true;   // (a button's row: nothing to step)
    case VK_DELETE: case 'G': {   // the usual again (the pads' Y)
        bool was = false;
        if (fly_axis_row(it.id)) was = flight.axes[it.id - OPT_FLY_PITCH].set(), flight.axes[it.id - OPT_FLY_PITCH] = {};
        else if (it.id >= OPT_FLY_FIRE && it.id <= OPT_FLY_BRAKE) was = flight.buttons[it.id - OPT_FLY_FIRE] != 0, flight.buttons[it.id - OPT_FLY_FIRE] = 0;
        if (was) push(Action::FlightChanged), dirty_ = true;
        return true;
    }
    default: return false;
    }
}

// The panel under a DOGFIGHT row's description: what each axis gives now
void Frontend::draw_flight_live(int x0, int x1, int y, int bottom) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    y = std::max(y + U(24), bottom - U(300));
    if (y + U(4 * 56 + 44) > bottom) return;   // (no room under a long description)
    const int lw = text(ROW_MEDIUM, U(20), L"LIVE", x0, y, 0, {GROUP_BLUE, GROUP_BLUE});
    fill(x0 + lw + U(14), y + U(14), x1, y + U(14) + std::max(1, U(1)), PAGE_LINE, 1);
    y += U(44);
    for (int a = 0; a < flight::AXES; a++) {
        bool ok = false;
        const float v = flight::value(a, flight.axes[a], fly_devices_, &ok);
        fly_live_[a] = v;
        text(ROW, U(24), wide(flight::axis_label(a)), x0, y, 0, ok ? Style{0xFFFFFF, 0xFFFFFF} : Style{PAGE_DIM, PAGE_DIM});
        const int bx0 = x0 + U(150), bx1 = x1, cy = y + U(16);
        if (!ok) {
            text(ROW, U(20), flight.axes[a].set() ? L"NOT PLUGGED IN" : L"USUAL", bx1, y + U(2), 2, {PAGE_FAINT, PAGE_FAINT});
            y += U(56);
            continue;
        }
        fill(bx0, cy - U(9), bx1, cy + U(9), BAR, 1);
        frame(bx0, cy - U(9), bx1, cy + U(9), std::max(1, U(1)), PAGE_LINE, 1);
        if (a == flight::THROTTLE) {
            fill(bx0 + U(2), cy - U(7), bx0 + U(2) + int(v * float(bx1 - bx0 - U(4))), cy + U(7), SABER, 1);
        } else {
            const int mid = (bx0 + bx1) / 2, end = mid + int(v * float(bx1 - bx0) / 2);
            fill(mid - std::max(1, U(1)), cy - U(13), mid + std::max(1, U(1)), cy + U(13), PAGE_DIM, 1);
            fill(std::min(mid, end), cy - U(7), std::max(mid, end), cy + U(7), SABER, 1);
        }
        y += U(56);
    }
}

// SET CONTROL (FLIGHT SETUP: its step of eight): what to do, the axis that
// moves most and how far towards being taken, what was just taken
void Frontend::draw_flight_listen() {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    const int w = w_, h = h_;
    fill(0, 0, w, h, 0x000000, 0.55f);
    const int pw = std::min(w - U(80), U(1184)), ph = U(634);
    const int x0 = (w - pw) / 2, y0 = (h - ph) / 2, x1 = x0 + pw, y1 = y0 + ph;
    fill(x0, y0, x1, y1, 0x081020, 0.97f);
    frame(x0, y0, x1, y1, std::max(1, U(1)), PAGE_LINE, 1);
    fill(x0, y0, x1, y0 + std::max(2, U(5)), SABER, 1);
    const int c = std::clamp(fly_listen_, 0, CONTROLS - 1);
    const bool axis = c < flight::AXES;
    const int pad = U(42);
    text(ROW_MEDIUM, U(22), fly_setup_ ? L"FLIGHT SETUP" : L"SET CONTROL", x0 + pad, y0 + U(34), 0, {SABER, SABER});
    if (fly_setup_)
        text(ROW_MEDIUM, U(22), std::to_wstring(c + 1) + L" / " + std::to_wstring(CONTROLS), x1 - pad, y0 + U(34), 2, {PAGE_DIM, PAGE_DIM});
    const std::wstring title = wide(axis ? flight::axis_label(c) : flight::button_label(c - flight::AXES));
    text(TITLE, U(64), title, x0 + pad, y0 + U(70), 0, {0xFFFFFF, 0xE2EAF4, 0, 0, 1, U(3)});

    // A picture at the left: a stick (the way to move it), a throttle lever, a button
    const int gx = x0 + U(165), gy = y0 + U(360);
    if (c == flight::THROTTLE) {
        fill(gx - U(75), gy + U(60), gx + U(75), gy + U(100), 0x465060, 1);
        fill(gx - U(8), gy - U(110), gx + U(8), gy + U(62), 0x28303C, 1);
        fill(gx - U(55), gy - U(150), gx + U(55), gy - U(95), 0xC8D0DC, 1);
        triangle(gx, gy - U(185), U(30), -2, GOLD_BOTTOM, 1);
    } else if (axis) {
        fill(gx - U(70), gy + U(70), gx + U(70), gy + U(105), 0x465060, 1);
        fill(gx - U(7), gy - U(60), gx + U(7), gy + U(75), 0x96A0B0, 1);
        fill(gx - U(32), gy - U(135), gx + U(32), gy - U(55), 0xC8D0DC, 1);
        fill(gx - U(12), gy - U(125), gx + U(6), gy - U(112), 0xD04030, 1);
        if (c == flight::PITCH) triangle(gx + U(85), gy - U(60), U(30), 2, GOLD_BOTTOM, 1);   // (back, towards you)
        else triangle(gx + U(70), gy - U(95), U(30), 1, GOLD_BOTTOM, 1);                   // (to the right)
    } else {
        fill(gx - U(70), gy - U(20), gx + U(70), gy + U(40), 0x465060, 1);
        pill(gx - U(40), gy - U(60), gx + U(40), gy - U(10), 0xD04030, 1);
        triangle(gx, gy - U(95), U(30), 2, GOLD_BOTTOM, 1);
    }

    // What to do, the axis moving most and how far it is towards being taken
    const int tx = x0 + U(420), tw = x1 - pad - tx;
    int ty = y0 + U(200);
    for (const std::wstring& line : wrap(TITLE, U(40), ASK[c].action, tw)) {
        text(TITLE, U(40), line, tx, ty, 0, {GOLD_TOP, GOLD_BOTTOM, 0, 0, 1, U(2)});
        ty += U(48);
    }
    ty += U(8);
    for (const std::wstring& line : wrap(BODY, U(23), ASK[c].more, tw)) {
        text(BODY, U(23), line, tx, ty, 0, {0xD6DEEA, 0xD6DEEA});
        ty += U(32);
    }
    const int my = y0 + U(440);
    if (axis) {
        text(MONO, U(18), fly_moving_.empty() ? std::wstring(L"WAITING FOR IT TO MOVE...") : L"MOVING:  " + fly_moving_, tx, my, 0, {0xD8E2EE, 0xD8E2EE});
        fill(tx, my + U(30), x1 - pad, my + U(42), 0x2A3240, 1);
        fill(tx, my + U(30), tx + int(fly_progress_ * float(x1 - pad - tx)), my + U(42), GOLD_BOTTOM, 1);
    } else {
        text(MONO, U(18), L"WAITING FOR A BUTTON OR KEY...", tx, my, 0, {0xD8E2EE, 0xD8E2EE});
    }
    if (!fly_note_.empty()) text(BODY, U(22), fly_note_, tx, my + U(50), 0, {NOTE, NOTE});

    // Along its bottom: how to stop it, how to skip one
    fill(x0 + pad, y1 - U(84), x1 - pad, y1 - U(84) + std::max(1, U(1)), PAGE_LINE, 1);
    const int kh = U(34);
    int kx = x0 + pad;
    prompt(kx, y1 - U(44) - kh / 2, kh, nullptr, L"ESC", fly_setup_ ? L"STOP" : L"CANCEL");
    prompt(kx, y1 - U(44) - kh / 2, kh, nullptr, L"DEL", fly_setup_ ? L"SKIP" : L"USUAL");
    if (axis) prompt(kx, y1 - U(44) - kh / 2, kh, nullptr, L"ANY BUTTON", fly_setup_ ? L"SKIP" : L"CANCEL");
}
