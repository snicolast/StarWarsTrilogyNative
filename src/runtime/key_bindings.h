// OPTIONS > GUNS > KEYS: more keys and buttons for the cabinet's
// controls (coin, START, EVENT, the trigger and the second trigger), two
// for each, besides the ones that always work (5, 1, E, the mouse, the
// pads). Each is a key of the keyboard (the mouse's middle, 4 and 5 buttons
// too) or a joystick's button: a coin / EVENT USB board's, a light gun's in
// gamepad mode, a pad's. Named and kept as NicoEngine names and keeps them
// (its frame/settings.h), in save/controls.ini, Virtua Cop 2's format, as The
// Lost World does: "p1_coin = F5, BUTTON 3 @ Arduino Leonardo"
#pragma once
#include <string>
#include <vector>

#include "controls.h"   // NicoEngine's nico::Joystick (its frame/)

namespace keys {

enum Action { COIN, START, EVENT, FIRE, FIRE2, ACTIONS };
constexpr int PER = 2;           // inputs for each control
using Table = int[ACTIONS][PER];  // NicoEngine's input codes, 0 none

const wchar_t* label(int action);   // "COIN", "START", "EVENT", "FIRE", "SECOND TRIGGER"
// An input as the menu shows it ("F5", "Arduino Leonardo: button 3"; "" none)
std::wstring input_label(int code);

// save/controls.ini. load: false when there is none (the table is left empty)
bool load(const char* path, Table& table);
bool save(const char* path, const Table& table);

// Whether one of an action's inputs is held: a key (GetAsyncKeyState) or a
// button of one of `sticks` (Gamepads::joysticks)
bool held(const Table& table, int action, const std::vector<nico::Joystick>& sticks);
// ... and one input by itself (DOGFIGHT's own buttons, flight_bindings.h)
bool code_held(int code, const std::vector<nico::Joystick>& sticks);

// What the KEYS page hears while it waits for a key, besides the keyboard
// (Frontend::key): a joystick's button or the mouse's middle, 4 or 5 button
// pressed since the last call, as an input (0: none). Asked once a picture,
// also while nobody listens (it keeps what was held)
class Listener {
public:
    int hear(const std::vector<nico::Joystick>& sticks);

private:
    bool mouse_were_[3] = {true, true, true};
};

}   // namespace keys
