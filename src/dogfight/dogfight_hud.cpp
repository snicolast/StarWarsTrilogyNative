// DOGFIGHT's HUD, drawn into the game's own 2D front layer (496 x 384, as the
// arcade's score and shield are), so it is scaled and filtered with the rest
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "dogfight.h"
#include "dogfight_font.h"

namespace {

struct Canvas {
    uint32_t* px;
    int w, h;
    void dot(int x, int y, uint32_t color) {
        if (x >= 0 && y >= 0 && x < w && y < h) px[y * w + x] = color;
    }
    void box(int x0, int y0, int x1, int y1, uint32_t color) {   // filled, x1 and y1 not included
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) dot(x, y, color);
    }
    void frame(int x0, int y0, int x1, int y1, uint32_t color) {
        box(x0, y0, x1, y0 + 1, color), box(x0, y1 - 1, x1, y1, color);
        box(x0, y0, x0 + 1, y1, color), box(x1 - 1, y0, x1, y1, color);
    }
    // Letters with a dark edge, so they read over bright ships; returns the x after the text
    int text(int x, int y, const char* s, uint32_t color, int size = 1) {
        for (int pass = 0; pass < 2; pass++) {
            int at = x;
            for (const char* p = s; *p; p++, at += 6 * size) {
                for (const DogfightGlyph& g : DOGFIGHT_GLYPHS) {
                    if (g.c != *p) continue;
                    for (int r = 0; r < 7; r++)
                        for (int c = 0; c < 5; c++) {
                            if (g.rows[r][c] != '#') continue;
                            if (pass) box(at + c * size, y + r * size, at + (c + 1) * size, y + (r + 1) * size, color);
                            else box(at + c * size - 1, y + r * size - 1, at + (c + 1) * size + 1, y + (r + 1) * size + 1, 0xFF000000u);
                        }
                    break;
                }
            }
        }
        return x + 6 * size * int(strlen(s));
    }
};

// BGRA, opaque: the arcade HUD's green and yellow
constexpr uint32_t GREEN = 0xFF30E040u, YELLOW = 0xFFF0E020u, ORANGE = 0xFFFF8010u, DIM = 0xFF104018u, EDGE = 0xFF000000u;
constexpr uint32_t RED = 0xFFFF4030u, DIM_RED = 0xFF401008u;   // (the cannons' heat)
// HOW TO FLY's: the cards' edges and small words, white, and the pad's own A and X
constexpr uint32_t CARD = 0xFF28783Cu, SOFT = 0xFF3CB45Au, WHITE = 0xFFE6E6E6u, PAD_A = 0xFF40E040u, PAD_X = 0xFF30A8F0u, KEY_FILL = 0xFF303030u;

int text_w(const char* s, int size) { return 6 * size * int(strlen(s)) - size; }

// The help's buttons as a PlayStation pad has them (the controls' own
// g_dogfight_controls.playstation): its face buttons' shapes and colours,
// its shoulders and triggers' names. Buttons are named as on an Xbox pad
bool g_ps = false;
constexpr uint32_t PS_CROSS = 0xFF7CB4F0u, PS_CIRCLE = 0xFFF06464u, PS_SQUARE = 0xFFE88CD0u, PS_TRIANGLE = 0xFF40D0A0u;
const char* ps_name(const char* xbox) {
    static const char* const NAMES[][2] = {{"A", "CROSS"}, {"B", "CIRCLE"}, {"X", "SQUARE"}, {"Y", "TRIANGLE"},
                                           {"LB", "L1"}, {"RB", "R1"}, {"LT", "L2"}, {"RT", "R2"}};
    if (g_ps)
        for (const auto& n : NAMES)
            if (!strcmp(xbox, n[0])) return n[1];
    return xbox;
}

// A pad's button as the menus show it, drawn small: a ring with its letter
// (A, X, the left stick's L; on a PlayStation pad its shape: a cross, a
// square...) or a trigger's or shoulder's block (LT, RT; L2, R2); a key, a
// frame round its name. `k` scales the letters. Each returns its width
int pad_button(Canvas& cv, int x, int cy, const char* xbox_name, uint32_t (*fade)(uint32_t), int k) {
    const char* name = ps_name(xbox_name);
    const bool block = name[0] && name[1] && name[2] == 0;   // (two letters: LT, RT, LB, RB; L2, R1...)
    const char shape = g_ps && !xbox_name[1] && strchr("ABXY", xbox_name[0]) ? xbox_name[0] : 0;   // (a PlayStation face button)
    const uint32_t ring = fade(shape == 'A' ? PS_CROSS : shape == 'B' ? PS_CIRCLE : shape == 'X' ? PS_SQUARE : shape == 'Y' ? PS_TRIANGLE
                              : name[0] == 'A' ? PAD_A : name[0] == 'X' ? PAD_X : WHITE);
    if (block) {
        const int bw = text_w(name, k) + 6 * k, bh = 7 * k + 5 * k;
        cv.box(x, cy - bh / 2, x + bw, cy + bh / 2, fade(KEY_FILL));
        cv.frame(x, cy - bh / 2, x + bw, cy + bh / 2, ring);
        if (k > 1) cv.frame(x + 1, cy - bh / 2 + 1, x + bw - 1, cy + bh / 2 - 1, ring);
        cv.text(x + 3 * k, cy - 7 * k / 2, name, fade(WHITE), k);
        return bw;
    }
    const int r = 6 * k + 1, cx = x + r;
    for (int y = -r; y <= r; y++)
        for (int dx = -r; dx <= r; dx++) {
            const int d2 = dx * dx + y * y;
            if (d2 <= r * r - r / 2) cv.dot(cx + dx, cy + y, d2 > (r - k) * (r - k) - (r - k) / 2 ? ring : fade(KEY_FILL));   // (no lone pixel at the four ends)
        }
    if (!shape) {
        cv.text(cx - (5 * k) / 2, cy - 7 * k / 2, name, ring, k);
        return 2 * r + 1;
    }
    // The shape, about as big as a letter, its lines k thick
    const int e = 3 * k;   // (half its size)
    for (int y = -e; y <= e; y++)
        for (int dx = -e; dx <= e; dx++) {
            bool on = false;
            if (shape == 'A') on = std::abs(std::abs(dx) - std::abs(y)) < k;                                       // a cross: both diagonals
            else if (shape == 'X') on = std::max(std::abs(dx), std::abs(y)) > e - k;                              // a square's edge
            else if (shape == 'B') {                                                                               // a ring
                const int d2 = dx * dx + y * y;
                on = d2 <= e * e && d2 > (e - k) * (e - k);
            } else {   // a triangle's edge, point up: its base, and its two sides
                const int top = -e, rows = 2 * e;
                const int half = (y - top) * e / std::max(1, rows);   // (its half-width on this row)
                on = y <= e && y >= top && (y > e - k || (std::abs(dx) <= half && std::abs(dx) > half - k - k / 2));
            }
            if (on) cv.dot(cx + dx, cy + y, ring);
        }
    return 2 * r + 1;
}
int key_cap(Canvas& cv, int x, int cy, const char* name, uint32_t (*fade)(uint32_t)) {
    const int bw = text_w(name, 1) + 8, bh = 15;
    cv.box(x, cy - bh / 2, x + bw, cy + bh / 2 + 1, fade(KEY_FILL));
    cv.frame(x, cy - bh / 2, x + bw, cy + bh / 2 + 1, fade(WHITE));
    cv.text(x + 4, cy - 3, name, fade(WHITE));
    return bw;
}

