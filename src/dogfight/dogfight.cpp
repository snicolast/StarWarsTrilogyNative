#include "dogfight.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

std::atomic<int> g_dogfight{0};
DogfightControls g_dogfight_controls;

namespace {

// World axes: x right, y down, z forward (the models': x left, y up, z forward)
struct Vec {
    float x = 0, y = 0, z = 0;
};
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec unit(Vec a) {
    float l = std::sqrt(dot(a, a));
    return l > 0 ? a * (1 / l) : Vec{0, 0, 1};
}

// An orientation: where the right, down and forward of a ship point
struct Frame {
    Vec right{1, 0, 0}, down{0, 1, 0}, fwd{0, 0, 1};
    // Turned about its own axes (radians): pitch up, yaw right, roll right
    void turn(float pitch, float yaw, float roll) {
        Vec f = fwd + down * -pitch + right * yaw;     // small angles: a step a frame
        Vec r = right + down * roll + fwd * -yaw;
        fwd = unit(f);
        down = unit(cross(fwd, r));
        right = cross(down, fwd);
    }
};
Frame facing(float yaw, float pitch, float roll) {   // radians, from the world's axes
    Frame f;
    const int steps = 64;   // (turn() is for small angles)
    for (int i = 0; i < steps; i++) f.turn(0, yaw / steps, 0);
    for (int i = 0; i < steps; i++) f.turn(pitch / steps, 0, 0);
    for (int i = 0; i < steps; i++) f.turn(0, 0, roll / steps);
    return f;
}

// The game's models (VROM addresses, out/model_catalog.txt; seen with
// --view-model). An X-wing is three models on one origin
struct Shape {
    uint32_t models[4];
    int count;
    float radius;   // the model's (out/model_catalog.txt)
    int hits;       // whether the other side's hits bring it down (0: it only sparks); the player's own shots only spark on friends
};
const Shape XWING{{0xEE9EB4, 0xEEC840, 0xEE1A15}, 3, 7.2f, 5};
const Shape YWING{{0xEEF1E4}, 1, 9.0f, 7};
const Shape TIE{{0xEDB841}, 1, 5.2f, 2};
const Shape TIE_ADVANCED{{0xEBA43F}, 1, 4.7f, 3};
const Shape FALCON{{0xF0B18D}, 1, 16.1f, 0};
const Shape DESTROYER{{0xE17F78}, 1, 823.0f, 0};
// The glow of an X-wing's engine and of a capital ship's (a model each, drawn behind every engine)
constexpr uint32_t XWING_GLOW = 0xEE5CCE, DESTROYER_GLOW = 0xF05EA2;

struct Ship {
    const Shape* shape;
    Vec pos;
    Frame at;
    uint32_t id = 0;   // its own for the whole flight (the renderer follows it from frame to frame)
    float speed = 0;   // units a second (the enemy fighters fly; the rest stand still for now)
    // An enemy fighter's pilot
    struct Pilot {
        enum Mode { CHASE, BREAK, EVADE, OVERSHOOT } mode = CHASE;   // (OVERSHOOT: shaken off, it flies straight on)
        float timer = 0;      // seconds left of a break or an evasion
        Vec way{0, 0, 1};     // where it flies meanwhile
        float jink = 0;       // evading: seconds until it changes its way
        float dread = 0;      // seconds the player has been on its tail
        float aimed = 0;      // seconds it has had the player in its sights
        float reload = 0, pause = 0;   // seconds until its next shot, and until its next burst
        int burst = 0;        // shots left of this one
        float skill = 0.5f;   // 0 a novice, 1 an ace: how soon it reacts, how tight it turns and shoots
        bool engaged = false; // one of the few that attack at a time
        bool passer = false;  // of those, the one that makes passes (the other goes for the tail)
        float fooled = 0;     // seconds until a hard turn of the player's can shake it off again
        uint32_t prey = 0;    // the ship it goes for (0: the player, for an enemy; none, for a friend)
        float bored = 0;      // seconds until it thinks again about which
        bool chased = false;  // someone has it in their sights
        float harried = 0;    // ... and for how long
    } ai;
    // A fighter's shield, as the player's: 1 whole, a hit takes HIT of it, and
    // it comes back when nothing has hit for a while
    float shield = 1, unhurt = 99;
    // A friend in formation: the player's axes as it has followed them, late
    // by a moment of its own (not all of them turning at once, as one)
    Frame follow = {};
    bool following = false;
};

bool foe(const Ship& ship) { return ship.shape == &TIE || ship.shape == &TIE_ADVANCED; }
bool friendly(const Ship& ship) { return ship.shape == &XWING || ship.shape == &YWING || ship.shape == &FALCON; }

// A cannon bolt: a short streak flying straight
struct Bolt {
    Vec pos, vel;
    float life = 0;   // seconds left
    float flown = 0;  // how far it has come from the cannon (its tail is no longer than that)
    uint32_t id = 0;
    bool foe = false;   // an enemy's: green, and it is the player it can hit
    uint32_t owner = 0; // ... and whose
};
// An explosion: where, how big, and how far along it is (the renderer's
// fireball takes the frames of the game's sprite: 2 to 46)
struct Blast {
    Vec pos;
    float radius = 1;
    float frame = 2;
    uint32_t id = 0;
    bool riding = false;   // it goes with the player's ship, `ride` from it (right, down, ahead)
    Vec ride;
};

struct Sim {
    Vec pos;
    Frame at;
    float speed = 60, throttle = 0.4f;
    std::vector<Ship> ships;
    std::vector<Bolt> bolts;
    std::vector<Blast> blasts;
    uint32_t next_id = 1;
    float reload = 0;   // seconds until the next bolt
    int cannon = 0;     // the one to fire next, of four
    float heat = 0;     // the cannons' (dogfight_heat)
    bool hot = false;   // overheated: no shot until the heat is all gone
    float rest = 0;     // seconds until the heat starts going down (since the last shot)
    int kills = 0;
    int sounds = 0;        // DOGFIGHT_SOUND_* since they were last taken
    float shield = 1;      // the player's, 0..1; it comes back slowly when nothing has hit for a while
    float unhurt = 99;     // seconds since the last hit
    bool warning = false;  // an enemy has the player in its sights
    uint32_t threat = 0;   // the enemy to worry about: aiming, firing, or the last to hit (0: none)
    float threat_hold = 0; // seconds since it last was a danger
    uint32_t hitter = 0;   // whose bolt hit last, and when
    double hit_time = -99;
    float hard = 0;        // seconds the player has been turning hard
    float push = 0;        // how hard the engines push, -1..1 (dogfight_push), and the same followed slowly (the view widens with it)
    float surge = 0;
    float charge = 1;      // what is left for the braking turn, 0..1
    bool drifting = false, spent = false;
    float drifted = 0;     // seconds this braking turn has lasted
    float kick = 0;        // seconds left of the push out of one
    // The friends' voices: what is about to be said and in how long (a line
    // follows what it is about by a moment), what was said last and for how
    // long the screen still shows it, and the rests between lines
    int say = 0;
    float say_in = 0, message_left = 0, voice_rest = 0, help_rest = 10;
    int message = 0;
    double last_kill = -99;
    bool shaken = false;   // this hard turn has had its try at shaking them off
    float rested = 9;      // seconds since it was last used (the charge comes back after a moment)
    bool view_was = false;
    bool fire_hold = false;   // (fire held through a question or a still card: not a shot until let go)
    // The help with the aim: the enemy the cannons would be turned on now
    // (0: none near enough the nose), where a bolt would meet it, and how far
    // off the nose that is (radians)
    uint32_t aim = 0;
    Vec aim_at;
    float aim_off = 9;
    // Where the round is: the squadron's number is told (MUSTER), then after a
    // wait the enemy is detected and its number told (DETECTED), a count down
    // (COUNT), the fight (FIGHT), a moment for the round won (CLEAR) and the
    // new X-wings coming up from behind for the next (REINFORCE, and MUSTER again)
    // (TITLE: the mode's opening, the view black under its name, before the first round;
    // ASK: on the black after the name, PLAY THE TUTORIAL?, the flight standing still;
    // TRAIN: the tutorial, a flight of its own, step by step: train())
    // MENU: the mode's own, on the black, after the title (and the question)
    // and after each run: START GAME / CONTROLS / RECORDS / MAIN MENU; NAME: a run good
    // for the records, its initials chosen; BOARD: the records (menu_screen())
    enum Stage { TITLE, MUSTER, DETECTED, COUNT, FIGHT, CLEAR, REINFORCE, ASK, TRAIN, MENU, NAME, BOARD } stage = FIGHT;
    bool begun = false;          // the battle chosen in the menu (or after the tutorial): the title's end leads into it
    int menu_choice = 0;         // (MENU: the entry chosen)
    bool after_run = false;      // (MENU: a run just over: PLAY AGAIN)
    bool quiet = false;          // (a run over: no music on its screens until the next starts)
    bool back_was = true;        // (back held: a press is the next one down)
    char initials[3] = {'A', 'A', 'A'};
    int initial_at = 0, place = -1;   // (NAME: the letter being chosen; NAME, BOARD: the run's row, -1 none)
    bool over_armed = false;     // (the run's result on the view: accept let go since, so a press can skip it)
    bool ask = false;            // this flight asks PLAY THE TUTORIAL? after its title
    bool train_now = false;      // ... or goes straight into it (the menu's TUTORIAL)
    // The question: YES (0) or NO (1), the row (0 the two, 1 DON'T ASK AGAIN),
    // that box, and the controls as they were (a press is taken once; the one
    // that started the mode is not one: `armed` once accept was let go)
    int ask_choice = 0, ask_row = 0;
    bool ask_never = false, armed = false, accept_was = true;
    float nav_was[2] = {0, 0};
    // The tutorial: its step (TRAIN_*), the seconds in it, what the step asks
    // for so far (seconds held, or a count), the seconds since it was done
    // (-1: not yet; the next step after a moment), the shots fired before it,
    // the seconds of the black coming in and going out (train_out -1: not
    // going), and of SHOT DOWN, TRY AGAIN on the view. `safe`: nothing hurts the player
    int step = -1;
    float step_time = 0, step_acc = 0, step_done = -1;
    uint32_t step_target = 0;   // (SWITCH: the one locked when it began)
    bool read_armed = false;    // (a part of the screen shown, paused: accept let go since)
    bool briefed = false;       // (CHASE: its words read, accept pressed: the fight goes on)
    int shots_at = 0;
    float fade = 0, train_out = -1, retry = 0;
    bool safe = false;
    // The braking turn's hint: how long an enemy has sat on the player's tail,
    // the seconds the hint has left on the view, and since it was last shown
    float tail = 0, tail_hint = 0, tail_rest = 99;
    float stage_time = 0, wait = 0;   // seconds in this stage, and how long the muster lasts
    double told[2] = {0, 0};          // when each side's number was last told (-1: not shown)
    int before = 0;                   // the friends there were while the new ones are still on their way
    float fought = 0;                 // seconds this round's fight has lasted
    float crashed = 9;                // seconds since the player's ship last struck a capital ship
    // The run's score: points for each kill, times the streak's multiplier
    // (one more for each kill, up to MULT_MAX; back to one when the player
    // is hit), and a bonus for each round won. The last points gained and
    // when, and the round's bonus (BONUS_* lines) and when it was given
    int score = 0, mult = 1, shots = 0, hits = 0;
    int gained = 0;
    double gained_at = -99;
    int bonus[5] = {};
    double bonus_at = -99;
    bool score_kept = false;   // the run's score has been set against the best
    double hurt = -99;     // when the player was last hit
    // Last man standing: how many fighters there were at the start (the
    // player among them), how the match went (0: still on; DOGFIGHT_VICTORY,
    // DOGFIGHT_DEFEAT) and the seconds left until the next begins, how long
    // it took, and how much of the shields' return is left (it wanes as ships fall)
    int total = 0, over = 0;
    int side[2] = {0, 0};   // fighters at the start: friends (the player among them), foes
    int bursts = 0;   // the explosions of the player's own ship so far
    // The fighters left on each side (friends, the player among them; foes) and when one of each last fell
    int left[2] = {-1, -1};
    double fell[2] = {-99, -99};
    float over_left = 0, took = 0, regen = 1;
    uint32_t target = 0;   // the id of the ship the target lock holds (0: none)
    bool lock_was = false;
    double time = 0;
    // The cockpit round the pilot: it leads the turns a little and is left
    // behind by a push of the engines, then settles (dogfight_cockpit_add's
    // sway: a turn and a shift in the view's axes)
    float sway[6] = {};
};
Sim g_sim;
std::atomic<float> g_shown_speed{0}, g_shown_throttle{0}, g_shown_nearest{0};
std::atomic<int> g_shown_ships{0}, g_shown_kills{0}, g_shown_round{1};
std::atomic<int> g_shown_message{0};
std::atomic<bool> g_shown_locked{false}, g_shown_warning{false};
std::atomic<int> g_shown_result{0}, g_shown_friends{0}, g_shown_foes{0}, g_shown_side[2];
std::atomic<float> g_shown_target_shield{-1}, g_shown_took{0}, g_shown_flash{0}, g_shown_dark{0}, g_shown_told[2], g_shown_count{-1};
std::atomic<int> g_shown_banner{0};
std::atomic<float> g_shown_title{0};
std::atomic<int> g_shown_score{0}, g_shown_mult{1}, g_shown_gained{0}, g_shown_bonus[5], g_shown_new_best{0};
std::atomic<float> g_shown_gained_age{-1}, g_shown_bonus_age{-1};
std::atomic<int> g_best{-1};   // the best run's score (save/dogfight.ini; -1: not read yet)
// The records: the five best runs, with the pilots' initials, arcade style
// (record=SCORE ABC in the same file; the last initials typed come first next time)
constexpr int RECORDS = DOGFIGHT_RECORDS;
struct Record { int score = 0; char name[4] = "---"; };
Record g_records[RECORDS];
char g_last_initials[4] = "AAA";
std::atomic<int> g_shown_rec_score[RECORDS], g_shown_rec_name[RECORDS];
std::atomic<int> g_shown_screen{0}, g_shown_menu{0}, g_shown_name{0}, g_shown_place{-1};
std::atomic<bool> g_shown_hush{false};   // (dogfight_hush)
std::atomic<int> g_shown_song{0};           // (dogfight_song)
std::atomic<float> g_shown_music{1.0f};     // (dogfight_music_level)
std::atomic<bool> g_to_menu{false};   // MAIN MENU chosen (dogfight_take_menu)
std::atomic<bool> g_to_controls{false};   // CONTROLS chosen (dogfight_take_controls)
bool g_menu_on = true;   // (dogfight_set_menu: the tests' runs go from the title straight into the battle)
void publish_records() {
    for (int k = 0; k < RECORDS; k++) {
        const Record& r = g_records[k];
        g_shown_rec_score[k] = r.score;
        g_shown_rec_name[k] = uint8_t(r.name[0]) | uint8_t(r.name[1]) << 8 | uint8_t(r.name[2]) << 16;
    }
}
constexpr const char* BEST_FILE = "save/dogfight.ini";
// The tutorial: asked for on entering the mode unless DON'T ASK AGAIN was
// ticked (tutorial_ask=0 in the same file); the menu's TUTORIAL goes
// straight into it (g_tutorial_next 1); -1 never asked (the tests)
bool g_tutorial_ask = true;
int g_tutorial_next = 0;
bool g_test_cockpit = false;   // (dogfight_test_cockpit)
std::atomic<bool> g_tutorial_again{false};   // the pause menu's REPEAT TUTORIAL (step() takes it)
bool g_turn_learned = false;   // the player has made a braking turn (this session): its hint is no longer shown
std::atomic<float> g_shown_tail_hint{0};
// What the screen shows of them: the question (-1 none; else the choice, the
// row and the box as bits 0, 1, 2), the step (-1 none), how far into it,
// how much of what it asks is done (-1 nothing to fill), the seconds since
// it was done (-1 not yet), and SHOT DOWN, TRY AGAIN's seconds left
std::atomic<int> g_shown_ask{-1}, g_shown_step{-1}, g_shown_focus{-1};
std::atomic<int> g_shown_area[4] = {0, 0, -1, -1};   // (where the cockpit's part is on the HUD; x1 < x0: none)
std::atomic<float> g_shown_step_time{0}, g_shown_step_progress{-1}, g_shown_step_done{-1}, g_shown_retry{0};
void load_best() {
    if (g_best >= 0) return;
    int best = 0, ask = 1, n = 0;
    if (FILE* f = fopen(BEST_FILE, "r")) {
        char line[128], name[8];
        int score = 0;
        while (fgets(line, sizeof(line), f)) {
            sscanf(line, "squadron_battle_best=%d", &best), sscanf(line, "tutorial_ask=%d", &ask);
            if (sscanf(line, "initials=%3s", name) == 1 && strlen(name) == 3) memcpy(g_last_initials, name, 4);
            if (n < RECORDS && sscanf(line, "record=%d %3s", &score, name) == 2 && strlen(name) == 3) {
                g_records[n].score = std::max(0, score);
                memcpy(g_records[n].name, name, 4);
                n++;
            }
        }
        fclose(f);
    }
    std::sort(g_records, g_records + RECORDS, [](const Record& a, const Record& b) { return a.score > b.score; });
    // (a best from before the records: its row kept, no initials)
    if (best > g_records[RECORDS - 1].score && n == 0) g_records[0].score = best, memcpy(g_records[0].name, "???", 4);
    g_best = std::max(0, g_records[0].score);
    g_tutorial_ask = ask != 0;
    publish_records();
}
void save_ini() {
    if (FILE* f = fopen(BEST_FILE, "w")) {
        fprintf(f, "squadron_battle_best=%d\n", std::max(0, g_best.load()));
        if (!g_tutorial_ask) fprintf(f, "tutorial_ask=0\n");
        fprintf(f, "initials=%s\n", g_last_initials);
        for (const Record& r : g_records)
            if (r.score > 0) fprintf(f, "record=%d %s\n", r.score, r.name);
        fclose(f);
    }
}
bool g_title = false;   // the next flight opens with the mode's title (dogfight_reset)
// The opening: TITLE seconds, the view black until TITLE_FADE before their end
constexpr float TITLE = 4.5f, TITLE_FADE = 1.5f;
std::atomic<float> g_shown_shield{1}, g_shown_push{0}, g_shown_charge{1}, g_shown_heat{0};
std::atomic<bool> g_shown_hot{false}, g_shown_drifting{false};
uint32_t g_first_seed = 0x5EED1234;
bool g_ghost = false;   // (a harness's: the player cannot be hit, to see how the two sides fare by themselves)
bool g_ai = true;   // for the HUD, drawn on another thread

// Speeds in the game's units (an X-wing is about 11 long: metres, roughly) per second
constexpr float SPEED_MIN = 20, SPEED_MAX = 160;
constexpr float TURN_RATE = 1.1f, ROLL_RATE = 2.2f;   // radians per second at the stick's end
// The cannons: one of the four every RELOAD seconds, in turn, their bolts
// meeting CONVERGE ahead of the nose
constexpr float BOLT_SPEED = 1400, BOLT_LIFE = 0.85f, BOLT_LENGTH = 42, RELOAD = 0.11f, CONVERGE = 450;
// The heat: held down, the cannons overheat in about three seconds (27 shots);
// let go, it goes down a quarter of a second later, all of it in 2.2 s;
// overheated, 2.5 s without a shot
constexpr float HEAT_SHOT = 1.0f / 27, HEAT_REST = 0.25f, HEAT_COOL = 0.45f, HEAT_LOCK = 2.5f;
// The enemy fighters: a little nimbler than the X-wing at its best, never
// faster; their bolts slower than the player's, so they can be dodged. Only
// ATTACKERS go for the player at a time; the rest circle and wait
constexpr float TIE_MIN = 50, TIE_MAX = 150, TIE_TURN = 1.25f, TIE_BOLT = 900, TIE_RELOAD = 0.16f;
constexpr int ATTACKERS = 2;
constexpr float FIGHTER_BALL = 9.5f;
constexpr float KILL_BLAST = 23.35f;
// Last man standing: a few X-wings (the player one of them) against more TIE
// fighters, how many of each drawn anew for every match (reset()), all
// with the same shield: a hit's worth of it (four bring a ship down), a
// second's worth coming back after that long unhurt, while most still fly
// Before a round's fight every fighter flies at INTRO_SPEED, no one firing:
// the enemy is DETECTED seconds on the screen (its number told TOLD into
// them), then COUNTDOWN seconds are counted down. A round won is CLEAR
// seconds on the screen before the new X-wings set out
constexpr float INTRO_SPEED = 100, DETECTED = 3.6f, TOLD = 1.6f, COUNTDOWN = 3, CLEAR = 6.0f;
constexpr float MUSIC_FADE = 2.5f;   // (the round's music fading out at the end of CLEAR)
// The score: a TIE fighter's worth, an ace's, a friend saved (times the
// multiplier, up to MULT_MAX), and a round's bonus, each times the round:
// seconds under PAR, wingmen left, the shield's pips left, the accuracy (%)
constexpr int POINTS_TIE = 100, POINTS_ACE = 300, POINTS_SAVE = 250, MULT_MAX = 5;
constexpr float PAR = 150;
constexpr int BONUS_SECOND = 10, BONUS_WINGMAN = 200, BONUS_PIP = 150, BONUS_PERCENT = 10, BONUS_VICTORY = 5000;
// The rank a run's score earns (DOGFIGHT_RANKS): at least each of these
constexpr int RANK_FROM[4] = {0, 8000, 20000, 32000};   // (a scripted ace wins with 16000 to 25000)
// The help with the aim (it is an arcade game): with an enemy's meeting point
// within AIM_CONE of the nose and AIM_RANGE away, the bolts go to it and not
// dead ahead; and within AIM_SLOW the stick turns the ship more slowly, down
// to AIM_SLOWEST of its rate on the point itself, so the nose settles on it
constexpr float AIM_CONE = 0.07f, AIM_SLOW = 0.14f, AIM_SLOWEST = 0.6f, AIM_RANGE = 1000;
// The rounds get harder (g_round, 1 the first): less of the help with the
// aim (aim_help(): all of it, three quarters, two fifths), one more enemy on
// the player at a time in the last, and enemies that get out of the player's
// sights sooner
int g_round = 1;
float aim_help() {
    if (g_sim.stage == Sim::TRAIN && g_sim.step == DOGFIGHT_STEP_DUEL) return 0.6f;   // (the tutorial's last TIE: no gift)
    return g_round <= 1 ? 1.0f : g_round == 2 ? 0.75f : 0.4f;
}
constexpr float DEFEAT_TIME = 7;   // seconds from the player's fall to what comes next (the initials, the menu)
constexpr float VICTORY_TIME = 10;   // ... and from the last round won
// ... and less from WANE_FROM seconds into the match, none WANE_FOR later: no match goes on for ever
// (WANE_FROM and five seconds more a fighter there was at the start)
constexpr float WANE_FROM = 40, WANE_FOR = 90;
constexpr float HIT = 0.25f, SHIELD_BACK = 0.125f, SHIELD_WAIT = 4;

uint32_t g_seed = 0x5EED1234;
float rnd(float lo, float hi) {
    g_seed = g_seed * 1664525u + 1013904223u;
    return lo + (hi - lo) * float(g_seed >> 8) / float(1 << 24);
}

// A run is ROUNDS rounds one after another with no break between them, each
// with more fighters and better enemy pilots than the one before, the last a
// battle: the friends left fly on, new ones join them from behind, and the
// next enemy comes. A lost round sends the run back to the first
constexpr int ROUNDS = 3;

// How many X-wings a round begins with (the player one of them), and how many
// more the enemy has: drawn anew every time, the enemy always the more
int friends_for(int round) { return round <= 1 ? 3 + int(rnd(0, 1.99f)) : round == 2 ? 4 + int(rnd(0, 2.99f)) : 9 + int(rnd(0, 2.99f)); }
int more_for(int round) { return round <= 1 ? 1 + int(rnd(0, 1.99f)) : round == 2 ? 2 : 2 + int(rnd(0, 1.99f)); }
int friends_left(const Sim& s) {
    int n = s.over == DOGFIGHT_DEFEAT ? 0 : 1;
    for (const Ship& ship : s.ships) n += ship.shape == &XWING;
    return n;
}

// The round's enemy comes: more TIE fighters than there are X-wings, `far`
// ahead of the player and facing it. Their pilots get better with the
// rounds, and from the second a few aces in bent-winged TIEs lead them
void enemy_arrives(Sim& s, float far) {
    const int round = std::clamp(g_round, 1, ROUNDS);
    const int foes = friends_left(s) + more_for(round);
    const float worst = 0.2f + 0.07f * float(round), best = 0.6f + 0.08f * float(round);
    const int aces = round - 1;
    // In two groups (one when few), each from its own way round: one off to
    // a side ahead, the other from the other side or from behind; each comes
    // in across the player's path, not straight at the nose (no wall of
    // TIEs to hold the trigger at)
    const int groups = foes >= 3 ? 2 : 1;
    const float first_side = rnd(-1, 1) < 0 ? -1.0f : 1.0f;
    float bearing[2] = {first_side * rnd(0.45f, 1.2f), -first_side * rnd(1.4f, 2.7f)};
    float rise[2] = {rnd(-0.35f, 0.35f), rnd(-0.35f, 0.35f)};
    for (int i = 0; i < foes; i++) {
        const int g = groups == 2 ? i % 2 : 0;
        const float wide = 140.0f + 18.0f * float(foes / groups);
        // (where the group is: the bearing round the player's up, then raised a little)
        const Vec way = unit(s.at.fwd * std::cos(bearing[g]) + s.at.right * std::sin(bearing[g]) + s.at.down * -std::sin(rise[g]));
        const Vec across = unit(cross(s.at.down, way)), up = unit(cross(way, across));
        Vec pos = s.pos + way * (far + rnd(-250, 250)) + across * rnd(-wide, wide) + up * rnd(-wide * 0.45f, wide * 0.45f);
        // (heading for a point beside the player, its group's own)
        const Vec aim = s.pos + across * ((g ? -1.0f : 1.0f) * 350.0f) + s.at.fwd * 300.0f;
        Frame at;
        at.fwd = unit(aim + pos * -1);
        at.down = unit(s.at.down + at.fwd * -dot(s.at.down, at.fwd));
        at.right = cross(at.down, at.fwd);
        const float roll = rnd(-0.4f, 0.4f);
        for (int k = 0; k < 16; k++) at.turn(0, 0, roll / 16);
        s.ships.push_back({i < aces ? &TIE_ADVANCED : &TIE, pos, at, s.next_id++, g_ai ? INTRO_SPEED : 0.0f, {}});
        s.ships.back().ai.skill = i < aces ? rnd(0.85f, 1.0f) : rnd(worst, best);
    }
    s.side[1] = foes;
}

// New X-wings come up from behind the player until there are `total` (the player among them)
void friends_arrive(Sim& s, int total) {
    for (int i = friends_left(s); i < total; i++) {
        Vec pos = s.pos + s.at.right * rnd(-160, 160) + s.at.down * rnd(-50, 50) + s.at.fwd * -rnd(900, 1300);
        s.ships.push_back({&XWING, pos, s.at, s.next_id++, 230.0f, {}});
        s.ships.back().ai.skill = rnd(0.35f, 0.8f);
    }
}

void reset() {
    g_sim = Sim{};
    Sim& s = g_sim;
    auto add = [&](const Shape& shape, Vec pos, Frame at) { s.ships.push_back({&shape, pos, at, s.next_id++, 0, {}}); };
    // Two capital ships ahead, one side on and one coming
    add(DESTROYER, {600, 250, 4200}, facing(1.9f, 0, 0.1f));
    add(DESTROYER, {-2200, -400, 6500}, facing(2.9f, 0.05f, 0));
    // The squadron beside the player
    static const float place[5][3] = {{-45, 6, 20}, {45, -4, 30}, {-90, 14, -25}, {90, -10, -15}, {0, 22, -60}};
    const int friends = friends_for(g_round);
    for (int i = 0; i < friends - 1; i++) {
        add(XWING, {place[i % 5][0] * float(1 + i / 5), place[i % 5][1], place[i % 5][2] - 60.0f * float(i / 5)}, Frame{});
        s.ships.back().ai.skill = rnd(0.35f, 0.8f);
        s.ships.back().speed = g_ai ? INTRO_SPEED : 0.0f;
    }
    s.side[0] = friends;
    if (g_ai) {
        // (its number is told at once; the enemy is yet to be detected)
        s.stage = g_title ? Sim::TITLE : Sim::MUSTER, s.wait = rnd(2.5f, 4.0f);
        s.train_now = g_title && g_tutorial_next > 0;
        s.ask = g_title && g_tutorial_next == 0 && g_tutorial_ask && !g_menu_on;   // (with the menu: asked on START GAME)
        if (g_tutorial_next > 0) g_tutorial_next = 0;
        s.told[1] = -1;
        if (g_title) s.told[0] = -1;
        g_title = false;
        s.speed = INTRO_SPEED, s.throttle = (INTRO_SPEED - SPEED_MIN) / (SPEED_MAX - SPEED_MIN);
    } else {
        // (a still scene, for the tests: both sides there from the start)
        enemy_arrives(s, 2600);
        s.total = s.side[0] + s.side[1];
    }
    g_shown_speed = s.speed, g_shown_throttle = s.throttle;
    g_shown_ships = int(s.ships.size()), g_shown_kills = 0;
    g_shown_round = std::clamp(g_round, 1, ROUNDS);
    g_shown_side[0] = friends, g_shown_side[1] = s.side[1], g_shown_friends = friends, g_shown_foes = s.side[1];
    g_shown_dark = s.stage == Sim::TITLE ? 1.0f : 0.0f, g_shown_title = 0.0f, g_shown_flash = 0.0f;
    g_shown_tail_hint = 0.0f;
    g_shown_ask = -1, g_shown_step = -1, g_shown_focus = -1, g_shown_step_progress = -1.0f, g_shown_step_done = -1.0f, g_shown_retry = 0.0f;
    g_shown_told[0] = s.told[0] < 0 ? -1.0f : 0.0f, g_shown_told[1] = g_ai ? -1.0f : 0.0f, g_shown_count = -1.0f, g_shown_banner = 0;
}


// A friend's line, said `delay` seconds from now (one at a time, with a rest between)
void say(Sim& s, int what, float delay) {
    if (s.say || s.voice_rest > 0) return;
    bool anyone = false;   // (with no friend left there is no one to say it)
    for (const Ship& ship : s.ships) anyone |= friendly(ship);
    if (!anyone) return;
    s.say = what, s.say_in = delay;
}

std::atomic<int> g_feel{0};   // (dogfight_take_feel)
void feel(int bits) { g_feel.fetch_or(bits); }

void blast(Sim& s, Vec pos, float radius) {
    {   // (a big one close by: felt)
        Vec d = pos + s.pos * -1;
        if (radius >= 5.0f && dot(d, d) < 160.0f * 160.0f) feel(DOGFIGHT_FEEL_NEAR);
    }
    if (s.blasts.size() >= 16) s.blasts.erase(s.blasts.begin());
    s.blasts.push_back({pos, radius, 2.0f, s.next_id++, false, {}});
}

// Whether the point p lies in the ship. Fighters: a ball a little bigger
// than the model (generous: they are small and far). The capital ship: a
// wedge about its length (a guess from its radius: bow ahead, stern behind,
// widest at the stern, flat)
bool inside(const Ship& ship, Vec p) {
    Vec d = p + ship.pos * -1;
    float r = ship.shape->radius;
    // (the same for every fighter, whatever its model's size: no side is the easier to hit)
    if (ship.shape != &DESTROYER) return dot(d, d) < FIGHTER_BALL * FIGHTER_BALL;
    float x = dot(d, ship.at.right), y = dot(d, ship.at.down), z = dot(d, ship.at.fwd);
    if (std::fabs(z) > r) return false;
    float wide = 0.58f * r * (r - z) / (2 * r);
    return std::fabs(x) < wide && y < 0.14f * r && y > -0.22f * r;   // (its bridge stands above the hull)
}

// The cannons fire while the button is held; the bolts fly, and what they
// meet sparks, or blows up when it has taken enough
void cannons(Sim& s, bool fire, float dt) {
    // Which enemy the aim is helped to: the locked one if it is near enough
    // the nose, else the nearest the nose
    s.aim = 0, s.aim_off = 9;
    for (const Ship& ship : s.ships) {
        if (!foe(ship)) continue;
        Vec d = ship.pos + s.pos * -1;
        float dist = std::sqrt(dot(d, d));
        if (dist > AIM_RANGE || dist < 1) continue;
        // (where a bolt fired now meets it: it flies on meanwhile)
        Vec meet = ship.pos + ship.at.fwd * (ship.speed * dist / (BOLT_SPEED + s.speed));
        float off = std::acos(std::clamp(dot(unit(meet + s.pos * -1), s.at.fwd), -1.0f, 1.0f));
        if (off > AIM_SLOW) continue;
        const bool locked = ship.id == s.target;
        if (locked ? off < AIM_SLOW : off < s.aim_off && !(s.aim && s.aim == s.target)) s.aim = ship.id, s.aim_at = meet, s.aim_off = off;
    }
    s.reload = std::max(0.0f, s.reload - dt);
    s.rest = std::max(0.0f, s.rest - dt);
    if (s.hot) {   // overheated: it all goes, then they fire again
        if ((s.heat -= dt / HEAT_LOCK) <= 0) s.heat = 0, s.hot = false;
    } else if (s.rest <= 0) {
        s.heat = std::max(0.0f, s.heat - HEAT_COOL * dt);
    }
    if (fire && s.reload <= 0 && !s.hot) {
        s.reload = RELOAD;
        s.rest = HEAT_REST;
        if ((s.heat += HEAT_SHOT) >= 1.0f) s.heat = 1, s.hot = true, feel(DOGFIGHT_FEEL_HOT);
        feel(DOGFIGHT_FEEL_SHOT);
        s.sounds |= DOGFIGHT_SOUND_LASER;
        s.shots++;
        // The four wing tips: right and left, up and down, in turn
        static const float tip[4][2] = {{5.4f, -1.9f}, {-5.4f, 1.9f}, {-5.4f, -1.9f}, {5.4f, 1.9f}};
        Vec from = s.pos + s.at.right * tip[s.cannon][0] + s.at.down * tip[s.cannon][1] + s.at.fwd * 4.0f;
        Vec dir = unit(s.pos + s.at.fwd * CONVERGE + from * -1);
        if (s.aim && s.aim_off < AIM_CONE * aim_help()) dir = unit(s.aim_at + from * -1);
        s.cannon = (s.cannon + 1) & 3;
        s.bolts.push_back({from, dir * BOLT_SPEED + s.at.fwd * s.speed, BOLT_LIFE, 0, s.next_id++, false, 0});
    }
    for (Bolt& b : s.bolts) {
        Vec move = b.vel * dt;
        b.life -= dt;
        // Along its path in steps shorter than a fighter
        float len = std::sqrt(dot(move, move));
        int steps = std::max(1, int(len / 4.0f) + 1);
        for (int i = 1; i <= steps && b.life > 0; i++) {
            Vec p = b.pos + move * (float(i) / float(steps));
            if (b.foe) {   // an enemy's: the player's ship, a ball about it, or a friend
                Vec d = p + s.pos * -1;
                if (!s.over && !g_ghost && !s.safe && dot(d, d) <= 5.0f * 5.0f) {
                    b.life = 0;
                    s.shield -= HIT;
                    s.unhurt = 0;
                    s.mult = 1;
                    s.hitter = b.owner, s.hit_time = s.time;
                    s.threat = b.owner, s.threat_hold = 0;   // whoever hits is the one to worry about, at once
                    s.sounds |= DOGFIGHT_SOUND_HURT;
                    feel(DOGFIGHT_FEEL_HURT);
                    s.hurt = s.time;
                    // (the cockpit is thrown about)
                    s.sway[0] += rnd(-0.05f, 0.05f), s.sway[1] += rnd(-0.03f, 0.03f), s.sway[2] += rnd(-0.12f, 0.12f), s.sway[5] -= 0.03f;
                    break;
                }
            }
            for (size_t k = 0; k < s.ships.size(); k++) {
                Ship& ship = s.ships[k];
                // Each side's pilots hit the other's fighters alone; the player's shots strike anything
                if (b.foe ? !friendly(ship) : b.owner && !foe(ship)) continue;
                // (far ones are skipped by a ball about them first)
                Vec d = p + ship.pos * -1;
                float reach = std::max(ship.shape->radius * 1.7f, FIGHTER_BALL);
                if (dot(d, d) > reach * reach || !inside(ship, p)) continue;
                b.life = 0;
                const bool mine = !b.foe && !b.owner;   // the player's own
                Vec away = ship.pos + s.pos * -1;
                const bool heard = mine || dot(away, away) < 1200.0f * 1200.0f;
                const bool harmed = ship.shape->hits && (!mine || foe(ship));
                if (harmed) ship.shield -= HIT, ship.unhurt = 0;
                if (harmed && mine) s.hits++;
                // (struck by the player, an enemy does not wait for the next: it breaks away at once)
                if (harmed && mine && g_ai) ship.ai.mode = Ship::Pilot::EVADE, ship.ai.timer = rnd(1.8f, 3.0f), ship.ai.jink = 0, ship.ai.dread = 0, ship.ai.burst = 0;
                if (harmed && ship.shield <= 0.001f) {
                    // The game's own size for a fighter's explosion in Yavin
                    // (23.35), and bigger the farther it is: the game's fights
                    // are a stone's throw away, these are not, and it must be seen
                    blast(s, ship.pos, KILL_BLAST * std::clamp(std::sqrt(dot(away, away)) / 300.0f, 1.0f, 2.5f));
                    // (a near one shakes the cockpit)
                    if (dot(away, away) < 350.0f * 350.0f) s.sway[0] += rnd(-0.02f, 0.02f), s.sway[2] += rnd(-0.05f, 0.05f), s.sway[5] -= 0.012f;
                    if (ship.id == s.target) s.target = 0;
                    // (a friend shot down the one that was after the player)
                    if (!mine && foe(ship) && ship.id == s.threat) s.sounds |= DOGFIGHT_SOUND_SAVED;
                    if (mine) {
                        // It was on a friend's tail: thanks from the friend. Or
                        // the second kill in a few seconds, or now and then: a cheer
                        bool saved = false;
                        for (const Ship& other : s.ships) {
                            Vec gap = other.pos + ship.pos * -1;
                            saved |= other.id == ship.ai.prey && friendly(other) && (ship.ai.aimed > 0 || dot(gap, gap) < 450.0f * 450.0f);
                        }
                        if (saved) say(s, DOGFIGHT_VOICE_THANKS, 0.8f), s.score += POINTS_SAVE * s.mult;
                        else if (s.time - s.last_kill < 8 || rnd(0, 1) < 0.3f) say(s, DOGFIGHT_VOICE_CHEER, 0.6f);
                        s.last_kill = s.time;
                    } else if (foe(ship) && ship.id == s.threat) {
                        s.message = DOGFIGHT_SOUND_SAVED, s.message_left = 2.5f;
                    }
                    s.ships.erase(s.ships.begin() + long(k));
                    if (mine) {
                        s.kills++;
                        feel(DOGFIGHT_FEEL_KILL);
                        // (points at the multiplier as it was, then one more for the next)
                        s.gained = (ship.shape == &TIE_ADVANCED ? POINTS_ACE : POINTS_TIE) * s.mult;
                        s.score += s.gained, s.gained_at = s.time;
                        s.mult = std::min(MULT_MAX, s.mult + 1);
                    }
                    s.sounds |= DOGFIGHT_SOUND_KILL;   // (heard however far: every fall counts)
                } else {
                    blast(s, p + unit(b.vel) * -1.5f, ship.shape == &DESTROYER ? 6.0f : 2.5f);
                    if (heard) s.sounds |= harmed ? DOGFIGHT_SOUND_DAMAGE : DOGFIGHT_SOUND_HIT;
                    if (mine) feel(DOGFIGHT_FEEL_HIT);
                }
                break;
            }
        }
        b.pos = b.pos + move;
        b.flown += len;
    }
    s.bolts.erase(std::remove_if(s.bolts.begin(), s.bolts.end(), [](const Bolt& b) { return b.life <= 0; }), s.bolts.end());
}

// The target lock: the enemy nearest the nose; pressed again, the next one
// out from the nose, and after the farthest round the nearest again
void lock(Sim& s) {
    auto off = [&](const Ship& ship) { return dot(unit(ship.pos + s.pos * -1), s.at.fwd); };   // (1: dead ahead)
    float now = 2;
    for (const Ship& ship : s.ships)
        if (s.target && ship.id == s.target) now = off(ship);
    const Ship* next = nullptr;
    const Ship* first = nullptr;
    for (const Ship& ship : s.ships) {
        if (!foe(ship) || ship.id == s.target) continue;
        float c = off(ship);
        if (!first || c > off(*first)) first = &ship;
        if (c <= now && (!next || c > off(*next))) next = &ship;
    }
    if (!next) next = first;
    if (next) s.target = next->id, s.sounds |= DOGFIGHT_SOUND_LOCK, feel(DOGFIGHT_FEEL_LOCK);
}

// The enemy fighters fly by the rules the player does (a speed, a turn rate,
// no more) and each has a pilot: it goes for the player's tail, fires short
// bursts when it has the player in its sights (aiming ahead of it, with a
// spread: wider the more the player manoeuvres, and for the worse pilots),
// breaks away when it comes too near, and jinks when the player sits on its
// own tail. `manoeuvre`: how hard the player is turning, 0..1. `calm`: no
// fight yet, or none left: the enemy flies straight on and the friends keep
// beside the player
void pilots(Sim& s, bool calm, float manoeuvre, float dt) {
    // Who attacks the player: the nearest few enemies
    std::vector<std::pair<float, Ship*>> foes;
    int friends = 0;
    for (Ship& ship : s.ships) {
        friends += ship.shape == &XWING || ship.shape == &YWING;
        ship.ai.chased = false;
        if (!foe(ship)) continue;
        Vec d = ship.pos + s.pos * -1;
        // (one already attacking counts as nearer: they do not swap at every turn)
        foes.push_back({std::sqrt(dot(d, d)) * (ship.ai.engaged ? 0.7f : 1.0f), &ship});
    }
    std::sort(foes.begin(), foes.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    // (one while the sides are even: the player is one of several to go for;
    // more as the friends fall, and none once the player has)
    const int attackers = s.over || calm ? 0 : std::clamp(int(foes.size()) - friends, 1, ATTACKERS + (g_round >= 3 ? 1 : 0));
    for (size_t i = 0; i < foes.size(); i++) {
        foes[i].second->ai.engaged = i < size_t(attackers);
        foes[i].second->ai.passer = i == 1;
    }
    auto find = [&](uint32_t id) -> Ship* {
        for (Ship& ship : s.ships)
            if (id && ship.id == id) return &ship;
        return nullptr;
    };
    // Whom each of the others goes for: an enemy that is not on the player,
    // the nearest friend; a friend, the nearest enemy (fewer on the same
    // one), and the first of them the one that is after the player. They
    // think again every few seconds
    bool wingman = true;
    for (Ship& ship : s.ships) {
        Ship::Pilot& ai = ship.ai;
        const bool enemy = foe(ship);
        if (!enemy && !friendly(ship)) continue;
        ai.bored -= dt;
        if (calm || (!enemy && s.stage == Sim::TRAIN)) {   // (the tutorial's wingman only flies with the player)
            ai = Ship::Pilot{.skill = ai.skill};
            continue;
        }
        Ship* prey = find(ai.prey);
        if (enemy && ai.engaged) {
            ai.prey = 0;
            continue;
        }
        if (!enemy && wingman && ship.shape == &XWING) {
            wingman = false;
            if (Ship* threat = find(s.threat)) {
                ai.prey = threat->id;
                continue;
            }
        }
        if (prey && ai.bored > 0) continue;
        ai.bored = rnd(4, 8);
        float best = 1e30f;
        ai.prey = 0;
        for (Ship& other : s.ships) {
            if (enemy ? !(other.shape == &XWING || other.shape == &YWING) : !foe(other)) continue;
            Vec d = other.pos + ship.pos * -1;
            float far = dot(d, d);
            for (const Ship& rival : s.ships)
                if (&rival != &ship && rival.ai.prey == other.id && foe(rival) == enemy) far *= 3;   // (taken: farther, as it were)
            if (far < best) best = far, ai.prey = other.id;
        }
    }
    // Who is in someone's sights (it will not sit still for that)
    for (Ship& ship : s.ships)
        if (ship.ai.aimed > 0.3f)
            if (Ship* prey = find(ship.ai.prey)) prey->ai.chased = true;
    // A friend that has had an enemy on it for a while calls for help
    s.help_rest -= dt;
    for (Ship& ship : s.ships) {
        ship.ai.harried = ship.ai.chased ? ship.ai.harried + dt : std::max(0.0f, ship.ai.harried - 0.5f * dt);
        if ((ship.shape == &XWING || ship.shape == &YWING) && ship.ai.harried > 2.5f && s.help_rest <= 0 && !s.say && s.voice_rest <= 0) {
            say(s, DOGFIGHT_VOICE_HELP, 0);
            s.help_rest = 25;
        }
    }
    // A hard turn held a moment shakes off the one on the tail, if its pilot is taken in
    s.hard = manoeuvre >= 0.85f ? s.hard + dt : 0;
    const bool shake = s.hard >= (s.drifting ? 0.25f : 0.6f) && !(s.shaken) ;
    s.shaken = s.hard > 0 ? s.shaken || shake : false;
    s.warning = false;
    for (Ship& ship : s.ships) {
        const bool enemy = foe(ship);
        if (!enemy && !friendly(ship)) continue;
        Ship::Pilot& ai = ship.ai;
        if (calm && enemy) {
            // (the tutorial's first TIE: slow, on a wide circle, never firing)
            const bool target = s.stage == Sim::TRAIN;
            if (target) ship.at.turn(0, 0.12f * dt, 0);
            ship.speed = target ? 45.0f : INTRO_SPEED, ship.pos = ship.pos + ship.at.fwd * (ship.speed * dt);
            continue;
        }
        // What it goes for: the player, or another ship; none: an enemy
        // circles the player, a friend flies beside the player
        const Ship* prey = find(ai.prey);
        const bool on_player = enemy && ai.engaged;
        const bool hunting = on_player || prey;
        Vec quarry = s.pos, quarry_fwd = s.at.fwd;
        float quarry_speed = s.speed;
        if (prey) quarry = prey->pos, quarry_fwd = prey->at.fwd, quarry_speed = prey->speed;
        Vec to = quarry + ship.pos * -1;
        float dist = std::max(std::sqrt(dot(to, to)), 1e-3f);
        Vec dir = to * (1 / dist);
        // Where a bolt fired now would meet it
        Vec lead = quarry + quarry_fwd * (quarry_speed * dist / TIE_BOLT);
        // Each kind's best: the X-wing's pilots get what the TIE's do (the sides are even), the Y-wing is heavy, the Falcon between
        // (a friend coming up from behind to join the squadron flies faster than any fights)
        const float top = calm ? 260.0f : enemy || ship.shape == &XWING ? TIE_MAX : ship.shape == &YWING ? 115.0f : 145.0f;
        const float rate = enemy || ship.shape == &XWING ? TIE_TURN : ship.shape == &YWING ? 0.8f : 0.95f;
        Vec want = dir;
        float want_speed = top;
        bool fire = false, leaving = false;

        ai.timer -= dt, ai.fooled -= dt;
        if (ai.mode != Ship::Pilot::CHASE && ai.timer <= 0) ai.mode = Ship::Pilot::CHASE;
        auto aside = [&](float ahead) {
            Vec side = cross(dir, ship.at.down) * (rnd(-1, 1) < 0 ? -1.0f : 1.0f) + ship.at.down * rnd(-0.6f, 0.6f);
            return unit(ship.at.fwd * ahead + side);
        };
        if (shake && on_player && ai.mode == Ship::Pilot::CHASE && ai.fooled <= 0 && dist < 450 && dot(dir, s.at.fwd) > 0.5f) {
            ai.fooled = 6;
            if (rnd(0, 1) < 0.9f - 0.55f * ai.skill) {   // it flies on past the turn, and has to come round again
                ai.mode = Ship::Pilot::OVERSHOOT, ai.timer = rnd(2.5f, 3.5f), ai.way = ship.at.fwd;
                ai.aimed = 0, ai.burst = 0;
            } else {   // not taken in: it breaks to a side instead of flying past
                ai.mode = Ship::Pilot::BREAK, ai.timer = rnd(1.5f, 2.5f), ai.way = aside(0.5f);
            }
        }
        // The one whose line of fire it should get out of: the player, behind
        // an enemy, pointing at it, near; or whoever has it in their sights
        Vec danger = dir * -1;
        bool hunted = ai.chased;
        if (enemy) {
            Vec from = ship.pos + s.pos * -1;
            float far = std::max(std::sqrt(dot(from, from)), 1e-3f);
            if (dot(s.at.fwd, from) > 0.985f * far && far < 900 && dot(ship.at.fwd, from) > -0.3f * far) hunted = true, danger = from * (1 / far);
        }
        if (ai.mode == Ship::Pilot::CHASE) {
            ai.dread = hunted ? ai.dread + dt : 0;
            // (an enemy sooner than a friend, and sooner each round: 0.35 s for a middling pilot in the first)
            if (ai.dread > (enemy ? (0.55f - 0.4f * ai.skill) / (1 + 0.3f * float(g_round - 1)) : 0.9f - 0.5f * ai.skill)) {
                ai.mode = Ship::Pilot::EVADE, ai.timer = rnd(1.5f, 3.0f), ai.jink = 0, ai.dread = 0;
            } else if (hunting && dist < (ai.passer && on_player ? 150 : 80)) {
                // Too near (or its pass made): away to a side, and round again
                ai.mode = Ship::Pilot::BREAK, ai.timer = ai.passer && on_player ? rnd(4.0f, 6.0f) : rnd(2.0f, 3.5f), ai.way = aside(0.6f);
            }
        }
        if (ai.mode == Ship::Pilot::BREAK || ai.mode == Ship::Pilot::OVERSHOOT) {
            want = ai.way;
        } else if (ai.mode == Ship::Pilot::EVADE) {
            ai.jink -= dt;
            if (ai.jink <= 0) {   // a new way across the line of fire
                ai.jink = enemy ? rnd(0.35f, 0.8f) : rnd(0.5f, 1.1f);
                Vec r{rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)};
                ai.way = unit(r + danger * -dot(r, danger) + ship.at.fwd * 0.3f);
            }
            want = ai.way;
        } else if (hunting) {
            // How far round its tail it is: 1 right behind it
            float behind = std::clamp(dot(dir, quarry_fwd), 0.0f, 1.0f);
            Vec tail = quarry + quarry_fwd * -150.0f;
            float w = ai.passer && on_player ? 1.0f : std::clamp((behind - 0.3f) / 0.4f, 0.0f, 1.0f);   // (the one that makes passes comes straight in)
            want = unit(tail + (lead + tail * -1) * w + ship.pos * -1);
            // Fast to get there; behind it, its speed and a little more while far
            if (dist < 500) want_speed = behind > 0.6f ? quarry_speed + (dist - 200) * 0.3f : top * 0.8f;
            bool sighted = dot(ship.at.fwd, unit(lead + ship.pos * -1)) > 0.9976f && dist < 800;   // 4 degrees
            ai.aimed = sighted ? ai.aimed + dt : 0;
            fire = ai.aimed > 0.9f - 0.5f * ai.skill;
            if (on_player) s.warning |= sighted && ai.aimed > 0.3f;
        } else if (enemy) {
            // Waiting its turn: round the player at a distance, each on its own side
            float a = float(ship.id) * 2.4f + float(s.time) * 0.05f;
            Vec at = s.pos + Vec{std::cos(a) * 800, std::sin(float(ship.id)) * 250, std::sin(a) * 800};
            want = unit(at + ship.pos * -1);
            want_speed = top * 0.7f;
            ai.aimed = 0;
        } else if (s.stage == Sim::TRAIN && s.step >= DOGFIGHT_STEP_BRAKE) {
            // (the tutorial's wingman, its part done: away, up and on; train() lets it go when far)
            want = unit(ship.at.fwd + ship.at.down * -0.35f);
            want_speed = 300.0f, leaving = true;
            ai.aimed = 0;
        } else {
            // No enemy to go for: beside the player, each in its own place. The
            // place goes round with the player's turns a little late, each
            // pilot later or sooner than the others, and drifts about it slowly
            if (!ship.following) ship.follow = s.at, ship.following = true;
            {
                const float lag = 0.45f + 0.3f * float(ship.id % 4) + 0.1f * float(ship.id % 3);
                const float k = 1.0f - std::exp(-dt / lag);
                Frame& f = ship.follow;
                f.fwd = unit(f.fwd + (s.at.fwd + f.fwd * -1) * k);
                f.down = f.down + (s.at.down + f.down * -1) * k;
                f.down = unit(f.down + f.fwd * -dot(f.down, f.fwd));
                f.right = cross(f.down, f.fwd);
            }
            const Frame& f = ship.follow;
            const float t = float(s.time), ph = float(ship.id) * 1.7f, rate_k = 0.25f + 0.07f * float(ship.id % 5);
            float side = (ship.id & 1 ? 1.0f : -1.0f) * (40.0f + 25.0f * float(ship.id % 3)) + 9.0f * std::sin(t * rate_k + ph);
            const float low = 8.0f * float(ship.id % 4) - 12.0f + 6.0f * std::sin(t * rate_k * 1.3f + ph * 2.1f);
            const float ahead = (calm ? 50.0f + 28.0f * float(ship.id % 5) : 80.0f + s.speed * 1.5f) + 14.0f * std::sin(t * rate_k * 0.7f + ph * 0.6f);
            Vec at = s.pos + f.right * side + f.down * low + f.fwd * ahead;
            Vec gap = at + ship.pos * -1;
            float far = std::sqrt(dot(gap, gap));
            want = unit(unit(gap) * std::min(1.0f, far / 150.0f) + f.fwd * std::max(0.0f, 1 - far / 150.0f) + f.fwd * 0.2f);
            want_speed = s.speed + std::clamp(dot(gap, f.fwd) * 0.4f, -40.0f, calm ? 160.0f : 60.0f);
            ai.aimed = 0;
        }
        // Clear of the capital ships
        for (const Ship& big : s.ships) {
            if (big.shape != &DESTROYER) continue;
            Vec v = ship.pos + big.pos * -1;
            float near = std::sqrt(dot(v, v)) / (big.shape->radius * 1.1f);
            if (near < 1) want = unit(want + unit(v) * (0.3f + 2.0f * (1 - near)));
        }
        // The nose towards it, no faster than it can turn; the wings bank into the turn
        // (an enemy getting out of someone's sights pulls harder than it does to aim)
        const float turn = rate * (0.75f + 0.25f * ai.skill) * (enemy && ai.mode == Ship::Pilot::EVADE ? 1.3f : 1.0f) * dt;
        Vec f = ship.at.fwd, nose = want;
        float c = std::clamp(dot(f, want), -1.0f, 1.0f);
        if (std::acos(c) > turn) {
            Vec across = want + f * -c;
            across = dot(across, across) > 1e-8f ? unit(across) : ship.at.right;
            nose = unit(f * std::cos(turn) + across * std::sin(turn));
        }
        Vec pull = (nose + f * -1) * (1 / std::max(turn, 1e-6f));   // which way it turns, 1 long at its hardest
        Vec down = unit(ship.at.down + (pull * -1.0f + ship.at.down * -dot(pull, pull)) * std::min(1.0f, 3.0f * dt));
        ship.at.fwd = nose;
        ship.at.right = unit(cross(down, nose));
        ship.at.down = cross(nose, ship.at.right);
        ship.speed += (std::clamp(want_speed, TIE_MIN, leaving ? want_speed : top) - ship.speed) * std::min(1.0f, 1.2f * dt);
        ship.pos = ship.pos + nose * (ship.speed * dt);

        // Its cannons: a burst, then a pause
        ai.reload -= dt, ai.pause -= dt;
        if (fire && ai.burst == 0 && ai.pause <= 0) ai.burst = 3 + int(rnd(0, 2.99f));
        if (ai.burst > 0 && ai.reload <= 0) {
            ai.reload = TIE_RELOAD;
            if (--ai.burst == 0) {
                ai.pause = rnd(2.0f, 4.0f) - ai.skill;
                // Its burst fired, it swings away and has to line up again
                if (ai.mode == Ship::Pilot::CHASE) ai.mode = Ship::Pilot::BREAK, ai.timer = rnd(2.5f, 4.0f) - ai.skill, ai.way = aside(0.5f);
            }
            // (on the player a little tighter each round)
            float spread = (0.040f - (on_player ? 0.006f * float(g_round - 1) : 0.0f) + 0.060f * (on_player ? manoeuvre : 0.3f)) * (1.5f - ai.skill);   // (both sides' pilots by the same rules: the match is the player's to tip)
            Vec from = ship.pos + nose * (ship.shape->radius + 1.5f);
            Vec aim = unit(unit(lead + from * -1) + Vec{rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)} * spread);
            s.bolts.push_back({from, aim * TIE_BOLT, 2.0f, 0, s.next_id++, enemy, ship.id});
            Vec away = ship.pos + s.pos * -1;
            if (enemy && (on_player || dot(away, away) < 900.0f * 900.0f)) s.sounds |= DOGFIGHT_SOUND_TIE;
        }
    }
    // The one to worry about: the nearest of those aiming or firing, or the
    // last to hit; it stays the one a moment, so the arrow does not flicker
    s.threat_hold -= dt;
    {
        const Ship* worst = nullptr;
        float worst_dist = 1e30f;
        bool still = false;
        for (const Ship& ship : s.ships) {
            if (!foe(ship)) continue;
            still |= ship.id == s.threat;
            bool danger = ship.ai.burst > 0 || ship.ai.aimed > 0.2f || (ship.id == s.hitter && s.time - s.hit_time < 4);
            Vec d = ship.pos + s.pos * -1;
            if (danger && dot(d, d) < worst_dist) worst_dist = dot(d, d), worst = &ship;
        }
        // (threat_hold: seconds since it last was a danger. Another takes its
        // place after a moment of that; with no other it stays a while, so
        // the player can go after it)
        bool current = false;
        for (const Ship& ship : s.ships)
            if (ship.id == s.threat) current = ship.ai.burst > 0 || ship.ai.aimed > 0.2f || (ship.id == s.hitter && s.time - s.hit_time < 4);
        s.threat_hold = current ? 0 : s.threat_hold + 2 * dt;   // (it was counted down above: up by one a second)
        if (!still || (worst && worst->id != s.threat && s.threat_hold > 1.5f) || s.threat_hold > 8) {
            s.threat = worst ? worst->id : 0;
            s.threat_hold = 0;
        }
    }
    // The braking turn's hint: an enemy behind, near and after the player for
    // a moment, and the player has not made one yet: HOLD LT + STEER, a few
    // seconds (gone at once when they do), and not again for a while
    if (s.drifted > 0.4f) g_turn_learned = true;
    bool behind = false;
    if (s.stage == Sim::FIGHT && !s.over && s.threat)
        for (const Ship& ship : s.ships)
            if (ship.id == s.threat && (ship.ai.burst > 0 || ship.ai.aimed > 0.2f)) {
                Vec d = ship.pos + s.pos * -1;
                const float dist = std::sqrt(dot(d, d));
                behind = dist > 1 && dist < 900 && dot(d, s.at.fwd) < -0.5f * dist;
            }
    s.tail = behind ? s.tail + dt : 0;
    s.tail_rest += dt;
    if (s.tail_hint > 0) s.tail_hint = s.drifting || s.over ? 0 : s.tail_hint - dt;
    else if (!g_turn_learned && s.stage != Sim::TRAIN && s.tail > 0.6f && s.tail_rest > 25 && s.charge > 0.5f) s.tail_hint = 4.5f, s.tail_rest = 0;
    g_shown_tail_hint = std::clamp(std::min(s.tail_hint / 0.3f, (4.5f - s.tail_hint) / 0.2f), 0.0f, 1.0f);
}


