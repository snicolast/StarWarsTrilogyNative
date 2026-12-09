// OPTIONS > GUNS > KEYS: the player's own keys and buttons for the
// cabinet's COIN, START, EVENT and the two triggers, two for each, besides
// the ones that always work (5, 1, E, Space, Ctrl, the mouse, the pads).
// Each is a key of the keyboard, a joystick's button (a coin / EVENT USB
// board's, a light gun's in gamepad mode, a pad's) or the mouse's middle, 4
// or 5 button: NicoEngine's inputs (its frame/settings.h), which the window
// keeps in save/controls.ini (app.cpp) as Virtua Cop 2 and The Lost World do.
// In the settings page's look (draw_options_page)
#include "frontend.h"
#include "frontend_style.h"
#include "settings.h"   // NicoEngine's input_label (its frame/)

#include <algorithm>
#include <cwctype>

using namespace frontend_style;

namespace {

constexpr uint32_t PAGE_DIM = 0x8A98AC, PAGE_FAINT = 0x56627A, PAGE_LINE = 0x3A4458;   // (the settings page's)
constexpr uint32_t BLADE = 0xEAF6FF, VALUE = 0xE8D278, LISTEN = 0xFFB347, NOTE = 0xE8C890;

// key_bindings.h's actions, in its order
const wchar_t* const ACTION_LABEL[Frontend::KEY_ACTIONS] = {L"COIN", L"START", L"EVENT", L"FIRE", L"SECOND TRIGGER"};
const wchar_t* const ACTION_ALSO[Frontend::KEY_ACTIONS] = {L"Always also 5", L"Always also 1", L"Always also E and the middle button",
                                                           L"Always also Space and the left button", L"Always also Ctrl and the right button"};

// The keys that are always something else
struct Kept {
    int vk;
    const wchar_t* what;
};
constexpr Kept KEPT[] = {
    {VK_ESCAPE, L"ESC opens the pause menu"},     {VK_F2, L"F2 is always TEST"},
    {VK_F3, L"F3 is always SERVICE"},             {VK_F9, L"F9 takes a snapshot"},
    {VK_F11, L"F11 switches the full screen"},    {VK_F12, L"F12 is kept by the game"},
    {'5', L"5 is always the coin"},               {'1', L"1 is always START"},
    {'6', L"6 is always the second coin slot"},   {'2', L"2 is always the second START"},
    {'E', L"E is always EVENT"},                  {VK_SPACE, L"SPACE always fires"},
    {VK_CONTROL, L"CTRL is always the second trigger"},
    {VK_UP, L"The arrows are always the lever"},  {VK_DOWN, L"The arrows are always the lever"},
    {VK_LEFT, L"The arrows are always the lever"}, {VK_RIGHT, L"The arrows are always the lever"},
};

// Not the press that started the waiting (a key's repeat, the pad's A)
constexpr double LISTEN_SETTLE = 0.25;

double seconds() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / double(freq.QuadPart);
}

std::wstring wide(const std::string& s) {   // (the inputs' names are plain ASCII)
    std::wstring out;
    for (unsigned char c : s) out += wchar_t(c);
    return out;
}

std::wstring upper(std::wstring s) {
    for (wchar_t& c : s) c = wchar_t(std::towupper(c));
    return s;
}

}   // namespace

void Frontend::keys_take(int code) {
    // An input is one control's: taken from wherever else it was, and said so
    std::wstring from;
    for (int a = 0; a < KEY_ACTIONS; a++)
        for (int k = 0; k < 2; k++)
            if (keys[a][k] == code && !(a == keys_row_ && k == keys_col_)) {
                keys[a][k] = 0;
                from = ACTION_LABEL[a];
            }
    keys[keys_row_][keys_col_] = code;
    keys_listen_ = false;
    keys_note_ = from.empty() ? std::wstring() : upper(wide(nico::input_label(code))) + L" was " + from + L"'s: not any more";
    push(Action::KeysChanged);
    dirty_ = true;
}

void Frontend::heard_input(int code) {
    if (listening_flight()) {   // (DOGFIGHT's rows: frontend_flight.cpp)
        flight_heard(code);
        return;
    }
    if (listening_keys() && code > 0 && seconds() - keys_listen_at_ >= LISTEN_SETTLE) keys_take(code);
}