float g_fade = 1;   // (HOW TO FLY coming in: everything drawn as solid as this, over black)
uint32_t faded(uint32_t c) {
    auto part = [&](int shift) { return uint32_t(float(c >> shift & 0xFF) * g_fade + 0.5f) << shift; };
    return 0xFF000000u | part(16) | part(8) | part(0);
}
uint32_t solid(uint32_t c) { return c; }

// A line of words and buttons: "{X}" is a pad's button (named as on an Xbox
// pad: pad_button) with a pad in hand, a key's cap without ({SPACE},
// {ARROWS}...). Drawn from x, its letters' middle at cy (measured only when
// not `draw`); returns its width
int tokens(Canvas& cv, int x, int cy, const char* line, uint32_t color, int size, bool pad, bool draw = true) {
    Canvas probe{nullptr, 0, 0};
    Canvas& to = draw ? cv : probe;
    int at = x;
    for (const char* p = line; *p;) {
        if (*p == '{') {
            const char* end = strchr(p, '}');
            if (!end) break;
            const std::string name(p + 1, end);
            at += pad ? pad_button(to, at, cy, name.c_str(), faded, 1) : key_cap(to, at, cy, name.c_str(), faded);
            p = end + 1;
            continue;
        }
        const char* end = strchr(p, '{');
        if (!end) end = p + strlen(p);
        const std::string words(p, end);
        to.text(at, cy - 7 * size / 2, words.c_str(), faded(color), size);
        at += 6 * size * int(words.size());
        p = end;
    }
    return at - x;
}

// Black letters (no edge), on a yellow bar: the entry chosen
void ink(Canvas& cv, int x, int y, const char* word, int size) {
    for (const char* q = word; *q; q++)
        for (const DogfightGlyph& g : DOGFIGHT_GLYPHS) {
            if (g.c != *q) continue;
            for (int r = 0; r < 7; r++)
                for (int c = 0; c < 5; c++)
                    if (g.rows[r][c] == '#') cv.box(x + int(q - word) * 6 * size + c * size, y + r * size, x + int(q - word) * 6 * size + (c + 1) * size, y + (r + 1) * size, EDGE);
            break;
        }
}