// The tutorial (TRAIN): a flight of its own, the player alone, nothing
// hurting it until the last steps. Each step says what to do and is done
// when the player has done it (the UI's after a few seconds); a moment
// later the next. Last a duel with one TIE fighter that fights back (shot
// down, it begins again), then TRAINING COMPLETE and the battle
// (its steps: DOGFIGHT_STEP_*, dogfight.h)
constexpr float TRAIN_HOLD = 1.5f, TRAIN_ROLL = 6.2832f, TRAIN_PAUSE = 1.1f;
// (every step on the screen a while before it can be done, so none flashes by)
constexpr float TRAIN_MIN = 1.5f;
constexpr int TRAIN_SHOTS = 12;
// The steps that are a fight: the enemy's pilot flies for real (and fires)
bool train_fight(const Sim& s) { return s.stage == Sim::TRAIN && (s.step == DOGFIGHT_STEP_BRAKE || s.step == DOGFIGHT_STEP_KILL || s.step == DOGFIGHT_STEP_DUEL); }

void train_tie(Sim& s, Vec pos, Frame at, float speed, float skill) {
    s.ships.push_back({&TIE, pos, at, s.next_id++, speed, {}});
    s.ships.back().ai.skill = skill;
}

void train_enter(Sim& s, int step) {
    s.step = step, s.step_time = 0, s.step_acc = 0, s.step_done = -1, s.read_armed = false, s.briefed = false;
    s.sounds |= DOGFIGHT_SOUND_LOCK;
    switch (step) {
    case DOGFIGHT_STEP_FIRE: s.shots_at = s.shots; break;
    case DOGFIGHT_STEP_LOCK: {   // two, off to the sides and ahead, out of view: the arrows show the way
        Frame at = s.at;
        at.turn(0, -1.4f, 0);
        train_tie(s, s.pos + s.at.right * 1000 + s.at.fwd * 450 + s.at.down * -120, at, 45, 0.3f);
        at = s.at;
        at.turn(0, 1.4f, 0);
        train_tie(s, s.pos + s.at.right * -900 + s.at.fwd * 700 + s.at.down * -60, at, 45, 0.3f);
        s.target = 0;
        break;
    }
    case DOGFIGHT_STEP_SWITCH: s.step_target = s.target; break;
    case DOGFIGHT_STEP_RADAR:   // a wingman, ahead on the right: the green on the radar (it leaves at the braking turn)
        s.ships.push_back({&XWING, s.pos + s.at.right * 45 + s.at.fwd * 110 + s.at.down * -5, s.at, s.next_id++, s.speed, {}});
        break;
    case DOGFIGHT_STEP_BRAKE:   // right behind, going the same way: it sits on the tail (and its shots do nothing yet)
        train_tie(s, s.pos + s.at.fwd * -230 + s.at.down * -12, s.at, s.speed, 0.5f);
        break;
    case DOGFIGHT_STEP_DUEL:   // behind, closing in, a good pilot: this one's shots count
        train_tie(s, s.pos + s.at.fwd * -420 + s.at.right * 70 + s.at.down * -25, s.at, s.speed + 20, 0.7f);
        s.safe = false, s.shield = 1, s.unhurt = 99;
        break;
    case DOGFIGHT_STEP_COMPLETE: s.safe = true; break;
    }
}