bool Frontend::keys_key(int vk) {
    dirty_ = true;
    if (keys_listen_) {
        if (vk == VK_ESCAPE) {   // as it was
            keys_listen_ = false;
            keys_note_.clear();
            return true;
        }
        if (seconds() - keys_listen_at_ < LISTEN_SETTLE) return true;
        for (const Kept& k : KEPT)
            if (k.vk == vk) {
                keys_note_ = std::wstring(k.what) + L": press another";
                return true;
            }
        keys_take(vk);
        return true;
    }
    const bool on_back = keys_row_ >= KEY_ACTIONS;
    switch (vk) {
    case VK_UP: case 'W': keys_row_ = (keys_row_ + KEY_ACTIONS) % (KEY_ACTIONS + 1); break;
    case VK_DOWN: case 'S': keys_row_ = (keys_row_ + 1) % (KEY_ACTIONS + 1); break;
    case VK_LEFT: case 'A': case VK_RIGHT: case 'D': if (!on_back) keys_col_ ^= 1; break;
    case VK_RETURN: case VK_SPACE:   // the next key or button pressed is it
        if (on_back) {
            back();
            break;
        }
        keys_listen_ = true;
        keys_listen_at_ = seconds();
        keys_note_.clear();
        break;
    case VK_DELETE: case 'G': {   // none (the pads' Y)
        if (on_back) break;
        int& chosen = keys[keys_row_][keys_col_];
        if (!chosen) break;
        chosen = 0;
        keys_note_.clear();
        push(Action::KeysChanged);
        break;
    }
    case 'R': {   // none at all
        bool any = false;
        for (auto& action : keys)
            for (int& k : action) any |= k != 0, k = 0;
        keys_note_.clear();
        if (any) push(Action::KeysChanged);
        break;
    }
    case VK_ESCAPE: case VK_BACK: back(); break;
    default: return false;
    }
    return true;
}

void Frontend::keys_hover(POINT p) {
    if (keys_listen_) return;
    for (int i = 0; i < int(keys_cells_.size()); i++)
        if (PtInRect(&keys_cells_[size_t(i)], p) && (i / 2 != keys_row_ || i % 2 != keys_col_)) {
            keys_row_ = i / 2, keys_col_ = i % 2;
            dirty_ = true;
        }
}

void Frontend::keys_click(POINT p) {
    if (PtInRect(&keys_back_, p)) {   // BACK, or CANCEL while it waits
        if (keys_listen_) keys_key(VK_ESCAPE);
        else back();
        return;
    }
    if (keys_listen_) return;   // (the left and right buttons are FIRE and SECOND TRIGGER already)
    for (int i = 0; i < int(keys_cells_.size()); i++)
        if (PtInRect(&keys_cells_[size_t(i)], p)) {
            keys_row_ = i / 2, keys_col_ = i % 2;
            keys_key(VK_RETURN);
            return;
        }
}