// The mode's menu, a run's initials and the records, on the black
// (dogfight_screen: 1, 2, 3)
void draw_screen(Canvas& cv, int screen, bool pad, bool ps) {
    g_fade = 1, g_ps = ps;
    const int w = cv.w, h = cv.h;
    static int blink = 0;
    blink++;
    auto centred = [&](int y, const char* words, uint32_t color, int size) { cv.text((w - text_w(words, size)) / 2, y, words, color, size); };
    auto help = [&](const char* pad_words, const char* key_words) {
        const char* line = pad ? pad_words : key_words;
        const int hw = tokens(cv, 0, 0, line, SOFT, 1, pad, false);
        tokens(cv, (w - hw) / 2, h - 34, line, SOFT, 1, pad);
    };
    int choice = 0, letter = 0, place = -1;
    char initials[4];
    dogfight_screen(&choice, initials, &letter, &place);
    char line[48];
    if (screen == 1) {   // the menu: the mode's name, the best, and the entries
        centred(54, "DOGFIGHT", YELLOW, 5);
        centred(96, DOGFIGHT_MODE_NAME, GREEN, 2);
        cv.box(w / 2 - 120, 116, w / 2 + 120, 118, GREEN);
        const bool after = (choice & 4) != 0;
        char best[4];
        const int top = dogfight_record(0, best);
        if (after) snprintf(line, sizeof(line), "YOUR SCORE %d", dogfight_score());
        else if (top > 0) snprintf(line, sizeof(line), "BEST %d  %s", top, best);
        else line[0] = 0;
        centred(128, line, SOFT, 1);
        const char* const entries[4] = {after ? "PLAY AGAIN" : "START GAME", "CONTROLS", "RECORDS", "MAIN MENU"};
        for (int k = 0; k < 4; k++) {
            const int y = 160 + 34 * k, ww = text_w(entries[k], 2), x = (w - ww) / 2;
            if (k == (choice & 3)) {
                cv.box(w / 2 - 90, y - 7, w / 2 + 90, y + 21, YELLOW);
                ink(cv, x, y, entries[k], 2);
            } else {
                cv.frame(w / 2 - 90, y - 7, w / 2 + 90, y + 21, CARD);
                cv.text(x, y, entries[k], SOFT, 2);
            }
        }
        help("{L} CHOOSE      {A} OK", "{ARROWS} CHOOSE      {SPACE} OK");
    } else if (screen == 2) {   // a run good for the records: its initials, a letter at a time
        if (blink / 10 % 2 == 0) centred(52, "NEW RECORD!", YELLOW, 4);
        snprintf(line, sizeof(line), "SCORE %d", dogfight_score());
        centred(96, line, GREEN, 2);
        centred(124, "ENTER YOUR INITIALS", SOFT, 1);
        const int bw = 44, gap = 14, x0 = (w - 3 * bw - 2 * gap) / 2, y0 = 160;
        for (int k = 0; k < 3; k++) {
            const int x = x0 + k * (bw + gap);
            const bool on = k == letter;
            const char one[2] = {initials[k], 0};
            cv.box(x, y0, x + bw, y0 + 54, 0xFF000000u);
            cv.frame(x, y0, x + bw, y0 + 54, on ? YELLOW : CARD);
            if (on) cv.frame(x + 1, y0 + 1, x + bw - 1, y0 + 53, YELLOW);
            if (!on || blink / 8 % 3 != 2) cv.text(x + (bw - text_w(one, 5)) / 2, y0 + 10, one, on ? YELLOW : GREEN, 5);
            if (on) {   // (up and down: the next and the one before)
                for (int r = 0; r < 5; r++) {
                    cv.box(x + bw / 2 - r, y0 - 12 + r, x + bw / 2 + r + 1, y0 - 11 + r, YELLOW);
                    cv.box(x + bw / 2 - r, y0 + 65 - r, x + bw / 2 + r + 1, y0 + 66 - r, YELLOW);
                }
            }
        }
        help("{L} LETTER      {A} NEXT", "{ARROWS} LETTER      {SPACE} NEXT");
    } else {   // the records: the five best, the run's own blinking
        centred(46, "TOP PILOTS", YELLOW, 4);
        cv.box(w / 2 - 150, 84, w / 2 + 150, 86, GREEN);
        static const char* const nth[5] = {"1ST", "2ND", "3RD", "4TH", "5TH"};
        for (int k = 0; k < DOGFIGHT_RECORDS; k++) {
            char name[4];
            const int score = dogfight_record(k, name), y = 104 + 30 * k;
            const bool mine = k == place;
            if (mine && blink / 10 % 2) continue;
            const uint32_t color = mine ? YELLOW : k == 0 ? GREEN : SOFT;
            const int x = w / 2 - 150;
            cv.text(x, y, nth[k], color, 2);
            if (score > 0) {
                cv.text(x + 56, y, name, color, 2);
                snprintf(line, sizeof(line), "%d", score);
                cv.text(x + 190 - text_w(line, 2), y, line, color, 2);
                cv.text(x + 204, y + 4, dogfight_rank(score), color, 1);
            } else {
                cv.text(x + 56, y, "---", DIM, 2);
                cv.text(x + 190 - text_w("-----", 2), y, "-----", DIM, 2);
            }
        }
        help("{B} BACK", "{BKSP} BACK");
    }
}

// PLAY THE TUTORIAL?, on the black: YES and NO (the one chosen filled while
// their row is), DON'T ASK AGAIN and its box, and the keys or buttons that work it
void draw_ask(Canvas& cv, int state, bool pad, bool ps) {
    g_fade = 1, g_ps = ps;
    const int w = cv.w, h = cv.h;
    const int choice = state & 1, row = state >> 1 & 1;
    const bool never = (state & 4) != 0;
    const int bw = 300, bh = 132, bx = (w - bw) / 2, by = (h - bh) / 2 - 10;
    auto centred = [&](int y, const char* words, uint32_t color, int size) { cv.text((w - text_w(words, size)) / 2, y, words, color, size); };
    cv.frame(bx, by, bx + bw, by + bh, GREEN);
    centred(by + 14, "PLAY THE TUTORIAL?", YELLOW, 2);
    centred(by + 36, "LEARN TO FLY AND FIGHT, STEP BY STEP", SOFT, 1);
    for (int i = 0; i < 2; i++) {
        const int cx = w / 2 + (i ? 55 : -55), x0 = cx - 42, y0 = by + 56, x1 = cx + 42, y1 = y0 + 26;
        const char* word = i ? "NO" : "YES";
        const bool chosen = i == choice;
        if (chosen && row == 0) {
            cv.box(x0, y0, x1, y1, YELLOW);
            // (black on the yellow: no dark edge to draw round it)
            const int tx = cx - text_w(word, 2) / 2, ty = y0 + 6;
            for (const char* q = word; *q; q++) {
                const char one[2] = {*q, 0};
                Canvas plain{cv.px, cv.w, cv.h};
                for (const DogfightGlyph& g : DOGFIGHT_GLYPHS) {
                    if (g.c != one[0]) continue;
                    for (int r = 0; r < 7; r++)
                        for (int c = 0; c < 5; c++)
                            if (g.rows[r][c] == '#') plain.box(tx + int(q - word) * 12 + c * 2, ty + r * 2, tx + int(q - word) * 12 + (c + 1) * 2, ty + (r + 1) * 2, EDGE);
                }
            }
        } else {
            const uint32_t edge = chosen ? YELLOW : CARD, ink = chosen ? YELLOW : SOFT;
            cv.frame(x0, y0, x1, y1, edge);
            cv.frame(x0 + 1, y0 + 1, x1 - 1, y1 - 1, edge);
            cv.text(cx - text_w(word, 2) / 2, y0 + 6, word, ink, 2);
        }
    }
    {   // DON'T ASK AGAIN: a box, ticked or not, and its words
        const char* words = "DON'T ASK AGAIN";
        const uint32_t ink = row == 1 ? YELLOW : SOFT;
        const int total = 11 + 8 + text_w(words, 1), x0 = (w - total) / 2, y0 = by + 100;
        cv.frame(x0, y0, x0 + 11, y0 + 11, ink);
        if (row == 1) cv.frame(x0 - 2, y0 - 2, x0 + 13, y0 + 13, ink);
        if (never) cv.box(x0 + 3, y0 + 3, x0 + 8, y0 + 8, GREEN);
        cv.text(x0 + 19, y0 + 2, words, ink);
    }
    const char* help = pad ? "{L} CHOOSE      {A} OK      {B} BACK" : "{ARROWS} CHOOSE      {SPACE} OK      {BKSP} BACK";
    const int hw = tokens(cv, 0, 0, help, SOFT, 1, pad, false);
    tokens(cv, (w - hw) / 2, by + bh + 22, help, SOFT, 1, pad);
}