void train_begin(Sim& s) {
    // Alone: the squadron gone (the capital ships stay, as the scenery)
    s.ships.erase(std::remove_if(s.ships.begin(), s.ships.end(), [](const Ship& ship) { return ship.shape != &DESTROYER; }), s.ships.end());
    s.bolts.clear();
    s.left[0] = s.left[1] = -1;   // (no ALL WINGMEN LOST for them)
    s.side[0] = 1, s.side[1] = 0, s.told[0] = s.told[1] = -1;
    s.stage = Sim::TRAIN, s.stage_time = 0;
    s.fade = TITLE_FADE, s.train_out = -1, s.retry = 0;
    s.safe = true, s.shield = 1;
    s.throttle = 0.5f;
    dogfight_cockpit_show();   // (its steps show the cockpit's parts; the view changes later, in VIEW)
    train_enter(s, DOGFIGHT_STEP_WELCOME);
}

// The view (the cockpit shown or hidden) is the player's to change in the
// battle; in the tutorial only from its VIEW steps on (after the cockpit's
// parts are shown), once each, and never over the title or the question
bool view_free(const Sim& s) {
    if (s.stage == Sim::TITLE || s.stage == Sim::ASK || s.stage >= Sim::MENU) return false;
    if (s.stage != Sim::TRAIN || s.step > DOGFIGHT_STEP_VIEW) return true;
    return s.step == DOGFIGHT_STEP_VIEW && s.step_done < 0 && s.step_acc < 2;   // (twice: away, and back)
}
void view_press(Sim& s, const DogfightControls& c) {
    if (c.view && !s.view_was && view_free(s)) {
        dogfight_cockpit_toggle();
        if (s.stage == Sim::TRAIN && s.step == DOGFIGHT_STEP_VIEW) s.step_acc += 1;
    }
    s.view_was = c.view;
}