// Each control a row: its name, what always works for it, and its two
// inputs; ENTER (a click) and the next key or button pressed changes the one chosen
void Frontend::draw_keys(bool over_game) {
    auto U = [&](float v) { return int(v * u_ + 0.5f); };
    const int w = w_, h = h_;
    fill(0, 0, w, h, over_game ? 0x000000 : PANEL, over_game ? 0.9f : 0.6f);
    const int mx = std::max(U(56), (w - U(1728)) / 2);

    // Title, the saber mark under it, where this is
    text(TITLE, U(80), L"KEYS", mx, U(34), 0, {0xFFFFFF, 0xE2EAF4, 0, 0, 1, U(3)});
    fill(mx + U(2), U(134), mx + U(74), U(139), SABER, 1);
    fill(mx + U(2), U(134), mx + U(74), U(134) + std::max(1, U(1)), BLADE, 0.8f);
    text(ROW_MEDIUM, U(24), std::wstring(over_game ? L"Pause  ›  Settings" : L"Main menu  ›  Options") + L"  ›  Guns  ›  Keys",
         mx + U(92), U(120), 0, {PAGE_DIM, PAGE_DIM});

    const int list0 = mx, list1 = std::min(w - mx, list0 + U(1280));
    int y = U(186);
    const std::wstring about =
        L"Two more for each control: a key, a joystick's button (a coin or EVENT USB board, a light gun in gamepad mode, "
        L"a gamepad) or the mouse's middle, 4 or 5 button.";
    for (const std::wstring& line : wrap(BODY, U(24), about, list1 - list0)) {
        text(BODY, U(24), line, list0, y, 0, {0xD6DEEA, 0xD6DEEA});
        y += U(34);
    }

    // The controls
    const int label_w = U(420), gap = U(16);
    const int cell_w = std::max(U(140), (list1 - list0 - label_w - gap * 2) / 2);
    const int top = y + U(26);
    const int row_h = std::clamp((h - U(300) - top) / KEY_ACTIONS, U(56), U(84));
    keys_cells_.clear();
    for (int a = 0; a < KEY_ACTIONS; a++) {
        const int ry = top + a * row_h, rb = ry + row_h - U(8);
        const bool row_on = a == keys_row_;
        fill(list0, ry, list1, rb, PANEL, 0.6f);
        if (row_on) page_band(list0 + U(14), ry, list1, rb, 0.40f, 0.04f, 1);
        fill(list0, rb, list1, rb + std::max(1, U(1)), PAGE_LINE, 1);
        const int px = std::min(U(32), (rb - ry) / 2);
        text(ROW, px, ACTION_LABEL[a], list0 + U(30), ry + (rb - ry) / 2 - px + U(2), 0,
             row_on ? Style{0xFFFFFF, 0xE2EAF4} : Style{PALE_TOP, PALE_BOTTOM});
        text(BODY, U(17), ACTION_ALSO[a], list0 + U(30), ry + (rb - ry) / 2 + U(6), 0,
             row_on ? Style{0xB8C4D4, 0xB8C4D4} : Style{PAGE_FAINT, PAGE_FAINT});
        for (int c = 0; c < 2; c++) {
            const int x0 = list0 + label_w + c * (cell_w + gap), x1 = x0 + cell_w;
            const int y0 = ry + U(8), y1 = rb - U(8);
            const bool on = row_on && c == keys_col_, listen = on && keys_listen_;
            fill(x0, y0, x1, y1, 0x000000, 0.45f);
            frame(x0, y0, x1, y1, std::max(1, on ? U(2.5f) : U(1.5f)), on ? (listen ? LISTEN : SABER) : PAGE_LINE, 1);
            const int code = keys[a][c];
            std::wstring v = listen ? std::wstring(L"PRESS A KEY OR BUTTON") : code ? upper(wide(nico::input_label(code))) : L"NONE";
            const int vpx = std::min(U(26), (y1 - y0) * 3 / 5);
            if (measure(ROW, vpx, v) > cell_w - U(24)) {   // a long device name: as much as fits
                while (v.size() > 1 && measure(ROW, vpx, v + L"...") > cell_w - U(24)) v.pop_back();
                v += L"...";
            }
            text(ROW, vpx, v, (x0 + x1) / 2, (y0 + y1 - vpx) / 2 - U(2), 1,
                 listen ? Style{LISTEN, LISTEN} : code ? Style{VALUE, VALUE} : Style{PAGE_FAINT, PAGE_FAINT});
            keys_cells_.push_back({x0, y0, x1, y1});
        }
    }

    // BACK, under the controls
    {
        const int by = top + KEY_ACTIONS * row_h + U(14);
        const bool sel = keys_row_ >= KEY_ACTIONS && !keys_listen_;
        keys_back_ = {list0 + U(14), by - U(6), list0 + U(14) + U(300), by + U(58)};
        if (sel) page_band(keys_back_.left, keys_back_.top, keys_back_.right, keys_back_.bottom, 0.55f, 0.0f, 1);
        triangle(list0 + U(34), by + U(26), U(16), -1, sel ? GOLD_BOTTOM : PAGE_DIM, 1);
        text(TITLE, U(40), keys_listen_ ? L"CANCEL" : L"BACK", list0 + U(54), by - U(2), 0,
             sel ? Style{GOLD_TOP, GOLD_BOTTOM, 0, 0, 1, U(2)} : Style{PAGE_DIM, PAGE_DIM});
        // What just happened: a key that is always something else, an input moved
        int ny = by + U(6);
        if (!keys_note_.empty())
            for (const std::wstring& line : wrap(BODY, U(22), keys_note_, list1 - list0 - U(360))) {
                text(BODY, U(22), line, list0 + U(360), ny, 0, {NOTE, NOTE});
                ny += U(30);
            }
    }

    // The key help along the bottom
    fill(0, h - U(76), w, h, 0x000000, 0.5f);
    fill(0, h - U(76), w, h - U(76) + std::max(1, U(1)), PAGE_LINE, 1);
    struct Key { const wchar_t *pad, *key, *what; };
    std::vector<Key> help;
    if (keys_listen_) help = {{nullptr, L"ESC", L"CANCEL"}};
    else if (pad_prompts) help = {{L"LS", nullptr, L"SELECT"}, {L"A", nullptr, L"CHANGE"}, {L"Y", nullptr, L"NONE"}, {L"B", nullptr, L"BACK"}};
    else help = {{nullptr, L"ARROWS", L"SELECT"}, {nullptr, L"ENTER", L"CHANGE"}, {nullptr, L"DEL", L"NONE"},
                 {nullptr, L"R", L"NONE AT ALL"}, {nullptr, L"ESC", L"BACK"}};
    const int kh = U(34);
    int kx = mx;
    for (const Key& k : help) prompt(kx, h - U(38) - kh / 2, kh, k.pad, k.key, k.what);
}
