// A synthetic Yavin sprite in the live scene, then NicoEngine's real second
// build for culled faces. The empty board memory in that build is deliberate:
// even a frame with no models used to wipe the live simulation and its sound.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "game_scene.h"
#include "live_game.h"
#include "explosion_sound.h"
#include "native_images.h"

// No cockpit images in this test.
uint32_t NativeImages::add_file(const std::string&) { std::abort(); }

#define CHECK(cond) do { if (!(cond)) { printf("FAILED line %d: %s\n", __LINE__, #cond); return 1; } } while (0)

int main() {
    R3DFrameState state{};
    R3DTextureRam ram;
    std::vector<uint8_t> vrom;
    ViewBacks backs;
    R3DSceneBuilder live;
    TexturePack pack;
    game::setup_builder(live);
    game::live_builder(live, pack);
    uint32_t seed = 0;
    for (unsigned frame = 1; frame <= 47; ++frame) {
        R3DScene scene{};
        scene.frame = state.frame = frame;
        auto& view = scene.viewports.emplace_back();
        view.world = view.space = true;
        view.proj[0] = view.proj[5] = 1;
        std::vector<std::vector<R3DInstance>> models(1);
        if (frame == 1) {
            // One triangle of the ship that disappears into the explosion.
            auto& ship = models[0].emplace_back();
            ship.key = 41;
            ship.origin[2] = -10;
            ship.axes[0] = ship.axes[4] = ship.axes[8] = 1;
            view.opaque_count = view.trans_first = ship.opaque[1] = 3;
            for (int i : {0, 1, 2}) {
                auto& x = scene.vertices.emplace_back();
                x.pos[0] = i == 0 ? -0.4f : 0.4f;
                x.pos[1] = i == 2 ? 0.4f : -0.4f;
                x.pos[2] = -10;
                x.color = 0xFFFFFFFFu;
            }
        } else if (frame <= 46) {
            // The flipbook's 64x64 frames, two triangles per sprite.
            view.trans_count = models[0].emplace_back().trans[1] = 6;
            for (int i : {0, 1, 2, 0, 2, 3}) {
                auto& x = scene.vertices.emplace_back();
                x.pos[0] = i == 1 || i == 2 ? 1 : -1;
                x.pos[1] = i < 2 ? 1 : -1;
                x.pos[2] = -10;
                memcpy(x.prev, x.pos, sizeof(x.pos));
                x.tex = (7u << 28) | (1u << 25) | (1u << 22) | ((576 + frame / 16 * 64) << 11) | (frame % 16 * 64);
                x.flags = R3D_TEXTURED | R3D_LUMINOUS;
                x.color = 0xFFFFFFFFu;
            }
        }
        r3d_set_swt_stage(3);
        r3d_set_swt_explosions(true);
        r3d_swt_explosions(scene, models);
        view_find_backs(state, vrom, nullptr, ram, scene, models, backs);
        CHECK(explosion_sound_enabled());
        if (frame == 1) continue;
        CHECK(view.opaque_count == 3);   // the ship's fragment
        if (frame <= 46) {
            CHECK(view.trans_count > 6);   // particles even after the initial burst
            const auto& fire = scene.vertices[view.trans_first];
            CHECK(fire.flags & R3D_EXPLOSION);
            if (frame == 2) seed = fire.tex >> 8;
            CHECK((fire.tex >> 8) == seed);
        } else {
            CHECK(view.trans_count > 0);   // smoke outlives the sprite
        }
    }

    // Turning the effect off in the running game must still clear it.
    R3DScene empty{};
    ++state.frame;
    r3d_set_swt_stage(3);
    r3d_set_swt_explosions(false);
    live.build(state, empty);
    CHECK(!explosion_sound_enabled());
    CHECK(empty.vertices.empty());
    return 0;
}