void train(Sim& s, const DogfightControls& c, int foes, float dt) {
    s.stage_time += dt, s.step_time += dt;
    s.fade = std::max(0.0f, s.fade - dt);
    s.retry = std::max(0.0f, s.retry - dt);
    float progress = -1;
    bool done = false;
    if (s.step_done >= 0) {
        s.step_done += dt;
        if (s.step_done >= TRAIN_PAUSE && s.step + 1 < DOGFIGHT_STEPS) {
            // (the TIE on the tail already shot down in the braking turn: no NOW SHOOT IT DOWN)
            int next = s.step + 1 == DOGFIGHT_STEP_KILL && foes == 0 ? DOGFIGHT_STEP_DUEL_INTRO : s.step + 1;
            // (no cockpit: no view to change)
            if (next == DOGFIGHT_STEP_VIEW && !dogfight_cockpit_have() && !g_test_cockpit) next = DOGFIGHT_STEP_BRAKE;
            train_enter(s, next);
        }
    }
    // (the next step's too, the moment it begins: its bar shows from the first
    // frame; none while the black still lifts, the words not on the screen yet)
    if (s.step_done < 0 && s.fade <= 0) {
        auto hold = [&](bool now, float need) {
            if (now) s.step_acc += dt;
            progress = s.step_acc / need;
            return s.step_acc >= need;
        };
        switch (s.step) {
        case DOGFIGHT_STEP_STEER: done = hold(std::fabs(c.pitch.load()) + std::fabs(c.yaw.load()) > 0.3f, TRAIN_HOLD); break;
        case DOGFIGHT_STEP_ROLL:   // (a whole turn round)
            s.step_acc += std::fabs(c.roll.load()) * ROLL_RATE * dt;
            progress = s.step_acc / TRAIN_ROLL, done = s.step_acc >= TRAIN_ROLL;
            break;
        case DOGFIGHT_STEP_FASTER: progress = s.throttle / 0.95f, done = s.throttle >= 0.95f; break;
        case DOGFIGHT_STEP_SLOWER: progress = (1 - s.throttle) / 0.9f, done = s.throttle <= 0.1f; break;
        case DOGFIGHT_STEP_FIRE: progress = float(s.shots - s.shots_at) / TRAIN_SHOTS, done = s.shots - s.shots_at >= TRAIN_SHOTS; break;
        case DOGFIGHT_STEP_WELCOME: case DOGFIGHT_STEP_HEAT: break;   // (done by accept, paused: step())
        case DOGFIGHT_STEP_LOCK: done = s.target != 0; break;
        case DOGFIGHT_STEP_SWITCH: break;   // (done paused: step())
        case DOGFIGHT_STEP_CHASE: progress = 1.0f - float(foes) / 2.0f, done = foes == 0; break;   // (half the bar a TIE)
        case DOGFIGHT_STEP_KILL: done = foes == 0; break;
        case DOGFIGHT_STEP_SHIELD: case DOGFIGHT_STEP_RADAR: break;   // (done by accept, paused: step())
        case DOGFIGHT_STEP_VIEW: progress = s.step_acc / 2, done = s.step_acc >= 2; break;   // (half the bar a press: view_press)
        case DOGFIGHT_STEP_BRAKE: progress = s.step_acc / 0.6f, done = (s.step_acc = s.drifting ? s.step_acc + dt : s.step_acc) >= 0.6f || foes == 0; break;
        case DOGFIGHT_STEP_DUEL_INTRO: done = s.step_time >= 3.5f; break;
        case DOGFIGHT_STEP_DUEL:
            if (s.shield <= 0.001f) {   // shot down: a blast, the shield whole, and the TIE comes again
                blast(s, s.pos + s.at.fwd * 12, 12);
                s.sounds |= DOGFIGHT_SOUND_KILL;
                feel(DOGFIGHT_FEEL_DOWN);
                s.hurt = s.time;
                s.ships.erase(std::remove_if(s.ships.begin(), s.ships.end(), [](const Ship& ship) { return foe(ship); }), s.ships.end());
                s.bolts.clear();
                s.retry = 3.0f, s.target = 0;
                train_enter(s, DOGFIGHT_STEP_DUEL);
            }
            done = foes == 0 && s.step_time > 0.5f;
            break;
        case DOGFIGHT_STEP_COMPLETE:
            if (s.step_time >= 4.0f && s.train_out < 0) s.train_out = 0;
            break;
        }
        // (the TIE on the tail stays right there, the one to worry about, until the braking turn begins)
        if (s.step == DOGFIGHT_STEP_BRAKE && s.step_acc <= 0)
            for (Ship& ship : s.ships)
                if (foe(ship)) {
                    ship.pos = s.pos + s.at.fwd * -230 + s.at.down * -12, ship.at = s.at, ship.speed = s.speed;
                    s.threat = ship.id, s.threat_hold = 0;
                }
        // (a TIE that got away too far: back near, so the step can still be done)
        for (Ship& ship : s.ships) {
            Vec d = ship.pos + s.pos * -1;
            if (foe(ship) && dot(d, d) > 3000.0f * 3000.0f) ship.pos = s.pos + unit(d) * 1200.0f;
        }
        // (the wingman gone far or out of sight, once it has left)
        if (s.step >= DOGFIGHT_STEP_BRAKE)
            s.ships.erase(std::remove_if(s.ships.begin(), s.ships.end(), [&](const Ship& ship) {
                              Vec d = ship.pos + s.pos * -1;
                              const float far = std::sqrt(dot(d, d));   // (out of sight sooner)
                              return friendly(ship) && (far > 900.0f || (far > 350.0f && dot(d, s.at.fwd) < 0.3f * far));
                          }), s.ships.end());
        if (done && s.step_time >= TRAIN_MIN) {
            s.step_done = 0;
            // (a fight's step won: a friend's cheer, the game's own line; the others a chime)
            const bool fight = s.step == DOGFIGHT_STEP_CHASE || s.step == DOGFIGHT_STEP_KILL || s.step == DOGFIGHT_STEP_DUEL;
            s.sounds |= fight ? DOGFIGHT_VOICE_CHEER : DOGFIGHT_SOUND_LOCK;
        }
    }
    if (s.train_out >= 0) s.train_out += dt;
    g_shown_step = s.step, g_shown_step_time = s.step_time, g_shown_focus = -1;
    g_shown_step_progress = s.step_done >= 0 ? 1.0f : progress < 0 ? -1.0f : std::clamp(progress, 0.0f, 1.0f);
    g_shown_step_done = s.step_done;
    g_shown_retry = s.retry;
}

