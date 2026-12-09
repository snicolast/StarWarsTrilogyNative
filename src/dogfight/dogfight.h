// DOGFIGHT (extra mode, a preview): the player flies an X-wing in first
// person. The game only sets the stage: it is run, unseen, to Yavin's first
// phase and stands still there, so its textures, models and viewports are
// loaded; from then on the scene is the PC's own (R3DNativeScene: the game's
// models where this simulation puts them, seen by its camera), a frame every
// 1/60 s published as the game's would be.
//
// The mode is a last man standing: a few X-wings (the player's one of them)
// against more TIE fighters, each with a pilot of its own and the same shield, which
// comes back more slowly as ships fall and not at all for the last few. The
// side with a ship left wins; the player's fall ends it. With it: the
// X-wing's four cannons, a braking turn, and a target lock (a bracket round
// the enemy taken, or an arrow to it when out of view: R3DNativeScene::marks).
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include "../video/r3d_state.h"

// 0 off, 1 asked for (the game is on its way to the stage, unseen), 2 flying
extern std::atomic<int> g_dogfight;

// The controls, each -1..1 (window thread; the game thread reads them)
struct DogfightControls {
    std::atomic<float> pitch{0};      // + nose up
    std::atomic<float> yaw{0};        // + to the right
    std::atomic<float> roll{0};       // + right wing down
    std::atomic<float> throttle{0};   // + faster, - slower (a rate), unless `absolute`
    std::atomic<bool> absolute{false};   // a throttle lever: `throttle` is its position, 0..1
    std::atomic<bool> fire{false};       // the cannons, while held
    // The braking turn, while held: the engines cut, the ship slows fast and
    // turns near twice as tight, while its charge lasts
    std::atomic<bool> drift{false};
    std::atomic<bool> view{false};       // each press shows or hides the cockpit (hidden: the view of the arcade game, the ship's nose and a 2D HUD)
    std::atomic<bool> lock{false};       // the target lock: each press takes the next enemy, from the nearest the nose outwards
    // What the help on the screen shows: a pad's buttons (the last thing
    // touched was a pad: its sticks or buttons; a key or the mouse, the keys),
    // and that pad's as a PlayStation pad has them (cross, square, L2...)
    // (app_input.cpp, at every poll; the menu's own choice when the mode begins)
    std::atomic<bool> pad{false};
    std::atomic<bool> playstation{false};
    // ... or a flight stick's (a plain joystick, or a device of the player's
    // own axes and buttons: OPTIONS > CONTROLS > DOGFIGHT), named as
    // dogfight_prompts(true) has them
    std::atomic<bool> stick{false};
    // The question before the flight (PLAY THE TUTORIAL?): the left stick or
    // the arrow keys alone (-1..1; + right, + down), and accept (A, the
    // trigger, the mouse's button, Space or Enter), while held
    std::atomic<float> nav_x{0}, nav_y{0};
    std::atomic<bool> accept{false};
    // ... and back (B, Backspace): out of the question to the mode's menu, out of the records
    std::atomic<bool> back{false};
};
extern DogfightControls g_dogfight_controls;

// The help's words for the controls that are not a pad's (the tutorial's
// cards, the braking turn's hint): the keys', and a flight stick's, as the
// player set them (OPTIONS > CONTROLS > DOGFIGHT; app_input.cpp sets them,
// any thread reads them). Each is part of a line, its buttons and keys in
// braces as the HUD draws them: "{CLICK} OR {SPACE}", "{BUTTON 0}", "MOVE {STICK}"
struct DogfightPrompts {
    std::string steer = "{ARROWS} OR THE MOUSE", roll = "HOLD {A} OR {D}", faster = "HOLD {W}", slower = "HOLD {S}";
    std::string fire = "{CLICK} OR {SPACE}", lock = "{R-CLICK} OR {T}", lock_short = "{T}", view = "{C}", brake = "{SHIFT}";
    std::string accept = "{SPACE}";
    bool operator==(const DogfightPrompts&) const = default;
};
void dogfight_set_prompts(const DogfightPrompts& keys, const DogfightPrompts& stick);
DogfightPrompts dogfight_prompts(bool stick);

