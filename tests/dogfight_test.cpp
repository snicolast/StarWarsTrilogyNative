// DOGFIGHT's flight (src/dogfight/dogfight.cpp): which way each control turns
// the ship, that its axes stay square, and the throttle
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../src/dogfight/dogfight.h"

static int g_failed = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAILED line %d: %s\n", __LINE__, #cond);            \
            g_failed++;                                                 \
        }                                                               \
    } while (0)

// The camera's right, down and forward after `seconds` with the controls held
struct Flown {
    float pos[3], right[3], down[3], fwd[3];
};
static Flown fly(float pitch, float yaw, float roll, float throttle, float seconds) {
    DogfightControls& c = g_dogfight_controls;
    c.pitch = pitch, c.yaw = yaw, c.roll = roll, c.throttle = throttle;
    c.absolute = false;
    dogfight_reset();
    for (int i = 0; i < int(seconds * 60); i++) dogfight_step(1.0f / 60);
    auto s = dogfight_scene();
    Flown f;
    for (int i = 0; i < 3; i++) {
        f.pos[i] = s->cam_pos[i];
        f.right[i] = s->cam_axes[i], f.down[i] = s->cam_axes[3 + i], f.fwd[i] = s->cam_axes[6 + i];
    }
    return f;
}
static float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