// Overheated: the heat's marks on, off, on... (fast)
static bool hot_blink() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count() % 400 < 250;
}

// The tutorial's marks round a part of the screen: on, off, on...
static bool focus_blink() {
    float time = 0;
    dogfight_step_shown(&time, nullptr, nullptr, nullptr);
    return std::fmod(time, 0.7f) < 0.45f;
}

// The tutorial's step near the top: TRAINING n/N, a heading for some, what
// to do (with its buttons or keys), and how much of it is done; WELL DONE
// for a moment when it is. SHOT DOWN, TRY AGAIN across the middle in the duel
void draw_step(Canvas& cv, bool pad, bool ps, bool stick) {
    float time = 0, progress = -1, done = -1, retry = 0;
    const int step = dogfight_step_shown(&time, &progress, &done, &retry);
    if (step < 0 || step >= DOGFIGHT_STEPS) return;
    g_ps = ps;
    const int w = cv.w, h = cv.h;
    if (retry > 0) {
        const char* words = "SHOT DOWN - TRY AGAIN";
        cv.text((w - text_w(words, 2)) / 2, h / 2 - 50, words, 0xFFFF4030u, 2);
    }
    struct Words { const char* head; const char* pad; const char* keys; };
    static const Words WORDS[DOGFIGHT_STEPS] = {
        {"WELCOME, PILOT", "A QUICK FLIGHT LESSON BEFORE BATTLE", nullptr},
        {"", "MOVE {L} TO STEER", "{ARROWS} OR THE MOUSE TO STEER"},
        {"", "MOVE {R} SIDEWAYS TO ROLL", "HOLD {A} OR {D} TO ROLL"},
        {"", "HOLD {RB} TO GO FASTER", "HOLD {W} TO GO FASTER"},
        {"", "HOLD {LB} TO SLOW DOWN", "HOLD {S} TO SLOW DOWN"},
        {"", "HOLD {RT} TO FIRE", "HOLD {CLICK} OR {SPACE} TO FIRE"},
        {"LASER HEAT - LEFT OF THE SCREEN", "FULL: NO FIRING FOR 2.5 SECONDS", nullptr},
        {"TWO TIE FIGHTERS!", "PRESS {X} TO LOCK ONE", "PRESS {R-CLICK} OR {T} TO LOCK ONE"},
        {"YELLOW MARKS YOUR TARGET", "PRESS {X} AGAIN TO SWITCH", "PRESS {R-CLICK} OR {T} AGAIN TO SWITCH"},
        {"SHOOT BOTH DOWN", "{X} AGAIN: BACK TO THE FIRST", "{T} AGAIN: BACK TO THE FIRST"},
        {"SHIELD - ON THE SCREEN", "FOUR HITS AND YOU ARE DOWN", nullptr},
        {"RADAR - BOTTOM LEFT", "TIES IN RED, YOUR SQUADRON IN GREEN", nullptr},
        {"THE VIEW", "PRESS {Y} TO HIDE THE COCKPIT", "PRESS {C} TO HIDE THE COCKPIT"},
        {"ORANGE: A TIE ON YOUR TAIL!", "HOLD {LT} + {L} TO BRAKE AND TURN", "HOLD {SHIFT} AND STEER TO BRAKE AND TURN"},
        {"", "NOW SHOOT IT DOWN", nullptr},
        {"FINAL TEST", "ONE TIE, BEHIND YOU. IT SHOOTS BACK", nullptr},
        {"", "BRAKE, TURN AND SHOOT IT DOWN", nullptr},
        {"TRAINING COMPLETE", "THE BATTLE BEGINS", nullptr},
    };
    Words wd = WORDS[step];
    // Not a pad: the keys' words, or a flight stick's, as the player set them (dogfight_prompts)
    const DogfightPrompts p = dogfight_prompts(stick && !pad);
    std::string own;   // (the line for the keys or the stick, when the step has one)
    switch (step) {
    case DOGFIGHT_STEP_STEER: own = p.steer + " TO STEER"; break;
    case DOGFIGHT_STEP_ROLL: own = p.roll + " TO ROLL"; break;
    case DOGFIGHT_STEP_FASTER: own = p.faster + " TO GO FASTER"; break;
    case DOGFIGHT_STEP_SLOWER: own = p.slower + " TO SLOW DOWN"; break;
    case DOGFIGHT_STEP_FIRE: own = "HOLD " + p.fire + " TO FIRE"; break;
    case DOGFIGHT_STEP_LOCK: own = "PRESS " + p.lock + " TO LOCK ONE"; break;
    case DOGFIGHT_STEP_SWITCH: own = "PRESS " + p.lock + " AGAIN TO SWITCH"; break;
    case DOGFIGHT_STEP_CHASE: own = p.lock_short + " AGAIN: BACK TO THE FIRST"; break;
    case DOGFIGHT_STEP_VIEW: own = "PRESS " + p.view + " TO HIDE THE COCKPIT"; break;
    case DOGFIGHT_STEP_BRAKE: own = "HOLD " + p.brake + " AND STEER TO BRAKE AND TURN"; break;
    default: break;
    }
    if (wd.keys && !own.empty()) wd.keys = own.c_str();
    // (no cockpit: no radar nor screen, the corner bottom left says it)
    if (step == DOGFIGHT_STEP_SHIELD && !dogfight_cockpit_on()) wd.head = "SHIELD - BOTTOM LEFT";
    if (step == DOGFIGHT_STEP_HEAT && !dogfight_cockpit_on()) wd.head = "LASER HEAT - BOTTOM LEFT";
    if (step == DOGFIGHT_STEP_RADAR && !dogfight_cockpit_on()) wd = {"SHIPS LEFT - BOTTOM LEFT", "YOUR SQUADRON, THEN THE TIES", nullptr};
    const bool still = dogfight_focus() == step;   // (the flight stands still: PAUSED on the card)
    // (CHASE gone on, X pressed twice: only what is left to do, and the bar)
    if (step == DOGFIGHT_STEP_CHASE && !still) wd = {"", "SHOOT BOTH DOWN", nullptr};
    // (VIEW pressed once, the bar half full: once more, back to the cockpit)
    const std::string view_again = "PRESS " + p.view + " AGAIN FOR THE COCKPIT";
    if (step == DOGFIGHT_STEP_VIEW && progress >= 0.5f) wd = {"CHANGE IT WHENEVER YOU LIKE", "PRESS {Y} AGAIN FOR THE COCKPIT", view_again.c_str()};
    const bool paused = still && step != DOGFIGHT_STEP_SWITCH && step != DOGFIGHT_STEP_CHASE;   // (a part of the screen shown: accept goes on; SWITCH and CHASE: X)
    const std::string more_own = p.accept + (step == DOGFIGHT_STEP_WELCOME ? " START" : " CONTINUE");
    const char* more = pad ? (step == DOGFIGHT_STEP_WELCOME ? "{A} START" : "{A} CONTINUE") : more_own.c_str();
    const char* line = pad || !wd.keys ? wd.pad : wd.keys;
    // In over a moment, out the same before the next
    g_fade = std::clamp(time / 0.25f, 0.0f, 1.0f);
    if (done >= 0) g_fade = std::min(g_fade, std::clamp((1.1f - done) / 0.25f, 0.0f, 1.0f));
    if (step == DOGFIGHT_STEP_COMPLETE) g_fade = std::clamp(time / 0.25f, 0.0f, 1.0f);
    if (g_fade <= 0) return;
    int size = 2;
    int line_w = tokens(cv, 0, 0, line, GREEN, size, pad, false);
    if (line_w > w - 48) size = 1, line_w = tokens(cv, 0, 0, line, GREEN, size, pad, false);
    const bool head = wd.head[0] != 0, bar = progress >= 0 && step != DOGFIGHT_STEP_COMPLETE;
    // (it comes down into its place as it comes in)
    const int box_w = std::max({line_w, head ? text_w(wd.head, 2) : 0, 160}) + 28, bx = (w - box_w) / 2,
              by = 50 - int((1 - std::clamp(time / 0.25f, 0.0f, 1.0f)) * 8.0f);
    const int bh = 12 + (head ? 20 : 0) + 15 + (bar ? 14 : 0) + (paused ? 18 : 0) + 6;
    const uint32_t veil = uint32_t(0.7f * g_fade * 255.0f + 0.5f) << 24;   // (premultiplied: black, see-through)
    cv.box(bx, by, bx + box_w, by + bh, veil);
    cv.frame(bx, by, bx + box_w, by + bh, faded(done >= 0 || step == DOGFIGHT_STEP_COMPLETE ? YELLOW : GREEN));
    // Over it: TRAINING and a pip a step (done green, this one yellow, the rest dim)
    if (step != DOGFIGHT_STEP_COMPLETE && step != DOGFIGHT_STEP_WELCOME) {   // (the welcome: none yet)
        const int steps = DOGFIGHT_STEPS - 2, pips_w = steps * 7 - 3, label_w = text_w("TRAINING", 1);
        const int x0 = (w - label_w - 8 - pips_w) / 2, py = by - 11;
        cv.text(x0, py, "TRAINING", faded(SOFT));
        for (int k = 0; k < steps; k++) {
            const int px = x0 + label_w + 8 + k * 7;
            cv.box(px, py + 2, px + 4, py + 6, faded(k < step - 1 ? GREEN : k == step - 1 ? YELLOW : DIM));
        }
    }
    // Standing still: PAUSED on its top right corner, so the stillness is not taken for a hang
    if (still && step != DOGFIGHT_STEP_WELCOME) {
        const char* word = "PAUSED";
        const int cw = text_w(word, 1) + 8, cx = bx + box_w - cw - 6, cy = by - 5;
        if (std::fmod(time, 0.8f) < 0.5f) {   // (blinking)
            cv.box(cx, cy, cx + cw, cy + 11, faded(YELLOW));
            ink(cv, cx + 4, cy + 2, word, 1);
        }
    }
    int y = by + 10;
    // (the heading in the colour it speaks of: orange, the one attacking you, as its marks)
    const uint32_t head_color = strncmp(wd.head, "ORANGE", 6) == 0 ? ORANGE : YELLOW;
    if (head) cv.text((w - text_w(wd.head, 2)) / 2, y, wd.head, faded(head_color), 2), y += 20;
    tokens(cv, (w - line_w) / 2, y + 7, line, done >= 0 ? YELLOW : GREEN, size, pad);
    y += 21;
    if (paused) {
        const int more_w = tokens(cv, 0, 0, more, SOFT, 1, pad, false);
        tokens(cv, (w - more_w) / 2, y + 4, more, SOFT, 1, pad);
    } else if (bar) {
        const int bar_w = 120, x0 = (w - bar_w) / 2;
        cv.box(x0, y, x0 + bar_w, y + 5, faded(DIM));
        cv.box(x0, y, x0 + int(float(bar_w) * progress + 0.5f), y + 5, faded(YELLOW));
        cv.frame(x0 - 1, y - 1, x0 + bar_w + 1, y + 6, faded(GREEN));
    }
    g_fade = 1;
}