// The simulation itself (game thread): reset to the start of a flight, a step
// of dt seconds with the controls as they are, and the scene as it stands
void dogfight_reset();
void dogfight_step(float dt);
std::shared_ptr<const R3DNativeScene> dogfight_scene();
// Its numbers, for the screen and the tests: speed (units a second), throttle 0..1
float dogfight_speed();
float dogfight_throttle();
// The speed between the slowest and the fastest the throttle gives, 0..1: it
// follows the throttle with the ship's inertia
float dogfight_speed_part();
// How hard the engines push towards the speed the throttle asks for: -1
// (holding back) .. 1 (full thrust), 0 when it has it
float dogfight_push();
int dogfight_ships();
int dogfight_kills();       // TIE fighters shot down in this run
// A run is a few rounds, each a match bigger and harder than the one before:
// the one being flown (from 1) and how many there are
int dogfight_round();
int dogfight_rounds();
bool dogfight_locked();     // whether an enemy is locked
float dogfight_shield();    // the player's shield, 0..1
float dogfight_charge();    // what is left for the braking turn, 0..1
// The cannons' heat, 0..1: each shot adds to it, it goes down when they
// rest; full, they are overheated and fire no more until it is all gone
float dogfight_heat();
bool dogfight_overheated();
bool dogfight_warning();    // an enemy has the player in its sights
// Last man standing: the match as it stands (0: on; over, the next begins
// after a moment), how many fighters each side has left (the player among
// the friends), the locked enemy's shield (0..1; -1: none locked) and how
// long the match has taken (seconds)
enum { DOGFIGHT_VICTORY = 1, DOGFIGHT_DEFEAT = 2 };
int dogfight_result();
int dogfight_left(bool foes);
float dogfight_target_shield();
float dogfight_took();
// A round before its fight, both sides at one speed and no one firing: each
// side's number is told in its turn (the seconds since it last was; -1: not
// yet, and it is not shown), a line stands on the view meanwhile (0: none),
// and the last seconds are counted down (those left; -1: no count)
enum { DOGFIGHT_BANNER_REINFORCEMENTS = 1, DOGFIGHT_BANNER_ENEMIES = 2, DOGFIGHT_BANNER_CLEAR = 3 };
// The mode's opening: the view black (dogfight_dark) under DOGFIGHT and the
// mode's name, how solid they are now (0..1), before the first round
#define DOGFIGHT_MODE_NAME "SQUADRON BATTLE"
float dogfight_title();
// The tutorial. On entering the mode, after its title, PLAY THE TUTORIAL?
// (unless DON'T ASK AGAIN was ticked: save/dogfight.ini), the flight
// standing still: dogfight_ask() -1 when not asked, else bit 0 NO chosen
// (YES not), bit 1 the row of DON'T ASK AGAIN chosen, bit 2 that box ticked.
// The tutorial is a flight of its own, in steps (DOGFIGHT_STEP_*): each says
// what to do and is done when the player has done it, a moment later the
// next; last a duel with one TIE fighter, then the battle.
// dogfight_step_shown: the step (-1 none), the seconds in it, how much of
// what it asks is done (0..1; -1 nothing to fill), the seconds since it was
// done (-1 not yet), and SHOT DOWN, TRY AGAIN's seconds left (0 not shown).
// tutorial_next: the next entry goes straight into it (the menu's
// TUTORIAL). set_tutorial(false): never asked (the tests)
enum {
    DOGFIGHT_STEP_WELCOME, DOGFIGHT_STEP_STEER, DOGFIGHT_STEP_ROLL, DOGFIGHT_STEP_FASTER, DOGFIGHT_STEP_SLOWER, DOGFIGHT_STEP_FIRE,
    DOGFIGHT_STEP_HEAT, DOGFIGHT_STEP_LOCK, DOGFIGHT_STEP_SWITCH, DOGFIGHT_STEP_CHASE, DOGFIGHT_STEP_SHIELD, DOGFIGHT_STEP_RADAR,
    DOGFIGHT_STEP_VIEW, DOGFIGHT_STEP_BRAKE, DOGFIGHT_STEP_KILL, DOGFIGHT_STEP_DUEL_INTRO, DOGFIGHT_STEP_DUEL, DOGFIGHT_STEP_COMPLETE, DOGFIGHT_STEPS
};
int dogfight_ask();
// The part of the screen the tutorial is showing, everything standing still
// until accept: DOGFIGHT_STEP_SHIELD or _RADAR (-1 none). The
// cockpit and the HUD mark it, blinking (DOGFIGHT_STEP_SWITCH: paused too,
// nothing marked: X moves the lock)
int dogfight_focus();
// Where that part is on the HUD (its 496 x 384 pixels): a box x0, y0, x1, y1
// (false: not found, or no cockpit; the HUD knows its own rows)
bool dogfight_focus_area(int* box);
int dogfight_step_shown(float* time, float* progress, float* done, float* retry);
void dogfight_tutorial_next();
// The pause menu's REPEAT TUTORIAL (any thread): the flight goes back to the
// tutorial's first step. dogfight_flying: DOGFIGHT is being flown (g_dogfight 2)
void dogfight_repeat_tutorial();
bool dogfight_flying();
void dogfight_set_tutorial(bool on);
// The tests: the tutorial's VIEW steps as with a cockpit (they are left out without one)
void dogfight_test_cockpit(bool on);
// The mode's own menu, on the black after the title (and the question) and
// after each run, the records and a run's initials (arcade style):
// dogfight_screen 0 none, 1 the menu (choice: the entry, 0 START GAME or
// PLAY AGAIN, 1 CONTROLS, 2 RECORDS, 3 MAIN MENU; bit 2 a run just over), 2 the
// initials (the three, the letter being chosen), 3 the records (place: the
// run's row, -1 none). dogfight_record: the k-th best (0..4), its score and
// initials. dogfight_take_menu: MAIN MENU was chosen (once);
// dogfight_take_controls: CONTROLS was (once: OPTIONS > CONTROLS over it, at
// DOGFIGHT's own axes and buttons, back to the menu). set_menu(false):
// none, from the title straight into the battle and from a run to the next (the tests)
constexpr int DOGFIGHT_RECORDS = 5;
int dogfight_screen(int* choice, char* initials, int* letter, int* place);
int dogfight_record(int k, char* initials);
bool dogfight_take_menu();
bool dogfight_take_controls();
void dogfight_set_menu(bool on);
// Shot down, a moment after the ship's own blasts: no more of the battle's
// sounds, the music held and the engines off, until the result has been read
bool dogfight_hush();
// The music: which piece (0: the stage's own, the tutorial's; 1..3: the
// battle's round, a piece of its own each, runtime.cpp) and its level (0..1:
// the round's fading out at the end of ROUND CLEAR, the next begins with the
// reinforcements)
int dogfight_song();
float dogfight_music_level();
// The braking turn's hint (how solid, 0..1): an enemy on the player's tail
// and the player has not made one yet this session
float dogfight_turn_hint();
// The run's score: the points so far, the streak's multiplier (1..5), the
// last points gained (and the seconds since, into *age), the last round's
// bonus (lines[0..3]: time, wingmen, shield, accuracy points; lines[4] the
// accuracy in %; the seconds since it was given, -1 none lately), the best
// run's score (save/dogfight.ini; any thread), whether this run beat it, and
// the rank a score earns
int dogfight_score();
int dogfight_multiplier();
int dogfight_gained(float* age);
float dogfight_bonus(int* lines);
int dogfight_best_score();
bool dogfight_new_best();
const char* dogfight_rank(int score);
bool dogfight_opening();   // the view is all black (the title, the question, the menus): the music waits for the flight
float dogfight_told(bool foes);
int dogfight_banner();
float dogfight_countdown();
int dogfight_side(bool foes);   // fighters of each side when its number was told (drawn anew for every round)
// The player's fall on the view: a red flash (1 at the first blast, soon 0), then how far it has gone to black (0..1)
float dogfight_flash();
float dogfight_dark();
// The enemy pilots (on unless told): off, the enemy fighters stand still (the tests)
void dogfight_set_ai(bool on);
// (for a balance harness: the player cannot be hit; the first match's dice, 0: the usual)
void dogfight_set_ghost(bool on, uint32_t seed = 0);
// What has sounded since the last call (game thread, after a step): bits
// (HIT: a shot struck something it cannot harm; DAMAGE: an enemy that takes
// more to kill; TIE: an enemy fired; HURT: the player was hit)
// SAVED: a friend shot down the enemy that was after the player
enum { DOGFIGHT_SOUND_LASER = 1, DOGFIGHT_SOUND_HIT = 2, DOGFIGHT_SOUND_KILL = 4, DOGFIGHT_SOUND_DAMAGE = 8, DOGFIGHT_SOUND_TIE = 16, DOGFIGHT_SOUND_HURT = 32, DOGFIGHT_SOUND_SAVED = 64,
       // The friends' voices (the game's own lines): thanks from one the player saved,
       // a cheer for a good kill, a call for help from one that cannot shake an enemy off
       DOGFIGHT_VOICE_THANKS = 128, DOGFIGHT_VOICE_CHEER = 256, DOGFIGHT_VOICE_HELP = 512,
       DOGFIGHT_SOUND_LOCK = 1024,     // the target lock took a ship
       DOGFIGHT_ALONE = 2048 };        // (no sound: said on the screen when the last friend has fallen)