int main() {
    dogfight_set_tutorial(false);   // (the tutorial's question: only in its own test below)
    dogfight_set_menu(false);       // (the mode's menu too)
    dogfight_set_ai(false);   // (the enemy fighters stand still for the tests of the flight and the cannons)
    // World axes: x right, y down, z forward
    Flown straight = fly(0, 0, 0, 0, 1);
    CHECK(straight.pos[2] > 20 && std::fabs(straight.pos[0]) < 1e-3f && std::fabs(straight.pos[1] + 1) < 1e-3f);   // (the eye: 1 above the ship)
    Flown right = fly(0, 1, 0, 0, 0.5f);
    CHECK(right.fwd[0] > 0.3f && std::fabs(right.fwd[1]) < 1e-3f);   // the nose to the right, level
    Flown up = fly(1, 0, 0, 0, 0.5f);
    CHECK(up.fwd[1] < -0.3f && std::fabs(up.fwd[0]) < 1e-3f);        // stick back: the nose up (-y)
    Flown rolled = fly(0, 0, 1, 0, 0.3f);
    CHECK(rolled.right[1] > 0.3f && rolled.fwd[2] > 0.999f);         // the right wing down, the nose where it was

    // Everything held for a minute: the axes are still unit and square
    Flown long_turn = fly(0.7f, -0.5f, 1, 1, 60);
    CHECK(std::fabs(dot(long_turn.fwd, long_turn.fwd) - 1) < 1e-4f);
    CHECK(std::fabs(dot(long_turn.right, long_turn.right) - 1) < 1e-4f);
    CHECK(std::fabs(dot(long_turn.down, long_turn.down) - 1) < 1e-4f);
    CHECK(std::fabs(dot(long_turn.fwd, long_turn.right)) < 1e-4f);
    CHECK(std::fabs(dot(long_turn.fwd, long_turn.down)) < 1e-4f);
    CHECK(std::fabs(dot(long_turn.right, long_turn.down)) < 1e-4f);

    // The throttle: up to full and down to the slowest, never past either
    fly(0, 0, 0, 1, 10);
    float fast = dogfight_speed();
    CHECK(dogfight_throttle() == 1.0f && fast > 150 && fast <= 160.01f);
    fly(0, 0, 0, -1, 10);
    CHECK(dogfight_throttle() == 0.0f && dogfight_speed() < 30 && dogfight_speed() >= 19.99f);
    // A flight stick's lever is the throttle itself
    g_dogfight_controls.absolute = true;
    g_dogfight_controls.throttle = 0.25f;
    dogfight_step(1.0f / 60);
    CHECK(dogfight_throttle() == 0.25f);

    // The scene: every ship has its models and a square matrix
    auto scene = dogfight_scene();
    {
        // (and the player's own; the engines' glows are items too: four an X-wing, three a capital ship)
        int glows = 0;
        for (const auto& it : scene->items) glows += it.models[0] == 0xEE5CCE || it.models[0] == 0xF05EA2;
        CHECK(int(scene->items.size()) - glows == dogfight_ships() && dogfight_ships() > 8 && glows == (dogfight_side(false) - 1) * 4 + 2 * 3);
    }
    for (const auto& it : scene->items) {
        CHECK(it.count >= 1 && it.count <= 4 && it.models[0] != 0 && it.m[15] == 1);
        CHECK(std::fabs(dot(it.m, it.m) - 1) < 1e-3f && std::fabs(dot(it.m, it.m + 4)) < 1e-3f);
        // not mirrored: x cross y = z
        float z[3] = {it.m[1] * it.m[6] - it.m[2] * it.m[5], it.m[2] * it.m[4] - it.m[0] * it.m[6], it.m[0] * it.m[5] - it.m[1] * it.m[4]};
        CHECK(std::fabs(dot(z, it.m + 8) - 1) < 1e-3f);
    }
    // The cannons: bolts while the button is held, none left a while after
    {
        dogfight_reset();
        g_dogfight_controls.absolute = false;
        g_dogfight_controls.fire = true;
        fly(0, 0, 0, 0, 0.5f);
        // (the dust going by is drawn as plain streaks: not counted)
        auto bolts = [](const R3DNativeScene& sc) {
            int n = 0, dust = 0;
            for (const auto& b : sc.beams) b.plain ? dust++ : n++;
            CHECK(dust > 20);
            return n;
        };
        auto firing = dogfight_scene();
        CHECK(bolts(*firing) >= 3 && bolts(*firing) <= 8);
        g_dogfight_controls.fire = false;
        fly(0, 0, 0, 0, 3);
        CHECK(bolts(*dogfight_scene()) == 0);
        // The heat: held down, overheated in about three seconds; then silent
        // until it has all gone (2.5 s), and firing again
        {
            DogfightControls& c = g_dogfight_controls;
            c.fire = true;
            dogfight_reset();
            int frames = 0;
            while (!dogfight_overheated() && frames < 60 * 6) dogfight_step(1.0f / 60), frames++;
            CHECK(dogfight_overheated() && frames > 60 * 2.5f && frames < 60 * 3.5f && dogfight_heat() > 0.99f);
            for (int i = 0; i < 60 * 2; i++) dogfight_step(1.0f / 60);
            CHECK(dogfight_overheated() && dogfight_heat() < 0.3f);
            for (int i = 0; i < 60; i++) dogfight_step(1.0f / 60);
            CHECK(!dogfight_overheated() && dogfight_heat() > 0);   // (held: firing again)
            // let go, it goes down by itself
            c.fire = false;
            for (int i = 0; i < 60 * 3; i++) dogfight_step(1.0f / 60);
            CHECK(dogfight_heat() == 0);
        }
        // The target lock: a press takes an enemy and marks it (brackets and
        // an arrow, ten lines, its shield's four pips and the distance's 28 strokes); another press, another enemy
        CHECK(!dogfight_locked() && dogfight_scene()->marks.size() == 51 * 6);   // (the marks of the one attacking, the notice of a fall and of a hit taken: there, with no size)
        g_dogfight_controls.lock = true;
        dogfight_step(1.0f / 60);
        g_dogfight_controls.lock = false;
        dogfight_step(1.0f / 60);
        CHECK(dogfight_locked() && dogfight_scene()->marks.size() == 93 * 6);
        for (const auto& v : dogfight_scene()->marks) CHECK(v.pos[2] < 0 && v.pos[2] > -0.3f);
        // Chasing the nearest TIE fighter and firing at it: it blows up
        const int before = dogfight_ships();
        bool blast_seen = false;
        float target[3] = {};
        {
            auto sc = dogfight_scene();
            float best = 1e30f;
            for (const auto& it : sc->items) {
                if (it.models[0] != 0xEDB841) continue;
                float d[3] = {it.m[12] - sc->cam_pos[0], it.m[13] - sc->cam_pos[1], it.m[14] - sc->cam_pos[2]};
                if (dot(d, d) < best) best = dot(d, d), memcpy(target, it.m + 12, sizeof(target));
            }
            CHECK(best < 1e30f);
        }
        for (int i = 0; i < 60 * 90 && dogfight_kills() == 0; i++) {
            auto sc = dogfight_scene();
            float d[3] = {target[0] - sc->cam_pos[0], target[1] - sc->cam_pos[1], target[2] - sc->cam_pos[2]};
            float len = std::sqrt(dot(d, d));
            float x = dot(d, sc->cam_axes) / len, y = dot(d, sc->cam_axes + 3) / len, z = dot(d, sc->cam_axes + 6) / len;
            g_dogfight_controls.yaw = std::clamp(4 * x, -1.0f, 1.0f);
            g_dogfight_controls.pitch = std::clamp(-4 * y, -1.0f, 1.0f);
            g_dogfight_controls.throttle = len > 400 ? 1.0f : -1.0f;
            g_dogfight_controls.fire = z > 0.999f && len < 1200;
            dogfight_step(1.0f / 60);
            blast_seen |= !dogfight_scene()->blasts.empty();
        }
        CHECK(dogfight_kills() == 1 && dogfight_ships() == before - 1 && blast_seen);
        g_dogfight_controls.fire = false;
        g_dogfight_controls.yaw = g_dogfight_controls.pitch = g_dogfight_controls.throttle = 0;
        fly(0, 0, 0, 0, 2);
        CHECK(dogfight_scene()->blasts.empty());
    }
    // The braking turn: it turns tighter and slows, while its charge lasts; the charge comes back
    {
        Flown plain = fly(0, 1, 0, 0, 1.5f);
        g_dogfight_controls.drift = true;
        Flown tight = fly(0, 1, 0, 0, 1.5f);
        CHECK(tight.fwd[2] < plain.fwd[2] - 0.2f && dogfight_speed() < 40 && dogfight_charge() < 0.5f);
        for (int i = 0; i < 60 * 3; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_charge() == 0);
        g_dogfight_controls.drift = false;
        for (int i = 0; i < 60 * 8; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_charge() == 1);
        g_dogfight_controls.yaw = 0;
    }
    // The enemy pilots: flying straight, the fighters move, stay whole
    // (orthonormal, within their speeds), fire green bolts and wear the
    // shield down; the warning comes on at some time
    {
        dogfight_set_ai(true);
        dogfight_reset();
        // A round begins calmly: the squadron's number told and no enemy
        // yet, every fighter at one speed; then the enemy is detected, its
        // number told, and three seconds are counted down. No one fires before the fight
        {
            // (the mode opens in black under its title, which is gone before the view comes)
            CHECK(dogfight_told(false) < 0);
            for (int i = 0; i < 60 * 2; i++) dogfight_step(1.0f / 60);
            CHECK(dogfight_dark() == 1 && dogfight_title() == 1 && dogfight_told(false) < 0);
            for (int i = 0; i < 150; i++) dogfight_step(1.0f / 60);
            CHECK(dogfight_dark() == 0 && dogfight_title() == 0 && dogfight_told(false) >= 0);
            for (int i = 0; i < 60 * 2; i++) dogfight_step(1.0f / 60);
            CHECK(dogfight_told(false) > 1.9f && dogfight_told(true) < 0 && dogfight_left(true) == 0 && std::fabs(dogfight_speed() - 100) < 0.5f);
            bool detected = false, counted = false, fought = false;
            int bolts = 0;
            for (int i = 0; i < 60 * 14 && !fought; i++) {
                dogfight_step(1.0f / 60);
                if (!detected && dogfight_banner() != DOGFIGHT_BANNER_ENEMIES) g_dogfight_controls.fire = false;
                else g_dogfight_controls.fire = true;
                const bool calm = dogfight_banner() == DOGFIGHT_BANNER_ENEMIES || dogfight_countdown() > 0;
                if (dogfight_banner() == DOGFIGHT_BANNER_ENEMIES) detected = true;
                if (dogfight_countdown() > 0) {
                    counted = true;
                    CHECK(dogfight_told(true) > 0 && dogfight_left(true) > dogfight_left(false));
                }
                if (calm)
                    for (const auto& b : dogfight_scene()->beams) bolts += !b.plain;
                fought = counted && !calm;
            }
            CHECK(detected && counted && fought && bolts == 0);
            CHECK(dogfight_song() == 1 && dogfight_music_level() == 1);   // (the first round's piece of music)
            g_dogfight_controls.fire = false;
        }
        g_dogfight_controls.pitch = g_dogfight_controls.yaw = g_dogfight_controls.roll = g_dogfight_controls.throttle = 0;
        auto start = dogfight_scene();
        bool green = false, warned = false, tie_sound = false, lost = false;
        std::shared_ptr<const R3DNativeScene> end;   // (a few seconds in: the match may be lost, and begun again, within the minute)
        float least = 1;
        for (int i = 0; i < 60 * 60; i++) {
            dogfight_step(1.0f / 60);
            tie_sound |= (dogfight_take_sounds() & DOGFIGHT_SOUND_TIE) != 0;
            warned |= dogfight_warning();
            least = std::min(least, dogfight_shield());
            lost |= dogfight_result() == DOGFIGHT_DEFEAT;
            if (i == 60 * 5) end = dogfight_scene();
            if (i % 30) continue;
            auto sc = dogfight_scene();
            for (const auto& b : sc->beams) green |= b.color == 0xFF30FF28u;
            for (const auto& it : sc->items) {
                CHECK(std::fabs(dot(it.m, it.m) - 1) < 1e-3f && std::fabs(dot(it.m + 4, it.m + 4) - 1) < 1e-3f && std::fabs(dot(it.m + 8, it.m + 8) - 1) < 1e-3f);
                CHECK(std::fabs(dot(it.m, it.m + 4)) < 1e-3f && std::fabs(dot(it.m, it.m + 8)) < 1e-3f && std::fabs(dot(it.m + 4, it.m + 8)) < 1e-3f);
            }
        }
        int moved = 0;
        for (size_t i = 0; i < std::min(start->items.size(), end->items.size()); i++)
            if (start->items[i].models[0] == 0xEDB841 && std::fabs(start->items[i].m[12] - end->items[i].m[12]) > 1) moved++;
        printf("ai: least shield %.2f, moved %d, green %d, warned %d\n", least, moved, green, warned);
        CHECK(moved >= 5 && green && warned && tie_sound && least < 1.0f);
        // Last man standing: flying straight on, the player falls, and the
        // run begins again: the squadron whole, the enemy yet to come
        (void)lost;
        for (int i = 0; i < 60 * 300 && dogfight_result() != DOGFIGHT_DEFEAT; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_result() == DOGFIGHT_DEFEAT && dogfight_shield() == 0);
        for (int i = 0; i < 60 * 8; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_result() == 0 && dogfight_round() == 1 && dogfight_left(false) == dogfight_side(false) && dogfight_left(true) == 0 && dogfight_told(true) < 0 && dogfight_shield() == 1);
        CHECK(dogfight_side(false) >= 3 && dogfight_side(false) <= 4);
        dogfight_set_ai(false);
        dogfight_reset();
    }
    // PLAY THE TUTORIAL?: after the title, on the black, the flight standing
    // still; the press held from the menu is not an answer; left/right picks
    // YES or NO, down the row of DON'T ASK AGAIN, accept ticks it or answers
    {
        dogfight_set_ai(true);
        dogfight_set_tutorial(true);
        DogfightControls& c = g_dogfight_controls;
        c.pitch = c.yaw = c.roll = c.throttle = 0;
        c.nav_x = c.nav_y = 0;
        c.accept = true;   // (held from the menu's press)
        dogfight_reset();
        int seen = 0;   // (black on every step, the one the question begins on too)
        for (int i = 0; i < 60 * 5; i++) dogfight_step(1.0f / 60), seen += dogfight_dark() < 1;
        CHECK(seen == 0);
        CHECK(dogfight_ask() == 0 && dogfight_dark() == 1 && dogfight_title() == 0 && dogfight_opening());   // (no music under the question)
        const float z = dogfight_scene()->cam_pos[2];
        for (int i = 0; i < 60; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_ask() == 0 && dogfight_scene()->cam_pos[2] == z);   // (still held: nothing moves, nothing answered)
        auto push = [&](float x, float y) {
            c.nav_x = x, c.nav_y = y;
            dogfight_step(1.0f / 60);
            dogfight_step(1.0f / 60);
            c.nav_x = c.nav_y = 0;
            dogfight_step(1.0f / 60);
        };
        auto press = [&]() {
            c.accept = false;
            dogfight_step(1.0f / 60);
            c.accept = true;
            dogfight_step(1.0f / 60);
            dogfight_step(1.0f / 60);
            c.accept = false;
            dogfight_step(1.0f / 60);
        };
        push(1, 0);
        CHECK(dogfight_ask() == 1);   // NO
        push(-1, 0);
        CHECK(dogfight_ask() == 0);   // YES
        push(1, 0);
        push(0, 1);
        CHECK(dogfight_ask() == 3);   // NO, on the row of the box
        press();
        CHECK(dogfight_ask() == 7);   // ticked
        {
            static uint32_t front[496 * 384];
            for (int pad = 0; pad < 3; pad++) {   // (the keys, an Xbox pad's buttons, a PlayStation pad's)
                c.pad = pad >= 1, c.playstation = pad == 2;
                std::fill(front, front + 496 * 384, 0u);
                dogfight_draw_hud(front, 496, 384);
                int lit = 0;
                for (uint32_t p : front) lit += p != 0;
                CHECK(lit > 3000);
            }
            c.pad = c.playstation = false;
        }
        press();
        CHECK(dogfight_ask() == 3);   // (untouched again: the test saves nothing)
        push(0, -1);
        CHECK(dogfight_ask() == 1);
        press();   // NO: the battle, its black lifting as after the title
        CHECK(dogfight_ask() == -1 && dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == -1);
        for (int i = 0; i < 60 * 2; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_dark() == 0 && dogfight_told(false) >= 0);
    }
    // The tutorial (the menu's TUTORIAL: straight into it after the title):
    // each step is done when the player does what it says, then the next
    {
        DogfightControls& c = g_dogfight_controls;
        c.pitch = c.yaw = c.roll = c.throttle = 0;
        c.fire = c.lock = c.accept = false;
        dogfight_tutorial_next();
        dogfight_reset();
        int flashed = 0;   // (from the title to the tutorial: black all the way, then it lifts; no frame of the scene between)
        for (int i = 0; i < 60 * 5; i++) dogfight_step(1.0f / 60), flashed += i < 60 * 3.5f && dogfight_dark() < 0.5f;
        CHECK(flashed == 0);
        // (first the welcome, standing still until accept)
        auto read = [&]() {
            c.accept = false;
            for (int i = 0; i < 100; i++) dogfight_step(1.0f / 60);
            c.accept = true;
            dogfight_step(1.0f / 60);
            c.accept = false;
            for (int i = 0; i < 80; i++) dogfight_step(1.0f / 60);   // (its WELL DONE, then the next)
        };
        CHECK(dogfight_ask() == -1 && dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == DOGFIGHT_STEP_WELCOME && dogfight_focus() == DOGFIGHT_STEP_WELCOME);
        CHECK(dogfight_song() == 0);   // (the tutorial: the stage's own music)
        read();
        CHECK(dogfight_ask() == -1 && dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == DOGFIGHT_STEP_STEER);
        CHECK(dogfight_ships() < 8);   // (alone: the squadron gone, the capital ships the scenery)
        for (int i = 0; i < 60 * 2; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == DOGFIGHT_STEP_STEER && dogfight_dark() == 0);   // (it waits for the player)
        auto until = [&](int want, float seconds) {
            for (int i = 0; i < int(seconds * 60); i++) {
                dogfight_step(1.0f / 60);
                if (dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == want) return true;
            }
            return false;
        };
        c.pitch = 0.6f;
        CHECK(until(DOGFIGHT_STEP_ROLL, 4));
        c.pitch = 0, c.roll = 1;   // (a whole turn round: near 3 s)
        CHECK(until(DOGFIGHT_STEP_FASTER, 5));
        c.roll = 0, c.throttle = 1;
        CHECK(until(DOGFIGHT_STEP_SLOWER, 4));
        c.throttle = -1;
        CHECK(until(DOGFIGHT_STEP_FIRE, 4));
        c.throttle = 0;
        float progress = 0;
        dogfight_step_shown(nullptr, &progress, nullptr, nullptr);
        CHECK(progress == 0);
        c.fire = true;
        CHECK(until(DOGFIGHT_STEP_HEAT, 15));
        c.fire = false;
        // (the heat shown, standing still: accept goes on)
        for (int i = 0; i < 30; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_focus() == DOGFIGHT_STEP_HEAT && dogfight_heat() > 0);
        read();
        CHECK(until(DOGFIGHT_STEP_LOCK, 2));
        for (int i = 0; i < 60; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == DOGFIGHT_STEP_LOCK && dogfight_left(true) == 2);
        c.lock = true;
        CHECK(until(DOGFIGHT_STEP_SWITCH, 3));
        CHECK(dogfight_locked());
        const float sz = dogfight_scene()->cam_pos[2];
        for (int i = 0; i < 120; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == DOGFIGHT_STEP_SWITCH);   // (still held: the same one)
        CHECK(dogfight_focus() == DOGFIGHT_STEP_SWITCH && dogfight_scene()->cam_pos[2] == sz);   // (paused: nothing moves)
        c.lock = false;
        dogfight_step(1.0f / 60);
        c.lock = true;   // pressed again: the other one (still a moment, then on)
        CHECK(until(DOGFIGHT_STEP_CHASE, 4));
        c.lock = false;
        CHECK(dogfight_locked() && dogfight_left(true) == 2);
        // CHASE stands still too, until X once more: the lock back on the first, and on
        for (int i = 0; i < 120; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_focus() == DOGFIGHT_STEP_CHASE);
        c.accept = true;   // (accept does nothing here)
        for (int i = 0; i < 10; i++) dogfight_step(1.0f / 60);
        c.accept = false;
        CHECK(dogfight_focus() == DOGFIGHT_STEP_CHASE);
        c.lock = true;
        dogfight_step(1.0f / 60);
        c.lock = false;
        dogfight_step(1.0f / 60);
        CHECK(dogfight_focus() == -1 && dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == DOGFIGHT_STEP_CHASE && dogfight_locked());
        {
            static uint32_t front[496 * 384];
            for (int pad = 0; pad < 3; pad++) {
                c.pad = pad >= 1, c.playstation = pad == 2;
                std::fill(front, front + 496 * 384, 0u);
                dogfight_draw_hud(front, 496, 384);
                int lit = 0;
                for (uint32_t p : front) lit += p != 0;
                CHECK(lit > 1500);
            }
            c.pad = c.playstation = false;
        }
        // The pause menu's REPEAT TUTORIAL: back to its first step, out of the black
        dogfight_repeat_tutorial();
        dogfight_step(1.0f / 60);
        CHECK(dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == DOGFIGHT_STEP_WELCOME && dogfight_dark() == 1 && dogfight_left(true) == 0);
        dogfight_set_tutorial(false);
        dogfight_set_ai(false);
        dogfight_reset();
    }
    // The mode's menu: on the black after the title, the flight standing
    // still; down to CONTROLS (asks for the settings, the menu stays), to
    // RECORDS and in, back, MAIN MENU asks for the game's menu, START GAME
    // the battle (its black lifting, the squadron's number told once)
    {
        dogfight_set_ai(true);
        dogfight_set_menu(true);
        DogfightControls& c = g_dogfight_controls;
        c.pitch = c.yaw = c.roll = c.throttle = 0;
        c.nav_x = c.nav_y = 0;
        c.fire = c.lock = false;
        c.accept = true;   // (held from the menu's press)
        dogfight_reset();
        int seen = 0;
        for (int i = 0; i < 60 * 5; i++) dogfight_step(1.0f / 60), seen += dogfight_dark() < 1;
        int choice = -1;
        CHECK(seen == 0 && dogfight_screen(&choice, nullptr, nullptr, nullptr) == 1 && choice == 0 && dogfight_told(false) < 0);
        const float z = dogfight_scene()->cam_pos[2];
        auto push = [&](float x, float y) {
            c.nav_x = x, c.nav_y = y;
            dogfight_step(1.0f / 60);
            dogfight_step(1.0f / 60);
            c.nav_x = c.nav_y = 0;
            dogfight_step(1.0f / 60);
        };
        auto press = [&]() {
            c.accept = false;
            for (int i = 0; i < 30; i++) dogfight_step(1.0f / 60);   // (a screen just opened takes no press for a moment)
            c.accept = true;
            dogfight_step(1.0f / 60);
            dogfight_step(1.0f / 60);
            c.accept = false;
            dogfight_step(1.0f / 60);
        };
        auto back = [&]() {   // (B)
            for (int i = 0; i < 30; i++) dogfight_step(1.0f / 60);
            c.back = true;
            dogfight_step(1.0f / 60);
            dogfight_step(1.0f / 60);
            c.back = false;
            dogfight_step(1.0f / 60);
        };
        push(0, 1);
        CHECK(dogfight_screen(&choice, nullptr, nullptr, nullptr) == 1 && choice == 1);
        CHECK(!dogfight_take_controls());
        press();
        CHECK(dogfight_take_controls() && !dogfight_take_controls() && dogfight_screen(&choice, nullptr, nullptr, nullptr) == 1 && choice == 1);
        push(0, 1);
        CHECK(dogfight_screen(&choice, nullptr, nullptr, nullptr) == 1 && choice == 2);
        press();
        CHECK(dogfight_screen(nullptr, nullptr, nullptr, nullptr) == 3);
        {
            static uint32_t front[496 * 384];
            dogfight_draw_hud(front, 496, 384);
            int lit = 0;
            for (uint32_t p : front) lit += (p & 0xFFFFFF) != 0;
            CHECK(lit > 1000);
        }
        press();   // (A: not out of the records; B is)
        CHECK(dogfight_screen(nullptr, nullptr, nullptr, nullptr) == 3);
        back();
        CHECK(dogfight_screen(&choice, nullptr, nullptr, nullptr) == 1 && choice == 0);
        push(0, -1);
        CHECK(dogfight_screen(&choice, nullptr, nullptr, nullptr) == 1 && choice == 3);
        CHECK(!dogfight_take_menu());
        press();
        CHECK(dogfight_take_menu() && !dogfight_take_menu());
        push(0, 1);   // (round to START GAME)
        CHECK(dogfight_scene()->cam_pos[2] == z && dogfight_dark() == 1);   // (nothing moved meanwhile)
        int tells = 0;
        float was = -1;
        press();
        CHECK(dogfight_screen(nullptr, nullptr, nullptr, nullptr) == 0);
        for (int i = 0; i < 60 * 4; i++) {
            dogfight_step(1.0f / 60);
            const float told = dogfight_told(false);
            if (told >= 0 && (was < 0 || told < was)) tells++;
            was = told;
        }
        CHECK(dogfight_dark() == 0 && tells == 1 && dogfight_round() == 1);
        // With the tutorial's question: START GAME asks it first (NO: the battle)
        dogfight_set_tutorial(true);
        c.accept = true;
        dogfight_reset();
        for (int i = 0; i < 60 * 5; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_screen(nullptr, nullptr, nullptr, nullptr) == 1 && dogfight_ask() == -1);
        press();
        CHECK(dogfight_screen(nullptr, nullptr, nullptr, nullptr) == 0 && dogfight_ask() == 0 && dogfight_dark() == 1);
        back();   // (B: back to the menu, START GAME chosen; asked again)
        CHECK(dogfight_screen(&choice, nullptr, nullptr, nullptr) == 1 && choice == 0 && dogfight_ask() == -1);
        press();
        CHECK(dogfight_ask() == 0);
        for (int i = 0; i < 30; i++) dogfight_step(1.0f / 60);   // (a question just asked takes nothing for a moment)
        push(1, 0);
        CHECK(dogfight_ask() == 1);
        press();
        CHECK(dogfight_ask() == -1 && dogfight_step_shown(nullptr, nullptr, nullptr, nullptr) == -1);
        for (int i = 0; i < 60 * 2; i++) dogfight_step(1.0f / 60);
        CHECK(dogfight_dark() == 0 && dogfight_told(false) >= 0);
        dogfight_set_tutorial(false);
        // Shot down: after the ship's own blasts, nothing of the battle heard (and the music held)
        {
            bool hushed = false, heard_after = false;
            for (int i = 0; i < 60 * 300 && dogfight_result() != DOGFIGHT_DEFEAT; i++) dogfight_step(1.0f / 60), dogfight_take_sounds();
            CHECK(dogfight_result() == DOGFIGHT_DEFEAT && !dogfight_hush());
            for (int i = 0; i < 60 * 5; i++) {
                dogfight_step(1.0f / 60);
                const int sounds = dogfight_take_sounds();
                hushed |= dogfight_hush();
                heard_after |= dogfight_hush() && sounds != 0;
            }
            CHECK(hushed && !heard_after);
            // (and so on its screens, the initials, the records, the menu: the music back only with the next run)
            for (int i = 0; i < 60 * 20 && !dogfight_screen(nullptr, nullptr, nullptr, nullptr); i++) dogfight_step(1.0f / 60);
            bool quiet = true;
            int screens = 0;
            for (int k = 0; k < 8 && dogfight_screen(nullptr, nullptr, nullptr, nullptr); k++) {
                quiet &= dogfight_hush() && dogfight_song() == 0, screens++;
                if (dogfight_screen(nullptr, nullptr, nullptr, nullptr) == 3) back(); else press();
            }
            CHECK(screens > 0 && quiet && !dogfight_screen(nullptr, nullptr, nullptr, nullptr) && !dogfight_hush());
        }
        dogfight_set_menu(false);
        dogfight_set_ai(false);
        dogfight_reset();
    }
    // The HUD: something drawn bottom left, the sight in the middle, nothing elsewhere, all of it opaque
    {
        const int w = 496, h = 384;
        static uint32_t front[w * h];
        fly(0, 0, 0, 1, 10);
        dogfight_draw_hud(front, w, h);
        int lit = 0, outside = 0, soft = 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint32_t p = front[y * w + x];
                if (!p) continue;
                lit++;
                bool sight = std::abs(x - w / 2) <= 11 && std::abs(y - h / 2) <= 11;
                if ((x > 200 || y < h - 72) && !(x > w - 200 && y < 60) && !sight) outside++;   // (bottom left; the score top right)
                if ((p >> 24) != 0xFF) soft++;
            }
        CHECK(lit > 400 && outside == 0 && soft == 0);
    }
    if (!g_failed) printf("dogfight: ok\n");
    return g_failed ? 1 : 0;
}
