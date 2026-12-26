// Star Wars Trilogy as NicoEngine's Model 3 adapter sees it: what its scene
// builder has that another game's has not, and the other way round. The
// engine's model3/ code calls each name (its model3/games/sr2/game_scene.h
// says what each is for, until the API's own header does). Compiled by the
// engine and its adapter tests (docs/NICOENGINE.md).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "nico_frame.h"
#include "r3d_explosions.h"
#include "r3d_scene.h"
#include "sky_pack.h"
#include "r3d_screen.h"
#include "game_packs.h"
#include "hud_sides.h"

#include "view_backs.h"

namespace game {

constexpr const char* NAME = "Star Wars Trilogy";
constexpr const char* ID = "swt";
constexpr const char* REPO = "StarWarsTrilogyNative";
constexpr const char* EXE = "StarWarsTrilogy.exe";

// Keep the culled faces for the editor and shadows in the same traversal
// as the visible ones. A second scene build can cost a game tick in Yavin.
constexpr bool KEEPS_BACKS = true;

// How far its picture behind the 3D scrolls as the world's camera turns,
// in pixels per radian (Frame::behind_turn): not known
constexpr float BEHIND_TURN = 0;

// Whether its world viewport hangs from a node whose matrix is the camera
// (the engine's model3/game_space.h): not known
constexpr bool CAMERA_ROOT = false;
inline void kept_backs(const R3DScene& s, const std::vector<std::vector<R3DInstance>>& instances, ViewBacks& out) {
    out.vertices = s.backs;
    for (size_t i = 0; i < s.viewports.size() && i < out.viewports.size(); i++)
        out.viewports[i] = {s.viewports[i].back_first, s.viewports[i].back_count};
    for (size_t k = 0; k < instances.size() && k < out.models.size(); k++)
        for (size_t n = 0; n < instances[k].size() && n < out.models[k].size(); n++)
            out.models[k][n] = {instances[k][n].back[0], instances[k][n].back[1]};
}

// What the builder marks that not every game has: what no shadow falls on.
// What gives off light (laser bolts, blades, engines, fire) casts no sun
// shadow, as the game's own renderer has it since its PR 147 (issue #112: the
// shots drew dark lines on Hoth's snow).
// The Death Star's surface (r3d_share_world) is a world seen from space: the
// engine draws its night side with its lights (API 8, Night side lights).
// The explosions the builder draws anew (r3d_explosions.cpp, while the player
// has Explosions on: live_game.cpp) are particles of fire the engine draws
// (API 10): the part in the texture word, its age, its size or heat as the
// game's own renderer reads them. Tatooine's desert (R3D_SAND) is the
// engine's sand; Vader in his duel (R3D_VADER) its glossy black, his helmet
// and mask (their texture page, as the game's own r3d.frag tells them) the
// harder shine (API 11). The adapter reads the whole vertex for that.
inline uint32_t traits(const R3DVertex& x) {
    const uint32_t flags = x.flags;
    using S = nico::Material::Surface;
    const bool helmet = ((x.tex >> 16) & 0xFFFFu) == 0x0250u;
    return ((flags & R3D_SAND) ? nico::Material::with(S::Sand) : 0u) |
           ((flags & R3D_VADER) ? nico::Material::with(helmet ? S::GlossyBlackHard : S::GlossyBlack) : 0u) |
           ((flags & R3D_NO_SHADOW) ? uint32_t(nico::Material::NoShadow) : 0u) |
           ((flags & R3D_LUMINOUS) ? uint32_t(nico::Material::CastsNoShadow) : 0u) |
           ((flags & R3D_DEATH_STAR) ? nico::Material::with(nico::Material::Surface::NightLights) : 0u) |
           ((flags & R3D_EXPLOSION) ? uint32_t(nico::Material::Particle | nico::Material::CastsNoShadow) |
                                          nico::Material::with(nico::Material::ParticleKind::Fire)
                                    : 0u);
}

// The builder as the adapter wants it: the frame as the arcade board drew it
// (the game draws one world through several viewports, the planets in one,
// the fighters in another: its builder always says which ones, shares_world,
// and which one is the star field; and it marks no HUD to move to the sides)
inline void setup_builder(R3DSceneBuilder& b) {
    // (Hoth's sky dome is left out for the engine's open sky only while the
    // game runs with its skies drawn anew: live_before_build)
    b.set_procedural_sky(false);
    b.set_keep_backs(true);
    // Snapshots also use this setup. Only live_builder runs the simulation.
    // Switching the effect off globally would erase the live particles.
    b.set_live_effects(false);
    // A frame by itself: nothing is known of what the game was at. The game
    // that runs says it before each of its frames (live_game.h)
    r3d_set_swt_duel(false);
    r3d_set_swt_stage(-1);
}

// The side of a picture wider than the game's that a vertex goes out with,
// in a viewport that takes the whole screen: -1 the left, 1 the right, 0 it
// stays where it is. The HUD's 3D the builder tags, while the HUD goes out
// (hud_sides.h; as the frame before decided it), and how many rows lower
// (the shield's ring, with the gauge: API 12)
inline int side(const R3DVertex& x) { return hud_side(x); }
inline float side_rows(const R3DVertex& x) { return hud_rows(x); }

// The viewports drawn with the world's camera are part of the world; the
// star field is infinitely far away, so it turns with the camera and stays
// around it
inline int follows(const R3DViewport& v) {
    if (v.stars) return 2;
    if (v.shares_world) return 1;
    return 0;
}

// The game's shadow under a walker on Hoth's snow: self-lit, half see-through
// polygons with no texture, in one of two blue greys (91, 101 or 102, 114) no
// other polygon of that kind was seen in. The engine leaves them out where it
// casts the sun's shadows itself; the game's own renderer never showed them
// (its soft particles fade whatever see-through lies on the ground). Not the
// soldiers' in the base's tunnel (nearly black, and lit): there is no sun there
inline bool drawn_shadow(const R3DVertex& x) {
    const uint32_t rgb = x.color & 0x00FFFFFFu;
    return (x.flags & (R3D_WORLD | R3D_LUMINOUS | R3D_TEXTURED)) == (R3D_WORLD | R3D_LUMINOUS) && (x.color >> 24) < 255 &&
           (rgb == 0x0072655Bu || rgb == 0x0072665Bu);
}

// No rain of its own
inline bool rain(const R3DVertex&) { return false; }

// The renderer's extras (the engine's render/extras.h), made for another
// game: on from the start, as Extras::all() has them (what the game does not
// draw, such as its dust or its rain, is never added). The table says it too
// (live_game.cpp, NicoGame::extras)
constexpr bool EXTRAS = true;

// (no viewport's models are moved once their faces are culled)
inline float set_down(const R3DScene&, const R3DViewport&, float[3]) { return 0; }

// A picture wider than the game's: nothing is made wider here (the game is
// told before each frame, live_game.cpp). What of the screen goes out to its
// sides: its HUD, while it looks like one (hud_sides.h), the right ends of
// its lower bands 24 rows lower (API 12)
inline void set_wide(R3DSceneBuilder&, float) {}
inline void bands(const R3DScene&, const nico::Picture* over, std::vector<nico::Band>& out, std::vector<float>& right_down) {
    hud_bands(over, out, right_down);
}

// A frame the game draws that is better not shown, told by its sharp letters: none
inline bool nothing_to_show(const R3DScene&, const std::vector<nico::Letter>&) { return false; }

// The game's skies drawn anew by its own code (the engine's
// model3/screen_pack.h): the 2D skies behind its stages (sky_pack.h, its
// procedural clouds in the colours of each original), while the player has
// Sky on Procedural (live_game.cpp, live_skies)
constexpr bool DRAWN_SKIES = true;
inline void setup_skies(SkyPack& sky, bool anew) { sky.set_procedural(anew); }

// Hoth's sky dome, left out by the builder while the skies are drawn anew
// (r3d_hide_sky_dome): the engine draws an open sky with drifting clouds in
// its place (API 13), in the colours of the game's own renderer's day sky
inline void open_sky(const R3DScene& s, nico::Frame::OpenSky& out) {
    out.on = s.sky_dome_hidden;
    if (!out.on) return;
    const float top[3] = {0.40f, 0.56f, 0.80f}, horizon[3] = {0.74f, 0.83f, 0.93f}, haze[3] = {0.93f, 0.95f, 0.98f};
    for (int i = 0; i < 3; i++) out.top[i] = top[i], out.horizon[i] = horizon[i], out.haze[i] = haze[i];
}

// The game's texture pack: it has none since it took its packs out of its
// code (the engine's model3/game_packs.h). Nothing is loaded and no frame is
// made with one
inline void setup_pack(TexturePack&, const std::string&, uint32_t) {}
inline TexturePack* pack_for(TexturePack&, bool, bool) { return nullptr; }

}   // namespace game