// The braking turn's hint, near the top: an enemy is on the player's tail
void draw_turn_hint(Canvas& cv, float solidness, bool pad, bool ps, bool stick) {
    if (solidness <= 0) return;
    g_fade = solidness, g_ps = ps;
    const int w = cv.w;
    const char* head = "TIE ON YOUR TAIL!";
    // the line under it: HOLD [LT] + [L] TO BRAKE AND TURN, or HOLD [SHIFT] + STEER ...
    // (the keys' or the stick's braking turn as the player set it: dogfight_prompts)
    const std::string brake = dogfight_prompts(stick && !pad).brake;
    const char* tail_words = pad ? "TO BRAKE AND TURN" : "+ STEER TO BRAKE AND TURN";
    Canvas probe{nullptr, 0, 0};
    const int icons = pad ? pad_button(probe, 0, 0, "LT", solid, 1) + 14 + pad_button(probe, 0, 0, "L", solid, 1) : tokens(probe, 0, 0, brake.c_str(), GREEN, 1, false, false);
    const int line_w = text_w("HOLD", 1) + 6 + icons + 6 + text_w(tail_words, 1);
    const int box_w = std::max(text_w(head, 2), line_w) + 24, bx = (w - box_w) / 2, by = 104, bh = 46;
    const uint32_t veil = uint32_t(0.75f * solidness * 255.0f + 0.5f) << 24;   // (premultiplied: black, see-through)
    cv.box(bx, by, bx + box_w, by + bh, veil);
    cv.frame(bx, by, bx + box_w, by + bh, faded(YELLOW));
    cv.text((w - text_w(head, 2)) / 2, by + 6, head, faded(YELLOW), 2);
    int x = (w - line_w) / 2, y = by + 32;
    x = cv.text(x, y - 3, "HOLD", faded(GREEN)) + 6;
    if (pad) {
        x += pad_button(cv, x, y, "LT", faded, 1);
        cv.text(x + 4, y - 3, "+", faded(WHITE));
        x += 14;
        x += pad_button(cv, x, y, "L", faded, 1) + 6;
    } else {
        x += tokens(cv, x, y, brake.c_str(), GREEN, 1, false) + 6;
    }
    cv.text(x, y - 3, tail_words, faded(GREEN));
    g_fade = 1;
}

}  // namespace