// A part of the screen being shown: the flight stands still (step())
bool train_paused(const Sim& s) {
    if (s.fade > 0) return false;
    if (s.step == DOGFIGHT_STEP_SWITCH) return s.step_done < 0;
    // (CHASE waits to be read too: it comes right after SWITCH, the two TIEs already there)
    if (s.step == DOGFIGHT_STEP_CHASE) return !s.briefed;
    return (s.step == DOGFIGHT_STEP_WELCOME || s.step == DOGFIGHT_STEP_HEAT || s.step == DOGFIGHT_STEP_SHIELD || s.step == DOGFIGHT_STEP_RADAR) && s.step_done < 0;
}

// The mode's menu, the records and a run's initials, on the black: the
// flight stands still under them (menu_screen)
void open_menu(Sim& s, bool after_run) {
    s.stage = Sim::MENU, s.stage_time = 0, s.menu_choice = 0, s.after_run = after_run;
    s.armed = false, s.accept_was = true, s.place = -1;
}
// START GAME / PLAY AGAIN: the first round, its black lifting as after the title
void start_battle() {
    g_round = 1;
    reset();
    Sim& s = g_sim;
    s.ask = s.train_now = false;
    s.stage = Sim::TITLE, s.stage_time = TITLE - TITLE_FADE, s.begun = true;
    s.told[0] = -1;
    g_shown_dark = 1.0f, g_shown_told[0] = -1.0f;
}
void menu_publish(const Sim& s) {
    g_shown_screen = s.stage == Sim::MENU ? 1 : s.stage == Sim::NAME ? 2 : s.stage == Sim::BOARD ? 3 : 0;
    if (!g_shown_screen) return;
    g_shown_hush = s.quiet;   // (the music back only with the next run: start_battle)
    g_shown_song = 0, g_shown_music = 1.0f;   // (and the next run's first piece a new one: runtime.cpp)
    g_shown_menu = s.menu_choice | (s.after_run ? 4 : 0);
    g_shown_name = uint8_t(s.initials[0]) | uint8_t(s.initials[1]) << 8 | uint8_t(s.initials[2]) << 16 | s.initial_at << 24;
    g_shown_place = s.place;
    g_shown_dark = 1.0f, g_shown_title = 0.0f, g_shown_ask = -1, g_shown_result = 0, g_shown_step = -1, g_shown_focus = -1;
}
// The run's result on the view: a press (let go first) goes on, once it has been read
bool run_skipped(Sim& s, const DogfightControls& c) {
    const float since = (s.over == DOGFIGHT_DEFEAT ? DEFEAT_TIME : VICTORY_TIME) - s.over_left;
    if (!c.accept) s.over_armed = true;
    const bool skip = s.over_armed && c.accept && !s.accept_was && since > (s.over == DOGFIGHT_DEFEAT ? 3.5f : 2.5f);
    s.accept_was = c.accept;
    return skip;
}
// The initials taken: the run in its place among the records, saved
void keep_record(Sim& s) {
    memcpy(g_last_initials, s.initials, 3);
    int at = RECORDS - 1;
    while (at > 0 && g_records[at - 1].score < s.score) at--;
    for (int k = RECORDS - 1; k > at; k--) g_records[k] = g_records[k - 1];
    g_records[at].score = s.score;
    memcpy(g_records[at].name, s.initials, 3);
    g_records[at].name[3] = 0;
    g_best = g_records[0].score;
    publish_records();
    save_ini();
    s.place = at;
}
bool menu_screen(Sim& s, const DogfightControls& c, float dt) {
    if (s.stage < Sim::MENU) {
        g_shown_screen = 0;
        return false;
    }
    s.stage_time += dt;
    const float nav[2] = {c.nav_x.load(), c.nav_y.load()};
    auto pushed = [&](int axis, float sign) { return nav[axis] * sign > 0.5f && s.nav_was[axis] * sign <= 0.5f; };
    if (!c.accept && s.stage_time > 0.3f) s.armed = true;
    const bool accept = s.armed && c.accept && !s.accept_was, back = s.armed && c.back && !s.back_was;
    s.accept_was = c.accept, s.back_was = c.back;
    s.fire_hold = c.fire;   // (no shot from the press that starts the battle)
    switch (s.stage) {
    case Sim::MENU:   // up and down an entry, accept takes it
        if (pushed(1, 1)) s.menu_choice = (s.menu_choice + 1) % 4, s.sounds |= DOGFIGHT_SOUND_HIT;
        if (pushed(1, -1)) s.menu_choice = (s.menu_choice + 3) % 4, s.sounds |= DOGFIGHT_SOUND_HIT;
        if (accept) {
            s.sounds |= DOGFIGHT_SOUND_LOCK;
            if (s.menu_choice == 0) {
                g_shown_screen = 0;
                // START GAME: PLAY THE TUTORIAL? first, unless DON'T ASK AGAIN (not on PLAY AGAIN)
                if (!s.after_run && g_tutorial_next == 0 && g_tutorial_ask) {
                    s.stage = Sim::ASK, s.stage_time = 0, s.armed = false, s.accept_was = true;
                    s.ask_choice = 0, s.ask_row = 0, s.ask_never = false;
                    g_shown_ask = 0;
                } else {
                    start_battle();
                    g_sim.fire_hold = c.fire;
                }
                return true;
            }
            if (s.menu_choice == 1) g_to_controls = true;   // (the settings' CONTROLS over the menu, back to it: app.cpp)
            else if (s.menu_choice == 2) s.stage = Sim::BOARD, s.stage_time = 0, s.armed = false, s.place = -1;
            else g_to_menu = true;   // (the game's main menu: app.cpp)
        }
        break;
    case Sim::NAME: {   // up and down the letter, left and right which one; accept the next, the last keeps it
        char& letter = s.initials[s.initial_at];
        if (pushed(1, -1)) letter = letter >= 'Z' ? 'A' : char(letter + 1), s.sounds |= DOGFIGHT_SOUND_HIT;
        if (pushed(1, 1)) letter = letter <= 'A' ? 'Z' : char(letter - 1), s.sounds |= DOGFIGHT_SOUND_HIT;
        if (pushed(0, -1) && s.initial_at > 0) s.initial_at--, s.sounds |= DOGFIGHT_SOUND_HIT;
        if (pushed(0, 1) && s.initial_at < 2) s.initial_at++, s.sounds |= DOGFIGHT_SOUND_HIT;
        if (accept) {
            s.sounds |= DOGFIGHT_SOUND_LOCK;
            if (s.initial_at < 2) s.initial_at++;
            else keep_record(s), s.stage = Sim::BOARD, s.stage_time = 0, s.armed = false;
        }
        break;
    }
    default:   // BOARD: back, to the menu
        if (back) {
            s.sounds |= DOGFIGHT_SOUND_LOCK;
            const bool after = s.after_run || s.place >= 0;
            open_menu(s, after);
        }
        break;
    }
    s.nav_was[0] = nav[0], s.nav_was[1] = nav[1];
    menu_publish(s);
    return true;
}