// What was last said, for the screen to show a moment: 0 nothing, or one of the DOGFIGHT_VOICE_* / DOGFIGHT_SOUND_SAVED / DOGFIGHT_ALONE
int dogfight_message();
int dogfight_take_sounds();
// What the pad should feel since the last call (any thread; app_input.cpp
// turns it into rumble): bits. SHOT: a bolt fired; HIT: one of the player's
// struck; KILL: the player shot one down; HURT: the player was hit (or
// scraped a capital ship); NEAR: something blew up close by; HOT: the
// cannons overheated; LOCK: the lock took a ship; DOWN: the player's ship
// blowing up. And, as they stand: the braking turn held, the engines' push
enum { DOGFIGHT_FEEL_SHOT = 1, DOGFIGHT_FEEL_HIT = 2, DOGFIGHT_FEEL_KILL = 4, DOGFIGHT_FEEL_HURT = 8, DOGFIGHT_FEEL_NEAR = 16,
       DOGFIGHT_FEEL_HOT = 32, DOGFIGHT_FEEL_LOCK = 64, DOGFIGHT_FEEL_DOWN = 128 };
int dogfight_take_feel();
bool dogfight_drifting();
float dogfight_nearest();   // distance to the nearest ship (0: none)
// Its HUD into the game's 2D front layer (w x h BGRA, alpha in the top byte;
// any thread: it reads the numbers above)
void dogfight_draw_hud(uint32_t* front, int w, int h);