// The help's words for the keys and a flight stick (dogfight.h): set by the
// window thread when they change, read by whoever draws
namespace {
std::mutex g_prompts_lock;
DogfightPrompts g_prompts_keys, g_prompts_stick;
}   // namespace

void dogfight_set_prompts(const DogfightPrompts& keys, const DogfightPrompts& stick) {
    std::lock_guard<std::mutex> hold(g_prompts_lock);
    g_prompts_keys = keys, g_prompts_stick = stick;
}

DogfightPrompts dogfight_prompts(bool stick) {
    std::lock_guard<std::mutex> hold(g_prompts_lock);
    return stick ? g_prompts_stick : g_prompts_keys;
}

// The tutorial's, over everything: while it shows a part of the screen the
// rest goes dark, that part with a yellow frame round it, blinking; then its
// words (draw_step)
void draw_tutorial(Canvas& cv) {
    const int focus = dogfight_focus(), w = cv.w, h = cv.h;
    int box[4] = {0, 0, -1, -1};
    if (focus == DOGFIGHT_STEP_SHIELD || focus == DOGFIGHT_STEP_RADAR || focus == DOGFIGHT_STEP_HEAT) {
        if (dogfight_cockpit_on()) {
            if (dogfight_focus_area(box)) box[0] -= 6, box[1] -= 6, box[2] += 6, box[3] += 6;
        } else {   // (the rows bottom left: the fighters left, the shield, the lasers' heat)
            const int row = h - 68 + (focus == DOGFIGHT_STEP_SHIELD ? 12 : focus == DOGFIGHT_STEP_HEAT ? 48 : 0);
            box[0] = 17, box[1] = row - 4, box[2] = 22 + 128, box[3] = row + 10;
        }
    }
    if (box[2] > box[0]) {
        // (darker, what is drawn there kept under it: premultiplied)
        const float a = 0.6f;
        auto dim = [&](int x0, int y0, int x1, int y1) {
            x0 = std::max(x0, 0), y0 = std::max(y0, 0), x1 = std::min(x1, w), y1 = std::min(y1, h);
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++) {
                    uint32_t& p = cv.px[y * w + x];
                    auto part = [&](int shift) { return uint32_t(float(p >> shift & 0xFF) * (1 - a) + 0.5f) << shift; };
                    const uint32_t alpha = uint32_t(float(p >> 24) * (1 - a) + a * 255.0f + 0.5f);
                    p = alpha << 24 | part(16) | part(8) | part(0);
                }
        };
        dim(0, 0, w, box[1]);
        dim(0, box[3], w, h);
        dim(0, box[1], box[0], box[3]);
        dim(box[2], box[1], w, box[3]);
        if (focus_blink()) cv.frame(box[0], box[1], box[2], box[3], YELLOW);
    }
    draw_step(cv, g_dogfight_controls.pad, g_dogfight_controls.playstation, g_dogfight_controls.stick);
}