void step(float dt) {
    const DogfightControls& c = g_dogfight_controls;
    // REPEAT TUTORIAL (the pause menu): the tutorial from its first step, out of the black
    if (g_tutorial_again.exchange(false)) {
        g_round = 1, g_title = false;
        reset();
        train_begin(g_sim);
        g_shown_dark = 1.0f;
        dt = 0;   // (this step only publishes the new state: everything the screen reads)
    }
    Sim& s = g_sim;
    // PLAY THE TUTORIAL?: everything stands still on the black. The stick
    // (or the arrows) left and right picks YES or NO, down and up the row of
    // DON'T ASK AGAIN; accept (A, fire, Space, Enter) ticks the box or answers
    if (s.stage == Sim::ASK) {
        s.stage_time += dt;
        const float nav[2] = {c.nav_x.load(), c.nav_y.load()};
        auto pushed = [&](int axis, float sign) { return nav[axis] * sign > 0.5f && s.nav_was[axis] * sign <= 0.5f; };
        if (s.stage_time > 0.3f) {
            if (s.ask_row == 0 && (pushed(0, 1) || pushed(0, -1))) s.ask_choice ^= 1, s.sounds |= DOGFIGHT_SOUND_HIT;
            if (pushed(1, 1) && s.ask_row == 0) s.ask_row = 1, s.sounds |= DOGFIGHT_SOUND_HIT;
            if (pushed(1, -1) && s.ask_row == 1) s.ask_row = 0, s.sounds |= DOGFIGHT_SOUND_HIT;
        }
        s.nav_was[0] = nav[0], s.nav_was[1] = nav[1];
        if (!c.accept && s.stage_time > 0.3f) s.armed = true;
        if (s.armed && c.accept && !s.accept_was) {
            s.sounds |= DOGFIGHT_SOUND_LOCK;
            if (s.ask_row == 1) {
                s.ask_never = !s.ask_never;
            } else {
                if (s.ask_never && g_tutorial_ask) g_tutorial_ask = false, save_ini();
                if (s.ask_choice == 0) train_begin(s);
                else if (g_menu_on) start_battle();   // (NO: the battle, its black lifting)
                else s.stage = Sim::TITLE, s.stage_time = TITLE - TITLE_FADE;   // (the black lifts as the title's does)
            }
        }
        // (back: to the mode's menu, START GAME still chosen)
        if (g_menu_on && s.stage == Sim::ASK && s.armed && c.back && !s.back_was) s.sounds |= DOGFIGHT_SOUND_LOCK, open_menu(s, false);
        s.back_was = c.back;
        s.accept_was = c.accept;
        s.fire_hold = c.fire;
        g_shown_dark = 1.0f, g_shown_title = 0.0f;
        g_shown_ask = s.stage == Sim::ASK ? s.ask_choice | s.ask_row << 1 | (s.ask_never ? 4 : 0) : -1;
        menu_publish(s);
        return;
    }
    if (menu_screen(s, c, dt)) return;
    // The tutorial showing a part of the screen (the shield, the radar, the
    // score): everything stands still, that part marked, until accept is
    // pressed (let go first: the trigger may still be held from the step before)
    if (s.stage == Sim::TRAIN && train_paused(s)) {
        s.time += dt, s.stage_time += dt, s.step_time += dt;   // (the marks still blink)
        if (s.step == DOGFIGHT_STEP_SWITCH) {
            // (the lock moves on, paused: the yellow marks go to the other one, and
            // CHASE's card takes this one's place at once, still paused: no card
            // done in between, gone by in a moment)
            if (c.lock && !s.lock_was && s.step_time > TRAIN_MIN) lock(s);
            if (s.target && s.target != s.step_target) train_enter(s, DOGFIGHT_STEP_CHASE);
        } else if (s.step == DOGFIGHT_STEP_CHASE) {
            // (X again: the lock back on the first, a second go at it, and the fight goes on)
            if (c.lock && !s.lock_was && s.step_time > TRAIN_MIN) lock(s), s.briefed = true;
        } else {
            if (!c.accept && s.step_time > TRAIN_MIN) s.read_armed = true;
            if (s.read_armed && c.accept && !s.accept_was) s.step_done = 0, s.sounds |= DOGFIGHT_SOUND_LOCK;
        }
        s.accept_was = c.accept;
        s.fire_hold = c.fire;
        s.lock_was = c.lock;
        view_press(s, c);   // (paused before the VIEW steps: not yet)
        g_shown_step = s.step, g_shown_step_time = s.step_time, g_shown_step_done = s.step_done, g_shown_step_progress = -1.0f;
        g_shown_focus = s.step_done < 0 ? s.step : -1;
        g_shown_friends = friends_left(s);   // (with the wingman that came with the step)
        return;
    }
    if (c.absolute) s.throttle = std::clamp(c.throttle.load(), 0.0f, 1.0f);
    else s.throttle = std::clamp(s.throttle + c.throttle * 0.6f * dt, 0.0f, 1.0f);
    // Before the fight the throttle is held where every fighter's is
    const bool training = s.stage == Sim::TRAIN;
    const bool calm = g_ai && s.stage != Sim::FIGHT && !s.over && !train_fight(s);
    const bool flying_in = calm && s.stage != Sim::CLEAR && !training;
    if (flying_in) s.throttle = (INTRO_SPEED - SPEED_MIN) / (SPEED_MAX - SPEED_MIN);
    float target = SPEED_MIN + (SPEED_MAX - SPEED_MIN) * s.throttle;
    // The braking turn: held, with charge left (and not begun on an empty one)
    // (run out, it is over until the button is let go: the charge comes back then)
    if (!c.drift) s.spent = false;
    s.drifting = !s.over && !flying_in && c.drift && !s.spent && s.charge > (s.drifting ? 0.0f : 0.15f);
    if (s.over == DOGFIGHT_DEFEAT) target = SPEED_MIN;   // shot down: the engines are gone
    if (s.drifting) {
        s.charge = std::max(0.0f, s.charge - dt / 2.5f);
        s.spent = s.charge <= 0;
        s.rested = 0;
        s.drifted += dt;
        target = SPEED_MIN;
    } else {
        // Out of one that lasted: the engines kick the ship back up to its
        // speed, and a little over it, for a moment
        if (s.drifted > 0.4f) s.kick = 1.2f;
        s.drifted = 0;
        s.kick = std::max(0.0f, s.kick - dt);
        if (s.kick > 0) target = std::min(target + 35, SPEED_MAX * 1.12f);
        s.rested += dt;
        if (s.rested > 1 && !c.drift) s.charge = std::min(1.0f, s.charge + dt / 6.0f);
    }
    s.push = std::clamp((target - s.speed) / (SPEED_MAX - SPEED_MIN) * 2.5f, -1.0f, 1.0f);
    if (s.kick > 0) s.push = std::max(s.push, s.kick / 1.2f);   // (heard and seen as full thrust, fading)
    s.surge += (s.push - s.surge) * std::min(1.0f, 4.0f * dt);
    s.speed += (target - s.speed) * std::min(1.0f, (s.drifting ? 3.0f : s.kick > 0 ? 4.0f : 1.5f) * dt);
    // Turns best at half throttle, a third slower flat out or crawling; near twice as tight in a braking turn
    float agile = 1.0f - 0.33f * std::fabs(s.throttle - 0.5f) * 2.0f;
    if (s.drifting) agile = 1.8f;
    // (near an enemy's meeting point the stick is finer: see AIM_SLOW; not in a braking turn)
    const float fine = s.aim && !s.drifting ? 1 - (1 - AIM_SLOWEST) * aim_help() * (1 - std::clamp(s.aim_off / AIM_SLOW, 0.0f, 1.0f)) : 1.0f;
    if (s.over == DOGFIGHT_DEFEAT) s.at.turn(0.05f * dt, 0, 0.9f * dt);   // ... and the ship rolls on, out of hand
    else s.at.turn(c.pitch * TURN_RATE * agile * fine * dt, c.yaw * TURN_RATE * agile * fine * dt, c.roll * ROLL_RATE * dt);
    s.pos = s.pos + s.at.fwd * (s.speed * dt);
    s.time += dt;
    // A capital ship is solid: the player's ship that flies into one (the
    // wedge its shots strike, and a little room for its own size) is thrown
    // back out of the nearest side of it, turned away, slowed, and its
    // shield takes a hit's worth (no more than one a second)
    s.crashed += dt;
    for (const Ship& big : s.ships) {
        if (big.shape != &DESTROYER || s.over == DOGFIGHT_DEFEAT) continue;
        const float r = big.shape->radius, room = 6;
        Vec d = s.pos + big.pos * -1;
        float x = dot(d, big.at.right), y = dot(d, big.at.down), z = dot(d, big.at.fwd);
        float wide = 0.58f * r * (r - z) / (2 * r);
        // How deep inside each side it is: the two flanks (they close towards the bow), above, below, astern
        const float slope = 0.58f / 2;   // (how fast the flanks close)
        const float norm = 1 / std::sqrt(1 + slope * slope);
        struct Side { float depth; Vec out; } sides[5] = {
            {(wide + room - x) * norm, unit(big.at.right + big.at.fwd * slope)},
            {(wide + room + x) * norm, unit(big.at.right * -1 + big.at.fwd * slope)},
            {y + 0.22f * r + room, big.at.down * -1},
            {0.14f * r + room - y, big.at.down},
            {z + r + room, big.at.fwd * -1},
        };
        const Side* least = &sides[0];
        bool in = true;
        for (const Side& side : sides) {
            in &= side.depth > 0;
            if (side.depth < least->depth) least = &side;
        }
        if (!in) continue;
        s.pos = s.pos + least->out * (least->depth + 1);
        // (the nose off the hull: what of it pointed in now points out)
        float into = dot(s.at.fwd, least->out);
        Vec f = unit(s.at.fwd + least->out * (0.35f - std::min(into, 0.0f) * 1.6f));
        s.at.right = unit(cross(s.at.down, f));
        s.at.down = cross(f, s.at.right);
        s.at.fwd = f;
        s.speed *= 0.6f;
        s.sway[0] += rnd(-0.06f, 0.06f), s.sway[1] += rnd(-0.04f, 0.04f), s.sway[2] += rnd(-0.14f, 0.14f), s.sway[5] -= 0.04f;
        if (s.crashed > 1 && !g_ghost && !s.safe) {
            s.crashed = 0;
            s.shield -= HIT, s.unhurt = 0, s.mult = 1;
            s.hurt = s.time;
            s.sounds |= DOGFIGHT_SOUND_HURT;
            feel(DOGFIGHT_FEEL_HURT);
            blast(s, s.pos + least->out * -4.0f, 5.0f);
        }
    }
    {
        // Where the controls throw it (SWT_DOGFIGHT_SWAY: how much, 1 = as made, 0 = none)
        static const float amount = [] {
            const char* e = getenv("SWT_DOGFIGHT_SWAY");
            return e ? std::clamp(float(atof(e)), 0.0f, 5.0f) : 1.0f;
        }();
        float push = (target - s.speed) / (SPEED_MAX - SPEED_MIN);   // + while it gathers speed
        const float to[6] = {
            c.pitch * agile * 0.022f * amount,    // nose up: the dashboard rises
            -c.yaw * agile * 0.028f * amount,     // to the right: it goes right
            -c.roll * 0.045f * amount,            // rolls further than the stars
            c.yaw * agile * 0.006f * amount,      // and slides a little towards the turn
            c.pitch * agile * 0.004f * amount,
            -push * 0.035f * amount,              // pushed back into the seat: the dashboard moves away (nearer when it slows)
        };
        // A spring with a little overshoot: quick to go, slower to settle
        static float speed_of[6] = {};
        if (s.time <= dt) memset(speed_of, 0, sizeof(speed_of));
        for (int i = 0; i < 6; i++) {
            float accel = (to[i] - s.sway[i]) * 60.0f - speed_of[i] * 11.0f;
            speed_of[i] += accel * dt;
            s.sway[i] += speed_of[i] * dt;
        }
    }
    if (c.lock && !s.lock_was && !s.over) lock(s);
    s.lock_was = c.lock;
    view_press(s, c);
    // (a braking turn counts as the hardest of manoeuvres)
    if (g_ai) pilots(s, calm, std::clamp((std::fabs(c.pitch.load()) + std::fabs(c.yaw.load())) * (s.drifting ? 2.0f : 1.0f), 0.0f, 1.0f), dt);
    if (!c.fire) s.fire_hold = false;
    cannons(s, c.fire && !s.fire_hold && s.over != DOGFIGHT_DEFEAT && !(s.stage == Sim::TITLE || s.stage == Sim::DETECTED || s.stage == Sim::COUNT), dt);
    // The friends' lines, when their moment comes
    s.voice_rest -= dt, s.message_left -= dt;
    if (s.say && (s.say_in -= dt) <= 0) {
        s.sounds |= s.say;
        s.message = s.say, s.message_left = 3;
        s.say = 0, s.voice_rest = 5;
    }
    // The shields come back when nothing has hit for a while, the slower the
    // fewer ships are left (not at all with four or fewer, so the last ones
    // fall to the hits they take) and the longer the match has lasted
    int friends = friends_left(s), foes = 0;
    for (const Ship& ship : s.ships) foes += foe(ship);
    if (s.left[0] >= 0 && friends < s.left[0] && !training) s.fell[0] = s.time;
    // The last friend has fallen: the player is told, on the view and the screen
    // (not in the tutorial: its wingman only leaves)
    if (s.left[0] > 1 && friends == 1 && foes > 0 && !s.over && !training) s.message = DOGFIGHT_ALONE, s.message_left = 4.5f, s.say = 0;
    if (s.left[1] >= 0 && foes < s.left[1]) s.fell[1] = s.time;
    s.left[0] = friends, s.left[1] = foes;
    s.regen = calm ? 1.0f : std::clamp(float(friends + foes - 4) / float(std::max(1, s.total - 4)), 0.0f, 1.0f) * std::clamp(1 - (s.fought - WANE_FROM - 5.0f * float(s.total)) / WANE_FOR, 0.0f, 1.0f);
    s.unhurt += dt;
    if (s.unhurt > SHIELD_WAIT) s.shield = std::min(1.0f, s.shield + SHIELD_BACK * s.regen * dt);
    for (Ship& ship : s.ships) {
        ship.unhurt += dt;
        if (ship.unhurt > SHIELD_WAIT) ship.shield = std::min(1.0f, ship.shield + SHIELD_BACK * s.regen * dt);
    }
    // The round goes through its stages; the run is over when the player
    // falls or the last round's last enemy does, and the next begins after a moment
    if (!s.over) {
        s.stage_time += dt;
        auto to = [&](Sim::Stage stage) { s.stage = stage, s.stage_time = 0; };
        if (training) {
            train(s, c, foes, dt);
            if (s.train_out >= 1.0f) {   // gone to black: the battle, its black lifting as after the title
                g_round = 1;
                reset();
                g_sim.ask = g_sim.train_now = false;
                g_sim.stage = Sim::TITLE, g_sim.stage_time = TITLE - TITLE_FADE, g_sim.begun = true;
                g_sim.told[0] = -1;   // (told as the black lifts, as after the title: not now as well)
                g_shown_dark = 1.0f, g_shown_told[0] = -1.0f;
                return;
            }
        } else if (s.shield <= 0.001f) {
            s.over = DOGFIGHT_DEFEAT, s.over_left = DEFEAT_TIME;
            s.shield = 0, s.target = 0, s.threat = 0, s.warning = false;
            s.say = 0;
            s.sway[0] += 0.05f, s.sway[2] += 0.12f, s.sway[5] -= 0.03f;
        } else if (!g_ai) {
            s.took += dt, s.fought += dt;
        } else if (s.stage == Sim::TITLE) {
            if (s.ask && s.stage_time >= TITLE - TITLE_FADE) s.ask = false, s.armed = false, s.accept_was = true, to(Sim::ASK);
            else if (s.train_now && s.stage_time >= TITLE - TITLE_FADE) s.train_now = false, train_begin(s);
            else if (g_menu_on && !s.begun && s.stage_time >= TITLE - TITLE_FADE) open_menu(s, false);
            else if (s.stage_time >= TITLE) to(Sim::MUSTER), s.told[0] = s.time;
        } else if (s.stage == Sim::MUSTER && s.stage_time >= s.wait) {
            to(Sim::DETECTED);
            enemy_arrives(s, 2900);
            s.sounds |= DOGFIGHT_SOUND_LOCK;
        } else if (s.stage == Sim::DETECTED) {
            if (s.told[1] < 0 && s.stage_time >= TOLD) s.told[1] = s.time;
            if (s.stage_time >= DETECTED) to(Sim::COUNT), s.sounds |= DOGFIGHT_SOUND_LOCK;
        } else if (s.stage == Sim::COUNT) {
            // (a chime for every second counted)
            if (int(s.stage_time) != int(s.stage_time - dt) && s.stage_time < COUNTDOWN) s.sounds |= DOGFIGHT_SOUND_LOCK;
            if (s.stage_time >= COUNTDOWN) {
                // The fight: every shield whole again
                to(Sim::FIGHT);
                s.shield = 1, s.fought = 0, s.total = friends + foes;
                s.shots = s.hits = 0;
                for (Ship& ship : s.ships) ship.shield = 1;
            }
        } else if (s.stage == Sim::FIGHT) {
            s.took += dt, s.fought += dt;
            if (foes == 0) {
                s.say = 0, s.voice_rest = 0;
                say(s, DOGFIGHT_VOICE_CHEER, 1.0f);
                // The round's bonus: its seconds under par, the wingmen left, the shield's pips, the accuracy
                const int r = std::clamp(g_round, 1, ROUNDS);
                const int accuracy = s.shots ? std::min(100, 100 * s.hits / s.shots) : 0;
                s.bonus[0] = int(std::max(0.0f, PAR - s.fought)) * BONUS_SECOND * r;
                s.bonus[1] = (friends - 1) * BONUS_WINGMAN * r;
                s.bonus[2] = int(std::ceil(s.shield * 4 - 0.01f)) * BONUS_PIP * r;
                s.bonus[3] = accuracy * BONUS_PERCENT * r;
                s.bonus[4] = accuracy;   // (shown with its points)
                s.score += s.bonus[0] + s.bonus[1] + s.bonus[2] + s.bonus[3];
                s.bonus_at = s.time;
                if (g_round < ROUNDS) to(Sim::CLEAR);
                else s.over = DOGFIGHT_VICTORY, s.over_left = VICTORY_TIME, s.score += BONUS_VICTORY;
            }
        } else if (s.stage == Sim::CLEAR && s.stage_time >= CLEAR) {
            to(Sim::REINFORCE);
            g_round++;
            s.before = friends, s.told[1] = -1;
            friends_arrive(s, std::max(friends_for(g_round), friends + 2));
            s.sounds |= DOGFIGHT_SOUND_LOCK;
        } else if (s.stage == Sim::REINFORCE) {
            // (there when the last of them is near the player, or has had long enough)
            bool there = true;
            for (const Ship& ship : s.ships) {
                Vec d = ship.pos + s.pos * -1;
                there &= ship.shape != &XWING || dot(d, d) < 380.0f * 380.0f;
            }
            if (there || s.stage_time > 12) {
                to(Sim::MUSTER);
                s.wait = rnd(3, 7), s.told[0] = s.time, s.side[0] = friends;
                s.sounds |= DOGFIGHT_SOUND_LOCK;
            }
        }
    } else if ((s.over_left -= dt) <= 0 || run_skipped(s, c)) {
        // The run lost or won: its initials if it is good for the records,
        // then the mode's menu (the tests: the first round again)
        if (!g_menu_on) {
            g_round = 1;
            reset();
            return;
        }
        s.quiet = true;
        load_best();
        if (g_ai && !g_ghost && s.score > g_records[RECORDS - 1].score) {
            s.stage = Sim::NAME, s.stage_time = 0, s.armed = false, s.accept_was = true;
            memcpy(s.initials, g_last_initials, 3);
            s.initial_at = 0;
        } else {
            open_menu(s, true);
        }
        menu_publish(s);
        return;
    } else if (s.over == DOGFIGHT_DEFEAT) {
        // The player's ship blows up round the eye: a few of the game's
        // explosions one after another, just ahead, that go with the ship
        const float since = DEFEAT_TIME - s.over_left;
        while (s.bursts < 5 && since >= 0.28f * float(s.bursts)) {
            blast(s, s.pos, s.bursts == 0 ? 14.0f : rnd(8.0f, 12.0f));
            s.blasts.back().riding = true;
            s.blasts.back().ride = s.bursts == 0 ? Vec{0, 0, 13} : Vec{rnd(-5, 5), rnd(-3.5f, 3.5f), rnd(8, 15)};
            s.sounds |= DOGFIGHT_SOUND_KILL;
            feel(DOGFIGHT_FEEL_DOWN);
            s.sway[0] += rnd(-0.03f, 0.03f), s.sway[2] += rnd(-0.08f, 0.08f);
            s.bursts++;
        }
    }
    for (Blast& b : s.blasts)
        if (b.riding) b.pos = s.pos + s.at.right * b.ride.x + s.at.down * b.ride.y + s.at.fwd * b.ride.z;
    // What the view does meanwhile: a red flash at the first blast, then it goes to black
    {
        const float since = s.over == DOGFIGHT_DEFEAT ? DEFEAT_TIME - s.over_left : -1;
        // (a hit that does not bring the ship down: a fainter, shorter one)
        const float struck = 0.4f * std::clamp(1 - float(s.time - s.hurt) / 0.22f, 0.0f, 1.0f);
        g_shown_flash = since < 0 ? struck : std::clamp(1 - since / 0.5f, 0.0f, 1.0f);
        float dark = since < 0 ? 0.0f : std::clamp((since - 1.0f) / 1.3f, 0.0f, 1.0f);
        // The opening: black, the title coming and going over it, then the view
        const bool title = calm && s.stage == Sim::TITLE;
        if (title) dark = std::clamp((TITLE - s.stage_time) / TITLE_FADE, 0.0f, 1.0f);
        if (s.stage == Sim::ASK || s.stage >= Sim::MENU) dark = 1.0f;   // (the step it begins on: black too, not a frame of the scene)
        // (the stage now: on the step the tutorial begins `training` is still false, and a frame of the scene showed)
        if (s.stage == Sim::TRAIN) dark = std::max({dark, s.fade / TITLE_FADE, std::clamp(s.train_out, 0.0f, 1.0f)});   // (the black lifting, and going down at the end)
        // (stored once: the HUD reads it on another thread, and a 0 stored for
        // a moment before the opening's 1 showed the scene through the black)
        g_shown_dark = dark;
        g_shown_title = title ? std::min(std::clamp((s.stage_time - 0.4f) / 0.6f, 0.0f, 1.0f), std::clamp((TITLE - TITLE_FADE - s.stage_time) / 0.6f, 0.0f, 1.0f)) : 0.0f;   // (gone before the black is)
    }
    for (Blast& b : s.blasts) b.frame += 45.0f * dt;   // the fireball: a second
    s.blasts.erase(std::remove_if(s.blasts.begin(), s.blasts.end(), [](const Blast& b) { return b.frame > 46.0f; }), s.blasts.end());
    g_shown_ships = int(s.ships.size()), g_shown_kills = s.kills;
    g_shown_speed = s.speed, g_shown_throttle = s.throttle;
    g_shown_locked = s.target != 0;
    g_shown_message = s.message_left > 0 ? s.message : 0;
    g_shown_push = s.push, g_shown_charge = s.charge, g_shown_heat = s.heat, g_shown_hot = s.hot, g_shown_drifting = s.drifting;
    g_shown_shield = std::max(0.0f, s.shield), g_shown_warning = s.warning;
    g_shown_round = std::clamp(g_round, 1, ROUNDS);
    for (int k = 0; k < 2; k++) g_shown_told[k] = s.told[k] < 0 ? -1.0f : float(s.time - s.told[k]), g_shown_side[k] = s.side[k];
    g_shown_count = calm && s.stage == Sim::COUNT ? COUNTDOWN - s.stage_time : -1.0f;
    g_shown_banner = !calm ? 0 : s.stage == Sim::DETECTED ? DOGFIGHT_BANNER_ENEMIES : s.stage == Sim::CLEAR ? DOGFIGHT_BANNER_CLEAR : s.stage == Sim::REINFORCE ? DOGFIGHT_BANNER_REINFORCEMENTS : 0;
    // The run over: its score against the best (saved at once)
    if (s.over && !s.score_kept) {
        s.score_kept = true;
        load_best();
        g_shown_new_best = 0;
        if (g_ai && !g_ghost && s.score > g_best) g_shown_new_best = 1;   // (saved with its initials: NAME)
    }
    g_shown_score = s.score, g_shown_mult = s.mult, g_shown_gained = s.gained;
    g_shown_gained_age = float(s.time - s.gained_at);
    for (int k = 0; k < 5; k++) g_shown_bonus[k] = s.bonus[k];
    g_shown_bonus_age = s.time - s.bonus_at < 30 ? float(s.time - s.bonus_at) : -1.0f;
    // (shot down: once its own blasts are heard, the battle goes on unheard and the music stops)
    g_shown_hush = s.over == DOGFIGHT_DEFEAT && DEFEAT_TIME - s.over_left >= 1.5f;
    if (g_shown_hush) s.sounds = 0;
    // The music: a piece for each round of the battle (the next begins with
    // the reinforcements: the last fades out over the end of ROUND CLEAR);
    // the tutorial and the rest: the stage's own
    const bool battle = s.stage <= Sim::REINFORCE && (s.begun || !g_menu_on);
    g_shown_song = battle ? std::clamp(g_round, 1, ROUNDS) : 0;
    g_shown_music = battle && s.stage == Sim::CLEAR && !s.over ? std::clamp((CLEAR - s.stage_time) / MUSIC_FADE, 0.0f, 1.0f) : 1.0f;
    g_shown_result = s.over, g_shown_friends = calm && s.stage == Sim::REINFORCE ? s.before : friends, g_shown_foes = foes, g_shown_took = s.took;
    float target_shield = -1;
    for (const Ship& ship : s.ships)
        if (s.target && ship.id == s.target) target_shield = std::max(0.0f, ship.shield);
    g_shown_target_shield = target_shield;
    float nearest = 0;
    for (const Ship& ship : s.ships) {
        Vec d = ship.pos + s.pos * -1;
        float dist = std::sqrt(dot(d, d));
        if (nearest == 0 || dist < nearest) nearest = dist;
    }
    g_shown_nearest = nearest;
}

}  // namespace

