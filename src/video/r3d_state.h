// Real3D memory as seen by the renderer: the engine's Model 3 kit's
// (NicoEngine's model3/board/r3d_memory.h: the frames the board publishes,
// their reader, texture RAM), and what this game adds to its frames.
//
// See docs/real3d_spec.md for all formats.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "r3d_memory.h"

// A scene of the PC's own (DOGFIGHT, src/dogfight): the game stands still and
// its last frame's memory is the set (textures, models, viewports); what is
// drawn is this list of the game's models, each where the native simulation
// puts it, seen by its camera. World axes: x right, y down, z forward (the
// game's ship models: x left, y up, z forward).
struct R3DNativeScene {
    float cam_pos[3] = {0, 0, 0};
    float cam_axes[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // the camera's right, down and forward in the world
    struct Item {
        uint32_t models[4] = {};   // the parts of one object (same origin)
        int count = 0;
        float m[16] = {};          // model to world, column-major
        uint32_t key = 0;          // the same from frame to frame (interpolation)
    };
    std::vector<Item> items;
    // Streaks of light in the world (cannon bolts): from a to its point at b,
    // as wide as said, in their colour with a yellow line along the middle
    struct Beam {
        float a[3] = {}, b[3] = {};
        float width = 1.6f;
        uint32_t color = 0xFF1E14FFu;   // RGBA8, R in the low byte (the red of the game's bolts)
        uint32_t key = 0;               // the same from frame to frame
        float least = 0.0026f;          // never thinner than this times its distance (a couple of pixels)
        bool plain = false;             // no yellow line along it (dust going by)
    };
    std::vector<Beam> beams;
    // Explosions in the world, drawn by r3d_explosions.cpp as the game's own
    // are: `frame` is the frame of the game's sprite it would be showing (2..46)
    struct Blast {
        float pos[3] = {};
        float radius = 1;
        int frame = 2;
    };
    std::vector<Blast> blasts;
    // Things of the PC's own fixed to the camera, drawn over the scene (the
    // cockpit of src/dogfight/dogfight_cockpit.cpp). In view space: x right,
    // y up, -z ahead, in the world's units
    struct Vertex {
        float pos[3] = {};
        float nrm[3] = {};
        float uv[2] = {};               // v downwards (the image's rows)
        uint32_t color = 0xFFFFFFFFu;   // RGBA8, R in the low byte
    };
    struct Mesh {
        std::string texture;   // an image file ("": none, the vertices' colour alone)
        std::vector<Vertex> verts;   // three a triangle
    };
    std::shared_ptr<const std::vector<Mesh>> fixed;   // lit by the set's sun; the same object while it does not change
    std::vector<Vertex> lights;                       // glowing, untextured, over them (the cockpit's screen)
    // Marks on the view itself (a target's bracket, an arrow to it): glowing
    // untextured triangles in view space that do not sway with the rest. The
    // same number in the same order from frame to frame while they follow something
    std::vector<Vertex> marks;
    // What stands between the sun and `fixed`, in its space: three corners a
    // triangle, three floats each (all of the cockpit, seen or not). With ray
    // tracing its shadows fall on `fixed`; the same object while it does not change
    std::shared_ptr<const std::vector<float>> casters;
    // Its lamps: glowing triangles with an image of their own (drawn where its
    // alpha is solid), their colour a brightness (they blink)
    std::vector<Vertex> lamps;
    std::string lamp_texture;
    // Their halos: see-through triangles over them, each the colour of the
    // lamps' image at its uv, as solid as its vertices' alpha (the colour's high byte)
    std::vector<Vertex> halos;
    // Glowing see-through triangles over all of that, untextured, as solid
    // as their vertices' alpha, drawn as a hologram: scan lines, a bright band
    // rolling up, a flicker (the cockpit's radar)
    std::vector<Vertex> holo;
    float holo_time = 0;   // seconds, for the hologram's scan lines and flicker (r3d.frag)
    // The light they give to what is near, as points in the same space
    struct Glow {
        float pos[3] = {};
        float color[3] = {1, 1, 1};
        float radius = 0.1f;     // where it has fallen to half
        float strength = 1;
    };
    std::vector<Glow> glows;
    // Where all of the above stands now: a small turn and shift from its
    // place (the cockpit sways as the ship is thrown about), column-major
    float fixed_m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float fixed_light[2] = {0.35f, 0.75f};   // the light on `fixed`: a floor, and how much the sun adds
    float fov = 0;   // vertical field of view in degrees (0: the set's)
    float sun = 0.9f;        // how strong the set's sun is on `items` (Yavin's fleet in the game: 0.9)
    // > 0: the exposure takes the picture's average brightness to be this
    // instead of measuring it (a dark cockpit over half the picture opened it,
    // and the ships outside went white)
    float exposure_average = 0;
};

// The scene of the PC's own a frame carries in place of the game's (null:
// the game's). The board's frames hold it in R3DFrameState::extra
inline const R3DNativeScene* native_scene(const R3DFrameState& state) {
    return static_cast<const R3DNativeScene*>(state.extra.get());
}