void dogfight_draw_hud(uint32_t* front, int w, int h) {
    Canvas cv{front, w, h};
    // How the match went, across the middle (over the cockpit too), with the
    // player's kills and the time it took
    // (the player's fall first: the view flashes red, then goes to black, and the words come over that)
    const float flash = dogfight_flash(), dark = dogfight_dark();
    if (flash > 0 || dark > 0) {
        // (premultiplied BGRA: black as solid as `dark`, and the flash's red over it)
        const float red = 0.55f * flash * (1 - dark);
        const uint32_t veil = uint32_t(std::min(1.0f, dark + red) * 255.0f + 0.5f) << 24 | uint32_t(red * 255.0f + 0.5f) << 16 | uint32_t(red * 0.18f * 255.0f + 0.5f) << 8;
        cv.box(0, 0, w, h, veil);
    }
    // The opening: the mode's name over the black, big, and what is played under it
    if (const float title = dogfight_title(); title > 0) {
        auto shade = [&](uint32_t c) {   // (over black: dimmer is fainter)
            auto part = [&](int shift) { return uint32_t(float(c >> shift & 0xFF) * title + 0.5f) << shift; };
            return 0xFF000000u | part(16) | part(8) | part(0);
        };
        const char* name = "DOGFIGHT";
        cv.text((w - 6 * 8 * int(strlen(name))) / 2 + 4, h / 2 - 52, name, shade(YELLOW), 8);
        cv.box(w / 2 - 150, h / 2 + 14, w / 2 + 150, h / 2 + 16, shade(GREEN));
        cv.text((w - 6 * 3 * int(strlen(DOGFIGHT_MODE_NAME))) / 2 + 1, h / 2 + 26, DOGFIGHT_MODE_NAME, shade(GREEN), 3);
        return;
    }
    if (const int ask = dogfight_ask(); ask >= 0) {   // PLAY THE TUTORIAL?, on the black
        draw_ask(cv, ask, g_dogfight_controls.pad, g_dogfight_controls.playstation);
        return;
    }
    if (const int screen = dogfight_screen(nullptr, nullptr, nullptr, nullptr); screen > 0) {   // the mode's menu, the initials, the records
        cv.box(0, 0, w, h, 0xFF000000u);
        draw_screen(cv, screen, g_dogfight_controls.pad, g_dogfight_controls.playstation);
        return;
    }
    if (dogfight_dark() > 0 && !dogfight_result()) return;   // (the opening's black lifting: nothing over it yet)
    if (const int result = dogfight_result(); result == DOGFIGHT_VICTORY || dark >= 0.8f) {
        auto centred = [&](int y, const char* words, uint32_t color, int size) { cv.text((w - 6 * size * int(strlen(words))) / 2, y, words, color, size); };
        centred(h / 2 - 76, result == DOGFIGHT_VICTORY ? "VICTORY" : "DEFEATED", YELLOW, 4);
        // The run's score, the rank it earns, and the best (or a new record, blinking)
        char line[48];
        snprintf(line, sizeof(line), "SCORE %d", dogfight_score());
        centred(h / 2 - 36, line, YELLOW, 2);
        snprintf(line, sizeof(line), "RANK  %s", dogfight_rank(dogfight_score()));
        centred(h / 2 - 12, line, GREEN, 2);
        const int took = int(dogfight_took());
        snprintf(line, sizeof(line), "KILLS %d   TIME %d:%02d", dogfight_kills(), took / 60, took % 60);
        centred(h / 2 + 16, line, GREEN, 1);
        static int blink = 0;
        if (dogfight_new_best()) {
            if (++blink / 10 % 2 == 0) centred(h / 2 + 34, "NEW RECORD", YELLOW, 2);
        } else {
            snprintf(line, sizeof(line), "BEST %d", dogfight_best_score());
            centred(h / 2 + 34, line, GREEN, 1);
        }
    }
    if (dogfight_result() == DOGFIGHT_DEFEAT && dark >= 0.8f) return;   // (the fall's result on the black: nothing of the flight under it)
    // The score, top right while flying: the points, the streak's multiplier
    // under them, and for a moment the points of the last kill
    if (!dogfight_result()) {
        // Where the nose points (the cannons' aim): a small cross with a gap
        // in the middle and a dark edge, out of the way of a round's bonus
        int bonus_lines[5];
        if (const float since = dogfight_bonus(bonus_lines); !(since >= 0 && since < 5.8f)) {
            const int cx = w / 2, cy = h / 2;
            for (int pass = 0; pass < 2; pass++) {
                const int e = pass ? 0 : 1;
                const uint32_t color = pass ? GREEN : EDGE;
                cv.box(cx - 9 - e, cy - e, cx - 3 + e, cy + 1 + e, color);
                cv.box(cx + 4 - e, cy - e, cx + 10 + e, cy + 1 + e, color);
                cv.box(cx - e, cy - 9 - e, cx + 1 + e, cy - 3 + e, color);
                cv.box(cx - e, cy + 4 - e, cx + 1 + e, cy + 10 + e, color);
            }
            // (overheated: said under it, blinking, the cannons silent until it goes)
            if (dogfight_overheated() && hot_blink()) {
                const char* words = "OVERHEAT";
                const int tw = 6 * int(strlen(words)) - 1;
                cv.box(cx - tw / 2 - 2, cy + 15, cx + tw / 2 + 3, cy + 25, EDGE);
                cv.text(cx - tw / 2, cy + 16, words, RED);
            }
        }
        char line[32];
        // (none in the tutorial: its words go there, and its points count for nothing)
        const bool training = dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) >= 0;
        snprintf(line, sizeof(line), "SCORE %d", dogfight_score());
        if (!training) cv.text(w - 22 - 6 * int(strlen(line)), 14, line, GREEN);
        const int mult = training ? 1 : dogfight_multiplier();
        if (mult > 1) {
            char times[16];
            snprintf(times, sizeof(times), "X%d", mult);
            cv.text(w - 22 - 12 * int(strlen(times)), 26, times, YELLOW, 2);
        }
        float age = -1;
        // (in the tutorial lower, under its card)
        if (const int gained = dogfight_gained(&age); gained > 0 && age >= 0 && age < 1.2f) {
            snprintf(line, sizeof(line), "%d", gained);
            cv.text(w - 22 - 6 * int(strlen(line)), training ? 146 : 46, line, YELLOW);
        }
        // A round won: its bonus line by line in the middle, then the whole of it
        int lines[5];
        if (const float since = dogfight_bonus(lines); since >= 0 && since < 5.8f) {
            static const char* const names[4] = {"TIME", "WINGMEN", "SHIELD", "ACCURACY"};
            const int x0 = w / 2 - 130, x1 = w / 2 + 130;
            int total = 0;
            for (int k = 0; k < 4; k++) {
                total += lines[k];
                if (since < 0.6f + 0.45f * float(k)) continue;
                char name[24], value[16];
                if (k == 3) snprintf(name, sizeof(name), "%s %d%%", names[k], lines[4]);
                else snprintf(name, sizeof(name), "%s", names[k]);
                snprintf(value, sizeof(value), "%d", lines[k]);
                const int y = h / 2 - 30 + 18 * k;
                cv.text(x0, y, name, GREEN, 2);
                cv.text(x1 - 12 * int(strlen(value)), y, value, YELLOW, 2);
            }
            if (since >= 2.6f) {
                char value[16];
                snprintf(value, sizeof(value), "%d", total);
                const int y = h / 2 - 30 + 18 * 4 + 8;
                cv.box(x0, y - 6, x1, y - 4, GREEN);
                cv.text(x0, y, "ROUND BONUS", YELLOW, 2);
                cv.text(x1 - 12 * int(strlen(value)), y, value, YELLOW, 2);
            }
        }
    }
    // The last friend has fallen: said across the view for a moment, blinking at first
    if (dogfight_message() == DOGFIGHT_ALONE && !dogfight_result()) {
        static int blink = 0;
        const char* words = "ALL WINGMEN LOST - YOU ARE ALONE";
        if (++blink / 8 % 2 == 0) cv.text((w - 6 * 2 * int(strlen(words))) / 2, 92, words, YELLOW, 2);
    }
    if (!dogfight_result()) draw_turn_hint(cv, dogfight_turn_hint(), g_dogfight_controls.pad, g_dogfight_controls.playstation, g_dogfight_controls.stick);
    if (dogfight_cockpit_on()) {   // the cockpit's screen shows the rest instead
        draw_tutorial(cv);
        return;
    }
    // Before a round's fight, across the top (with a cockpit its hologram
    // says it): what is going on, each side's number as it is told, and the
    // seconds to the fight counted down under the round
    if (!dogfight_result()) {
        static int blink = 0;
        blink++;
        auto centred = [&](int y, const char* words, uint32_t color, int size) { cv.text((w - 6 * size * int(strlen(words))) / 2, y, words, color, size); };
        char words[32];
        if (const int banner = dogfight_banner(); banner && blink / 6 % 4 != 3) {
            if (banner == DOGFIGHT_BANNER_CLEAR) snprintf(words, sizeof(words), "ROUND %d CLEAR", dogfight_round());
            else snprintf(words, sizeof(words), "%s", banner == DOGFIGHT_BANNER_ENEMIES ? "ENEMIES DETECTED" : "REINFORCEMENTS ARE COMING");
            centred(46, words, banner == DOGFIGHT_BANNER_ENEMIES ? 0xFFFF4030u : YELLOW, 2);
        }
        const float count = dogfight_countdown();
        if (count > 0) {
            if (dogfight_round() >= dogfight_rounds()) snprintf(words, sizeof(words), "FINAL ROUND");
            else snprintf(words, sizeof(words), "ROUND %d", dogfight_round());
            centred(46, words, YELLOW, 2);
        }
        bool telling = false;
        for (int k = 0; k < 2; k++)
            if (const float told = dogfight_told(k == 1); told >= 0.2f && told < 2.0f) {
                snprintf(words, sizeof(words), "%d %s", dogfight_side(k == 1), k ? "TIE FIGHTERS" : "X-WINGS");
                centred(70, words, k ? 0xFFFF4030u : GREEN, 3);
                telling = true;
            }
        if (count > 0 && !telling) {
            snprintf(words, sizeof(words), "%d", int(std::ceil(count)));
            centred(70, words, YELLOW, 5);
        }
    }
    // Bottom left: the fighters left on each side, the shield, SPEED and its
    // number, the throttle as a bar under it
    int x = 22, y = h - 68;
    {
        char left[16];
        snprintf(left, sizeof(left), "%d", dogfight_left(false));
        int after = cv.text(cv.text(x, y, "X-WING", GREEN) + 6, y, left, YELLOW);
        snprintf(left, sizeof(left), "%d", dogfight_left(true));
        cv.text(cv.text(after + 12, y, "TIE", GREEN) + 6, y, left, YELLOW);
        if (const float theirs = dogfight_target_shield(); theirs >= 0) {   // the locked enemy's shield
            snprintf(left, sizeof(left), "%03d", int(theirs * 100 + 0.5f));
            cv.text(cv.text(x + 132, y, "TARGET", GREEN) + 6, y, left, YELLOW);
        }
    }
    y += 12;
    {
        char shield[24];
        snprintf(shield, sizeof(shield), "%03d", int(dogfight_shield() * 100 + 0.5f));
        cv.text(cv.text(x, y, "SHIELD", GREEN) + 6, y, shield, YELLOW);
        if (dogfight_warning()) cv.text(x + 90, y, "WARNING", YELLOW);
    }
    y += 12;
    int after = cv.text(x, y, "SPEED", GREEN);
    char number[16];
    snprintf(number, sizeof(number), "%03d", std::clamp(int(dogfight_speed() + 0.5f), 0, 999));
    cv.text(after + 6, y, number, YELLOW);
    y += 12;
    after = cv.text(x, y, "THROTTLE", GREEN);
    const int bar_x = after + 6, bar_w = 60;
    cv.box(bar_x - 1, y - 1, bar_x + bar_w + 1, y + 8, EDGE);
    cv.box(bar_x, y, bar_x + bar_w, y + 7, DIM);
    cv.box(bar_x, y, bar_x + int(float(bar_w) * dogfight_speed_part() + 0.5f), y + 7, YELLOW);
    const int mark = bar_x + int(float(bar_w - 2) * std::clamp(dogfight_throttle(), 0.0f, 1.0f) + 0.5f);
    cv.box(mark, y - 1, mark + 2, y + 8, GREEN);   // where the throttle asks the speed to be
    cv.frame(bar_x - 1, y - 1, bar_x + bar_w + 1, y + 8, GREEN);
    // The cannons' heat, red as it fills; overheated, blinking
    y += 12;
    cv.text(x, y, "LASERS", GREEN);
    const float heat = dogfight_heat();
    const bool hot = dogfight_overheated(), lit = !hot || hot_blink();
    cv.box(bar_x - 1, y - 1, bar_x + bar_w + 1, y + 8, EDGE);
    cv.box(bar_x, y, bar_x + bar_w, y + 7, DIM_RED);
    if (lit) cv.box(bar_x, y, bar_x + int(float(bar_w) * heat + 0.5f), y + 7, RED);
    cv.frame(bar_x - 1, y - 1, bar_x + bar_w + 1, y + 8, GREEN);
    draw_tutorial(cv);
}