void dogfight_reset() {
    dogfight_cockpit_load("models/cockpit");
    g_seed = g_first_seed;   // (the first match always the same; the ones after it as they fall)
    g_round = 1;
    g_title = true;
    load_best();
    reset();
}
void dogfight_step(float dt) { step(dt); }
float dogfight_speed() { return g_shown_speed; }
float dogfight_throttle() { return g_shown_throttle; }
float dogfight_speed_part() { return std::clamp((g_shown_speed - SPEED_MIN) / (SPEED_MAX - SPEED_MIN), 0.0f, 1.0f); }
float dogfight_push() { return g_shown_push; }
int dogfight_message() { return g_shown_message; }
float dogfight_charge() { return g_shown_charge; }
float dogfight_heat() { return g_shown_heat; }
bool dogfight_overheated() { return g_shown_hot; }
int dogfight_ships() { return g_shown_ships; }
int dogfight_kills() { return g_shown_kills; }
int dogfight_round() { return g_shown_round; }
int dogfight_rounds() { return ROUNDS; }
bool dogfight_locked() { return g_shown_locked; }
float dogfight_shield() { return g_shown_shield; }
bool dogfight_warning() { return g_shown_warning; }
int dogfight_result() { return g_shown_result; }
int dogfight_left(bool foes) { return foes ? g_shown_foes : g_shown_friends; }
float dogfight_target_shield() { return g_shown_target_shield; }
float dogfight_took() { return g_shown_took; }
float dogfight_told(bool foes) { return g_shown_told[foes ? 1 : 0]; }
float dogfight_countdown() { return g_shown_count; }
int dogfight_banner() { return g_shown_banner; }
float dogfight_title() { return g_shown_title; }
int dogfight_score() { return g_shown_score; }
int dogfight_multiplier() { return g_shown_mult; }
int dogfight_gained(float* age) {
    if (age) *age = g_shown_gained_age;
    return g_shown_gained;
}
float dogfight_bonus(int* lines) {
    for (int k = 0; k < 5; k++) lines[k] = g_shown_bonus[k];
    return g_shown_bonus_age;
}
int dogfight_best_score() {
    load_best();
    return g_best;
}
bool dogfight_new_best() { return g_shown_new_best != 0; }
const char* dogfight_rank(int score) {
    static const char* const names[4] = {"CADET", "PILOT", "ACE", "ROGUE LEADER"};
    int k = 0;
    for (int i = 0; i < 4; i++)
        if (score >= RANK_FROM[i]) k = i;
    return names[k];
}
bool dogfight_opening() { return g_shown_dark >= 1.0f && g_shown_result == 0; }   // (the title, the question, the menus: no music, only in the flight)
float dogfight_turn_hint() { return g_shown_tail_hint; }
int dogfight_ask() { return g_shown_ask; }
int dogfight_focus() { return g_shown_focus; }
bool dogfight_focus_area(int* box) {
    for (int k = 0; k < 4; k++) box[k] = g_shown_area[k];
    return g_shown_focus >= 0 && box[2] > box[0] && dogfight_cockpit_on();
}
int dogfight_step_shown(float* time, float* progress, float* done, float* retry) {
    if (time) *time = g_shown_step_time;
    if (progress) *progress = g_shown_step_progress;
    if (done) *done = g_shown_step_done;
    if (retry) *retry = g_shown_retry;
    return g_shown_step;
}
void dogfight_tutorial_next() { g_tutorial_next = 1; }
void dogfight_repeat_tutorial() { g_tutorial_again = true; }
bool dogfight_flying() { return g_dogfight == 2; }
void dogfight_test_cockpit(bool on) { g_test_cockpit = on; }
void dogfight_set_menu(bool on) { g_menu_on = on; }
bool dogfight_hush() { return g_shown_hush; }
int dogfight_song() { return g_shown_song; }
float dogfight_music_level() { return g_shown_music; }
bool dogfight_take_menu() { return g_to_menu.exchange(false); }
bool dogfight_take_controls() { return g_to_controls.exchange(false); }
int dogfight_screen(int* choice, char* initials, int* letter, int* place) {
    const int name = g_shown_name;
    if (choice) *choice = g_shown_menu;
    if (initials) initials[0] = char(name & 0xFF), initials[1] = char(name >> 8 & 0xFF), initials[2] = char(name >> 16 & 0xFF), initials[3] = 0;
    if (letter) *letter = name >> 24 & 0xFF;
    if (place) *place = g_shown_place;
    return g_shown_screen;
}
int dogfight_record(int k, char* initials) {
    const int name = g_shown_rec_name[k];
    if (initials) initials[0] = char(name & 0xFF), initials[1] = char(name >> 8 & 0xFF), initials[2] = char(name >> 16 & 0xFF), initials[3] = 0;
    return g_shown_rec_score[k];
}
void dogfight_set_tutorial(bool on) { g_tutorial_next = on ? 0 : -1; }
int dogfight_side(bool foes) { return g_shown_side[foes ? 1 : 0]; }
float dogfight_flash() { return g_shown_flash; }
float dogfight_dark() { return g_shown_dark; }
void dogfight_set_ai(bool on) { g_ai = on; }
void dogfight_set_ghost(bool on, uint32_t seed) { g_ghost = on, g_first_seed = seed ? seed : 0x5EED1234; }
int dogfight_take_feel() { return g_feel.exchange(0); }
bool dogfight_drifting() { return g_shown_drifting; }
int dogfight_take_sounds() {
    int s = g_sim.sounds;
    g_sim.sounds = 0;
    return s;
}
float dogfight_nearest() { return g_shown_nearest; }