// The cockpit round the camera (dogfight_cockpit.cpp), if the user imported
// one (tools/import_cockpit.py: models/cockpit/cockpit.mesh and its texture;
// the game has none of its own). load: read once, false if there is none. add: it,
// its lamps and what its screen shows now, into a scene. Where the eye sits in it, in
// the model's units (centimetres) and degrees:
//   SWT_DOGFIGHT_COCKPIT=right,up,back,tilt,fov   (default 0,3,8,0,52; "off": no cockpit)
// It is dim inside (SWT_DOGFIGHT_LIGHT=floor,sun; default 0.115,0.345), lit by
// its own lamps, and sways with the ship (SWT_DOGFIGHT_SWAY=amount; 0: none)
#include <string>
#include <vector>
bool dogfight_cockpit_load(const char* dir);
// Its image files: read and sent to the GPU while the stage loads (a big one
// takes longer than a frame, and the flight would start with a hitch that
// the frame interpolation takes seconds to settle from)
std::vector<std::string> dogfight_cockpit_textures();
bool dogfight_cockpit_on();     // there is one, and it is not hidden
void dogfight_cockpit_toggle();   // hidden, or shown again
bool dogfight_cockpit_have();   // there is one (hidden or not)
void dogfight_cockpit_show();   // not hidden (the tutorial begins with it)
// The middle of its screen in view space (x right, y up, -z ahead; metres); false: no screen
bool dogfight_cockpit_screen(float* middle);
// The points round what the tutorial shows of the cockpit (DOGFIGHT_STEP_SHIELD:
// the screen's row of it; _RADAR: the radar), in view space as `scene` places
// the cockpit now (its sway): x, y, z each; returns how many (0: none)
int dogfight_cockpit_points(const R3DNativeScene& scene, int focus, float* out);
// time: seconds flown (its lamps blink). sway: how the cockpit is thrown about
// now, a turn about the eye as a rotation vector (radians) and a shift
// (units), in the view's axes (x right, y up, -z ahead); null: none
// What its radar shows: where each other ship is from the player's (to its
// right, above it, ahead of it; the game's units) and what it is
struct DogfightContact {
    float right = 0, up = 0, ahead = 0;
    float nose[3] = {0, 0, 1};   // where it points, the same way (right, up, ahead)
    enum Kind { FRIEND, FOE, CAPITAL } kind = FOE;
    bool locked = false;         // the one the target lock holds
    bool attacking = false;      // it has the player in its sights
    bool threat = false;         // the one to worry about (the orange arrow's)
};
// The radar: a holographic globe projected over the dashboard, left of the
// screen, as the films' holograms are (pale blue, scan lines, a flicker, a
// picture that slips now and then; lines, a grid and square blips). The player is at its middle, the
// nose pointing away from the pilot; each fighter a blip on a stalk from the
// ship's own level plane, nearer the rim the farther it is, the capital ships
// wedges pointing where they head. A white ring with a mast is the battle's
// level plane and its up (`level_up`: the world's up as right, up, ahead of
// the ship), so the pilot sees which way up the ship is
//   SWT_DOGFIGHT_RADAR=right,up,back,size   (metres from the eye; default -0.16,-0.155,0.50,0.05; "off")
void dogfight_cockpit_add(R3DNativeScene& scene, double time, const float* sway, const std::vector<DogfightContact>& contacts,
                         const float* level_up);

// The mode's loop (runtime.cpp, game thread). begin: the stage is loaded
// (called from the unseen run), the first native frame is published. run:
// flies until the mode is left (g_dogfight no longer 2) or the window closes;
// the game stands still meanwhile
void dogfight_begin();
void dogfight_run();
