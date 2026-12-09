#include "key_bindings.h"

#include <windows.h>

#include "settings.h"   // NicoEngine's inputs and controls.ini (its frame/)

namespace keys {
namespace {

// controls.ini's names, as Virtua Cop 2's for the ones it has (the second of each: "<id>_also")
constexpr const char* ID[ACTIONS] = {"p1_coin", "p1_start", "p1_event", "p1_shoot", "p1_second_trigger"};
constexpr const wchar_t* LABEL[ACTIONS] = {L"COIN", L"START", L"EVENT", L"FIRE", L"SECOND TRIGGER"};

// Only the joysticks NicoEngine's input_held is asked about: nothing else of a device
class Sticks : public nico::Devices {
public:
    explicit Sticks(const std::vector<nico::Joystick>& all) : all_(all) {}
    const nico::Pad& pad(int) const override {
        static const nico::Pad none;
        return none;
    }
    void rumble(int, float, float, int) override {}
    void rumble_triggers(int, float, float, int) override {}
    bool joysticks(nico::Joysticks*) override { return false; }
    const std::vector<nico::Joystick>& joystick_buttons() const override { return all_; }

private:
    const std::vector<nico::Joystick>& all_;
};

std::vector<nico::Setting> settings(const Table& table) {
    std::vector<nico::Setting> out;
    for (int a = 0; a < ACTIONS; a++)
        for (int k = 0; k < PER; k++) {
            nico::Setting s;
            s.id = std::string(ID[a]) + (k ? "_also" : "");
            s.group = "Keys";
            s.kind = nico::Setting::Kind::Key;
            s.value = table[a][k];
            out.push_back(std::move(s));
        }
    return out;
}

}   // namespace

const wchar_t* label(int action) { return action >= 0 && action < ACTIONS ? LABEL[action] : L""; }

std::wstring input_label(int code) {
    std::wstring out;
    if (code > 0)
        for (unsigned char c : nico::input_label(code)) out += wchar_t(c);   // (the inputs' names are plain ASCII)
    return out;
}

bool load(const char* path, Table& table) {
    for (auto& action : table)
        for (int& k : action) k = 0;
    nico::SettingValues values;
    if (!nico::load_controls(path, values)) return false;
    for (int a = 0; a < ACTIONS; a++)
        for (int k = 0; k < PER; k++) {
            const auto it = values.find(std::string(ID[a]) + (k ? "_also" : ""));
            if (it != values.end() && it->second > 0) table[a][k] = it->second;
        }
    return true;
}

bool save(const char* path, const Table& table) {
    nico::SettingValues values;
    const std::vector<nico::Setting> known = settings(table);
    for (const nico::Setting& s : known) values[s.id] = s.value;
    return nico::save_controls(path, values, known);
}

bool held(const Table& table, int action, const std::vector<nico::Joystick>& sticks) {
    if (action < 0 || action >= ACTIONS) return false;
    const Sticks devices(sticks);
    auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    for (int k = 0; k < PER; k++)
        if (nico::input_held(table[action][k], key, &devices, nullptr)) return true;
    return false;
}

bool code_held(int code, const std::vector<nico::Joystick>& sticks) {
    if (code <= 0) return false;
    const Sticks devices(sticks);
    auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    return nico::input_held(code, key, &devices, nullptr);
}

int Listener::hear(const std::vector<nico::Joystick>& sticks) {
    int heard = 0;
    // A joystick's button, by the device's name ("BUTTON 9 @ GUN4IR Pro Micro"), as NicoEngine's InputListener
    std::vector<nico::DeviceName> names;
    for (const nico::Joystick& j : sticks) names.push_back({j.name, j.vendor, j.product});
    const std::vector<std::string> labels = nico::device_labels(names);
    for (size_t i = 0; i < sticks.size() && !heard; i++)
        if (!sticks[i].pressed.empty()) heard = nico::joy_input(labels[i], sticks[i].pressed.front());
    // The mouse's middle, 4 and 5 buttons, of any mouse (left and right stay the
    // lever's trigger and second trigger)
    static constexpr int MOUSE_KEYS[3] = {nico::KEY_MOUSE_MIDDLE, nico::KEY_MOUSE_4, nico::KEY_MOUSE_5};   // (VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2)
    for (int b = 0; b < 3; b++) {
        const bool down = (GetAsyncKeyState(MOUSE_KEYS[b]) & 0x8000) != 0;
        if (down && !mouse_were_[b] && !heard) heard = MOUSE_KEYS[b];
        mouse_were_[b] = down;
    }
    return heard;
}

}   // namespace keys