// The locked enemy on the view: corner brackets round it, and an arrow
// towards it near the middle when it is out of a 4:3 view or behind. Drawn
// a hand's width from the eye (view space: x right, y up, -z ahead), over
// the cockpit, as a sight on the pilot's visor would be
static void target_marks(R3DNativeScene& scene, const Sim& s, Vec cam) {
    const float D = 0.2f;
    const uint32_t YELLOW = 0xFF30E0F0u, RED = 0xFF2840FFu, ORANGE = 0xFF1080FFu;
    // A line between two points of view space, `wide` across, flat to the eye
    auto line = [&](Vec a, Vec b, float wide, uint32_t color) {
        Vec side = unit(cross(b + a * -1, a + b)) * (wide * 0.5f);
        const Vec q[6] = {a + side, b + side, b + side * -1, a + side, b + side * -1, a + side * -1};
        for (const Vec& p : q) {
            R3DNativeScene::Vertex v;
            v.pos[0] = p.x, v.pos[1] = p.y, v.pos[2] = p.z;
            v.color = color;
            scene.marks.push_back(v);
        }
    };
    // An arrow at `ring` (radians from the middle) towards where (right, up) says
    auto arrow = [&](float right, float up, float ring, bool shown, uint32_t color, Vec* middle, float* length) {
        float len = std::sqrt(right * right + up * up);
        float ex = len > 1e-4f ? right / len : 0, ey = len > 1e-4f ? up / len : 1;
        const float size = shown ? D * 0.022f : 0, wide = shown ? D * 0.004f : 0;
        Vec p{D * std::sin(ring) * ex, D * std::sin(ring) * ey, -D * std::cos(ring)};
        Vec e{ex, ey, 0}, side{-ey, ex, 0};
        Vec tip = p + e * size;
        line(tip, p + e * (-size * 0.4f) + side * (size * 0.8f), wide, color);
        line(tip, p + e * (-size * 0.4f) + side * (-size * 0.8f), wide, color);
        if (middle) *middle = p + e * (-size * 2.4f);
        if (length) *length = size;
    };
    // Corner brackets round a ship (a direction from the eye, 1 long, and how
    // big it looks: radians); returns their half size
    auto brackets = [&](float right, float up, float ahead, float looks, bool shown, uint32_t color) {
        Vec v{right, up, -ahead};
        Vec r = unit(Vec{1, 0, 0} + v * -v.x);
        Vec u = cross(r, v) * -1;
        if (u.y < 0) u = u * -1;
        float half = D * std::max(looks, 0.014f);
        float arm = shown ? half * 0.45f : 0, wide = shown ? D * 0.0018f : 0;
        Vec c = shown ? v * D : Vec{0, 0, -D};
        for (int k = 0; k < 4; k++) {
            float sx = k & 1 ? 1.0f : -1.0f, sy = k & 2 ? 1.0f : -1.0f;
            Vec corner = c + r * (sx * half) + u * (sy * half);
            line(corner, corner + r * (-sx * arm), wide, color);
            line(corner, corner + u * (-sy * arm), wide, color);
        }
        return half;
    };
    // A ship's shield over its brackets (`half`: their half size): four pips, the ones it has left lit
    auto pips = [&](float right, float up, float ahead, float half, float shield, bool shown, uint32_t color) {
        const int left = int(std::ceil(shield * 4 - 0.01f));
        Vec mid = Vec{right, up, -ahead} * D + Vec{0, half + D * 0.005f, 0};
        const float pip = half * 2 / 4;
        for (int k = 0; k < 4; k++) {
            float x0 = mid.x - half + pip * float(k) + pip * 0.12f, x1 = x0 + pip * 0.76f;
            bool lit = k < left;
            line(Vec{x0, mid.y, mid.z}, Vec{shown ? x1 : x0, mid.y, mid.z}, !shown ? 0 : lit ? D * 0.0032f : D * 0.0009f, lit ? color : 0xFF2090A0u);
        }
    };
    // The one attacking: orange brackets round it, or when it is out of view
    // an orange arrow, farther out than the locked one's (always drawn, with
    // no size when not shown). The locked one's own marks say it when it is both
    {
        const Ship* threat = nullptr;
        for (const Ship& o : s.ships)
            if (s.threat && o.id == s.threat) threat = &o;
        float right = 0, up = 1, ahead = 1, looks = 0;
        bool shown = false, framed = false;
        if (threat) {
            Vec d = threat->pos + cam * -1;
            float dist = std::max(std::sqrt(dot(d, d)), 1e-3f);
            ahead = dot(d, s.at.fwd) / dist, right = dot(d, s.at.right) / dist, up = -dot(d, s.at.down) / dist;
            looks = threat->shape->radius * 1.8f / dist;
            shown = ahead <= 0.05f || std::fabs(right / ahead) > 0.58f || std::fabs(up / ahead) > 0.40f;
            framed = ahead > 0.05f && threat->id != s.target;
            // (blinking while it is the locked one too: the yellow arrow says the rest)
            if (shown && threat->id == s.target) shown = std::fmod(s.time, 0.4) < 0.25;
        }
        arrow(right, up, 0.27f, shown, ORANGE, nullptr, nullptr);
        float half = brackets(right, up, ahead, looks, framed, ORANGE);
        pips(right, up, ahead, half, threat ? threat->shield : 0, framed, ORANGE);
    }
    // The player's ship is hit: its shield, four pips in red, shows a moment
    // under the middle of the view and then flies, shrinking, to where the
    // shield is always shown (the cockpit's screen, or the 2D HUD's corner):
    // where to look. Four lines, there with no size the rest of the time
    {
        const float since = float(s.time - s.hurt);
        const bool shown = since < 0.95f && !s.over;
        const float go = std::clamp((since - 0.4f) / 0.55f, 0.0f, 1.0f), ease = go * go * (3 - 2 * go);
        Vec from{0, -D * 0.075f, -D}, to{-D * 0.40f, -D * 0.30f, -D};
        float screen[3];
        if (dogfight_cockpit_screen(screen) && screen[2] < -1e-3f) to = Vec{screen[0], screen[1], screen[2]} * (D / -screen[2]);
        const Vec at = from + (to + from * -1) * ease;
        const float half = D * 0.034f * (1 - 0.65f * ease), pip = half * 2 / 4;
        const int left = int(std::ceil(s.shield * 4 - 0.01f));
        for (int k = 0; k < 4; k++) {
            float x0 = at.x - half + pip * float(k) + pip * 0.12f, x1 = x0 + pip * 0.76f;
            bool lit = k < left;
            // (the one just lost blinks white before it goes faint)
            bool lost = k == left && since < 0.4f && std::fmod(since, 0.14f) < 0.08f;
            line(Vec{x0, at.y, at.z}, Vec{shown ? x1 : x0, at.y, at.z}, !shown ? 0 : (lit || lost ? D * 0.0045f : D * 0.0012f) * (1 - 0.6f * ease),
                 lost ? 0xFFFFFFFFu : lit ? RED : 0xFF2090A0u);
        }
    }
    // The help with the aim has an enemy: a small diamond where the bolts
    // will go (its meeting point), red once they do. Four lines, there with
    // no size the rest of the time
    {
        Vec d = s.aim_at + cam * -1;
        float dist = std::sqrt(dot(d, d));
        const float ahead = dist > 1 ? dot(d, s.at.fwd) / dist : 0;
        const bool shown = s.aim && !s.over && ahead > 0.1f;
        Vec c = shown ? Vec{dot(d, s.at.right) / dist, -dot(d, s.at.down) / dist, -ahead} * (D / ahead) : Vec{0, 0, -D};
        const float r = shown ? D * 0.006f : 0;
        const bool on = s.aim_off < AIM_CONE * aim_help();
        const Vec e[4] = {c + Vec{r, 0, 0}, c + Vec{0, r, 0}, c + Vec{-r, 0, 0}, c + Vec{0, -r, 0}};
        for (int k = 0; k < 4; k++) line(e[k], e[(k + 1) & 3], shown ? D * (on ? 0.0022f : 0.0014f) : 0, on ? RED : YELLOW);
    }
    // A fighter has fallen: for a moment, high on the view, the fighters left
    // on each side (the friends' in green, the enemy's in red), the figure
    // that changed blinking. Two figures a side: 29 lines, there with no size the rest of the time
    {
        static const uint8_t strokes[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};   // bit 0 the top, then clockwise, bit 6 the middle
        const uint32_t GREEN = 0xFF50FF60u, WHITE = 0xFFFFFFFFu;
        const float since[2] = {float(s.time - s.fell[0]), float(s.time - s.fell[1])};
        const bool shown = !s.over && std::min(since[0], since[1]) < 2.5f;
        const float high = D * 0.034f, across = high * 0.55f, y = D * 0.30f;
        for (int k = 0; k < 2; k++) {
            const bool news = since[k] < 2.5f;
            const bool lit = shown && (!news || std::fmod(since[k], 0.3f) < 0.19f);
            const float grow = news ? 1.0f + 0.6f * std::max(0.0f, 1 - since[k] / 0.5f) : 1.0f;
            const int left = std::clamp(s.left[k], 0, 99);
            const float h2 = high * 0.5f * grow, w2 = across * 0.5f * grow;
            for (int digit = 0; digit < 2; digit++) {   // the tens (none under ten), then the units
                // (the friends' end at the middle's left, the enemy's begin at its right)
                const float slot = left >= 10 ? (k ? float(digit) : float(digit) - 1.0f) : (k ? 0.0f : -0.0f);
                const float cx = (k ? 1.0f : -1.0f) * high * 0.75f + slot * across * 1.35f * grow;
                const float x0 = cx - w2, x1 = cx + w2, y1 = y + h2, y0 = y - h2;
                const float seg[7][4] = {{x0, y1, x1, y1}, {x1, y1, x1, y}, {x1, y, x1, y0}, {x0, y0, x1, y0}, {x0, y, x0, y0}, {x0, y1, x0, y}, {x0, y, x1, y}};
                const bool there = lit && (digit == 1 || left >= 10);
                const uint8_t figure = there ? strokes[digit ? left % 10 : left / 10] : 0;
                for (int j = 0; j < 7; j++) {
                    bool is = figure >> j & 1;
                    line(Vec{seg[j][0], seg[j][1], -D}, Vec{is ? seg[j][2] : seg[j][0], is ? seg[j][3] : seg[j][1], -D}, is ? D * (news ? 0.0042f : 0.003f) : 0, news && since[k] < 0.5f ? WHITE : k ? RED : GREEN);
                }
            }
        }
        line(Vec{shown ? -high * 0.2f : 0, y, -D}, Vec{shown ? high * 0.2f : 0, y, -D}, shown ? D * 0.0022f : 0, 0xFF2090A0u);
    }
    const Ship* ship = nullptr;
    for (const Ship& o : s.ships)
        if (o.id == s.target) ship = &o;
    if (!s.target || !ship) return;
    Vec d = ship->pos + cam * -1;
    float dist = std::sqrt(dot(d, d));
    if (dist < 1e-3f) return;
    const float right = dot(d, s.at.right) / dist, up = -dot(d, s.at.down) / dist, ahead = dot(d, s.at.fwd) / dist;
    // Always the same number of triangles (the display goes from one frame's
    // to the next's): what is not shown is drawn with no size
    const bool front = ahead > 0.05f;
    float bracket = 0;   // its half size
    {
        // on it: the cannons are turned on it (the help with the aim)
        float looks = std::max(ship->shape->radius * 1.8f / dist, 0.014f);
        bool on = front && s.aim == ship->id && s.aim_off < AIM_CONE * aim_help();
        bracket = brackets(right, up, ahead, looks, front, on ? RED : YELLOW);
        pips(right, up, ahead, bracket, ship->shield, front, YELLOW);
    }
    {
        const bool out = !front || std::fabs(right / ahead) > 0.58f || std::fabs(up / ahead) > 0.40f;
        Vec inside;
        arrow(right, up, 0.20f, out, YELLOW, &inside, nullptr);
        // Its distance in small figures: inside the arrow, or under the
        // bracket when there is no arrow. Seven strokes a figure, four
        // figures, so their number never changes either
        const float high = D * 0.011f, across = high * 0.55f, gap = high * 0.35f;
        Vec at = out ? inside : front ? Vec{right, up, -ahead} * D + Vec{0, -(bracket + high * 1.6f), 0} : Vec{0, 0, -D};
        char digits[8];
        int n = snprintf(digits, sizeof(digits), "%d", std::clamp(int(dist + 0.5f), 0, 9999));
        static const uint8_t strokes[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};   // bit 0 the top, then clockwise, bit 6 the middle
        const uint32_t FAINT = 0xFF2090A0u;
        const bool shown = out || front;
        for (int k = 0; k < 4; k++) {
            uint8_t lit = shown && k < n ? strokes[digits[k] - '0'] : 0;
            float x0 = at.x + (float(k) - float(n) * 0.5f) * (across + gap) + gap * 0.5f, x1 = x0 + across;
            float y1 = at.y + high * 0.5f, ym = at.y, y0 = at.y - high * 0.5f;
            const float seg[7][4] = {{x0, y1, x1, y1}, {x1, y1, x1, ym}, {x1, ym, x1, y0}, {x0, y0, x1, y0}, {x0, ym, x0, y0}, {x0, y1, x0, ym}, {x0, ym, x1, ym}};
            for (int j = 0; j < 7; j++) {
                bool is = lit >> j & 1;
                line(Vec{seg[j][0], seg[j][1], at.z}, Vec{is ? seg[j][2] : seg[j][0], is ? seg[j][3] : seg[j][1], at.z}, is ? D * 0.0014f : 0, FAINT);
            }
        }
    }
}

std::shared_ptr<const R3DNativeScene> dogfight_scene() {
    auto scene = std::make_shared<R3DNativeScene>();
    const Sim& s = g_sim;
    // With the cockpit hidden the view is bare, as the arcade's: nothing of
    // the player's ship shows. SWT_DOGFIGHT_EYE=right,up,forward (units from
    // the model's origin) draws the game's X-wing round the camera instead,
    // the eye there, so its nose and cannons show ahead
    static const struct Eye {
        bool ship = false;
        float right = 0, up = 1.0f, fwd = -1.0f;
        Eye() {
            const char* e = getenv("SWT_DOGFIGHT_EYE");
            float r, u, f;
            if (e && sscanf(e, "%f,%f,%f", &r, &u, &f) == 3) ship = true, right = r, up = u, fwd = f;
        }
    } eye;
    Vec cam = s.pos + s.at.right * eye.right + s.at.down * -eye.up + s.at.fwd * eye.fwd;
    scene->cam_pos[0] = cam.x, scene->cam_pos[1] = cam.y, scene->cam_pos[2] = cam.z;
    // (a cockpit of the user's takes the place of the game's ship round the camera)
    if (dogfight_cockpit_on()) {
        std::vector<DogfightContact> contacts;
        for (const Ship& ship : s.ships) {
            Vec d = ship.pos + s.pos * -1;
            DogfightContact c;
            c.right = dot(d, s.at.right), c.up = -dot(d, s.at.down), c.ahead = dot(d, s.at.fwd);
            c.nose[0] = dot(ship.at.fwd, s.at.right), c.nose[1] = -dot(ship.at.fwd, s.at.down), c.nose[2] = dot(ship.at.fwd, s.at.fwd);
            c.kind = ship.shape == &DESTROYER ? DogfightContact::CAPITAL : foe(ship) ? DogfightContact::FOE : DogfightContact::FRIEND;
            c.locked = ship.id == s.target;
            c.attacking = foe(ship) && ship.ai.aimed > 0;
            c.threat = ship.id == s.threat;
            contacts.push_back(c);
        }
        // The battle's up (the world's y points down)
        const float level_up[3] = {-s.at.right.y, s.at.down.y, -s.at.fwd.y};
        dogfight_cockpit_add(*scene, s.time, s.sway, contacts, level_up);
        // The view opens a little while the engines push and closes while they hold back
        if (scene->fov > 0) scene->fov += 4.0f * s.surge;
        // What the tutorial shows of the cockpit, as the HUD's pixels: the
        // scene's vertical field of view, the 4:3 HUD as wide as the game's
        // own 496 x 384 frustum (r3d_scene.cpp keeps its shape)
        int area[4] = {0, 0, -1, -1};
        float pts[8 * 3];
        if (const int n = dogfight_cockpit_points(*scene, g_shown_focus, pts); n > 0 && scene->fov > 1) {
            const float tv = std::tan(scene->fov * 3.14159265f / 360.0f), th = tv * (496.0f / 384.0f);
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (int i = 0; i < n; i++) {
                const float* q = pts + i * 3;
                if (q[2] > -1e-3f) continue;
                const float x = 248.0f + q[0] / -q[2] / th * 248.0f, y = 192.0f - q[1] / -q[2] / tv * 192.0f;
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            }
            if (x1 > x0) area[0] = int(x0), area[1] = int(y0), area[2] = int(x1 + 1), area[3] = int(y1 + 1);
        }
        for (int k = 0; k < 4; k++) g_shown_area[k] = area[k];
    }
    else if (eye.ship) {
        R3DNativeScene::Item it;
        it.count = XWING.count;
        memcpy(it.models, XWING.models, sizeof(it.models));
        const Vec cols[4] = {s.at.right * -1, s.at.down * -1, s.at.fwd, s.pos};
        for (int c = 0; c < 4; c++) it.m[c * 4] = cols[c].x, it.m[c * 4 + 1] = cols[c].y, it.m[c * 4 + 2] = cols[c].z;
        it.m[15] = 1;
        it.key = 0xFFFF;
        scene->items.push_back(it);
    }
    target_marks(*scene, s, cam);
    const Vec axes[3] = {s.at.right, s.at.down, s.at.fwd};
    for (int i = 0; i < 3; i++) scene->cam_axes[i * 3] = axes[i].x, scene->cam_axes[i * 3 + 1] = axes[i].y, scene->cam_axes[i * 3 + 2] = axes[i].z;
    for (const Ship& ship : s.ships) {
        R3DNativeScene::Item it;
        it.count = ship.shape->count;
        memcpy(it.models, ship.shape->models, sizeof(it.models));
        // The game's models have y up and x to the left (seen in flight: with
        // y down the capital ships hung from their bridges)
        const Vec cols[4] = {ship.at.right * -1, ship.at.down * -1, ship.at.fwd, ship.pos};
        for (int c = 0; c < 4; c++) it.m[c * 4] = cols[c].x, it.m[c * 4 + 1] = cols[c].y, it.m[c * 4 + 2] = cols[c].z;
        it.m[15] = 1;
        it.key = ship.id;
        scene->items.push_back(it);
        // The glow of its engines, as the game draws it in Yavin: a small model
        // of its own behind each of an X-wing's four, and one behind each of a
        // capital ship's three (where the game puts them from the ship's
        // origin, in the model's axes: read from F9 snapshots of the stage)
        static const float xwing_engines[4][3] = {{1.425f, 0.775f, -5.93f}, {-1.425f, 0.775f, -5.93f}, {1.425f, -0.775f, -5.93f}, {-1.425f, -0.775f, -5.93f}};
        static const float destroyer_engines[3][3] = {{-200, -47.152f, 0}, {0, -47.152f, 0}, {200, -47.152f, 0}};
        const bool xwing = ship.shape == &XWING, big = ship.shape == &DESTROYER;
        for (int k = 0; k < (xwing ? 4 : big ? 3 : 0); k++) {
            const float* o = xwing ? xwing_engines[k] : destroyer_engines[k];
            R3DNativeScene::Item glow = it;
            glow.count = 1;
            glow.models[0] = xwing ? XWING_GLOW : DESTROYER_GLOW;
            Vec at = ship.pos + cols[0] * o[0] + cols[1] * o[1] + cols[2] * o[2];
            glow.m[12] = at.x, glow.m[13] = at.y, glow.m[14] = at.z;
            glow.key = 0x40000000u | ship.id << 3 | uint32_t(k);
            scene->items.push_back(glow);
        }
    }
    for (const Bolt& b : s.bolts) {
        if (b.flown <= 0) continue;   // (fired this instant)
        R3DNativeScene::Beam beam;
        Vec tail = b.pos + unit(b.vel) * -std::min(BOLT_LENGTH, b.flown);
        beam.a[0] = tail.x, beam.a[1] = tail.y, beam.a[2] = tail.z;
        beam.b[0] = b.pos.x, beam.b[1] = b.pos.y, beam.b[2] = b.pos.z;
        beam.key = b.id;
        if (b.foe) beam.color = 0xFF30FF28u;   // the green of the Empire's
        scene->beams.push_back(beam);
    }
    // Dust of space going by: a mote in each cell of a lattice round the ship
    // (the same ones wherever it is seen from), each a faint streak as long
    // as the ship's speed makes it. It tells how fast the ship goes
    {
        const float cell = 45;
        const int reach = 3;
        const int cx = int(std::floor(cam.x / cell)), cy = int(std::floor(cam.y / cell)), cz = int(std::floor(cam.z / cell));
        const Vec trail = s.at.fwd * (s.speed * 0.035f);
        const float glow = 0.35f + 0.65f * std::clamp((s.speed - SPEED_MIN) / (SPEED_MAX - SPEED_MIN), 0.0f, 1.0f);
        for (int x = cx - reach; x <= cx + reach; x++)
            for (int y = cy - reach; y <= cy + reach; y++)
                for (int z = cz - reach; z <= cz + reach; z++) {
                    uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u;
                    h ^= h >> 13, h *= 0x5BD1E995u, h ^= h >> 15;
                    Vec p{(float(x) + float(h & 255) / 256.0f) * cell, (float(y) + float(h >> 8 & 255) / 256.0f) * cell, (float(z) + float(h >> 16 & 255) / 256.0f) * cell};
                    Vec d = p + cam * -1;
                    float far = std::sqrt(dot(d, d)) / (cell * float(reach));
                    if (far >= 1 || far < 0.04f) continue;   // (fading out at the lattice's edge; none in the cockpit)
                    R3DNativeScene::Beam beam;
                    Vec tail = p + trail;
                    beam.a[0] = tail.x, beam.a[1] = tail.y, beam.a[2] = tail.z;
                    beam.b[0] = p.x, beam.b[1] = p.y, beam.b[2] = p.z;
                    beam.width = 0.05f, beam.least = 0.0008f;
                    beam.plain = true;
                    uint32_t grey = uint32_t(150.0f * glow * (1 - far) * (1 - far));
                    beam.color = 0xFF000000u | grey | grey << 8 | std::min(255u, grey + grey / 6) << 16;
                    beam.key = 0x800000u | (h & 0x7FFFFFu);
                    scene->beams.push_back(beam);
                }
    }
    for (const Blast& b : s.blasts) {
        R3DNativeScene::Blast o;
        o.pos[0] = b.pos.x, o.pos[1] = b.pos.y, o.pos[2] = b.pos.z;
        o.radius = b.radius;
        o.frame = int(b.frame);
        scene->blasts.push_back(o);
    }
    return scene;
}
