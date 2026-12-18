// Exercise NicoEngine's scene adapter with synthetic Real3D memory and a Yavin explosion.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

#include "game_scene.h"
#include "r3d_screen.h"
#include "live_game.h"
#include "explosion_sound.h"
#include "native_images.h"
#include "real3d_memory.h"

// No cockpit images in this test.
uint32_t NativeImages::add_file(const std::string&) { std::abort(); }

#define CHECK(cond) do { if (!(cond)) { printf("FAILED line %d: %s\n", __LINE__, #cond); return 1; } } while (0)

static int check_backs(bool translucent) {
    auto memory = test_frame(MODEL, nullptr, translucent);
    R3DSceneBuilder builder;
    R3DScene scene;
    builder.build(*memory.state(1), scene);
    CHECK(scene.vertices.size() == 12 && scene.backs.empty());

    game::setup_builder(builder);
    ViewBacks backs;
    R3DTextureRam ram;
    std::vector<uint8_t> vrom;
    auto build = [&](unsigned frame, float depth) {
        memory.cullf(NODE_A + 4, depth);
        memory.cullf(NODE_B + 4, depth);
        auto state = memory.state(frame);
        builder.build(*state, scene);
        view_find_backs(*state, vrom, nullptr, ram, scene, builder.instances(), backs);
    };
    build(2, 20);
    CHECK(!backs.builder);
    CHECK(scene.vertices.size() == 12 && backs.vertices.size() == 6);
    CHECK(backs.viewport(0).first == 0 && backs.viewport(0).count == 6);
    CHECK(backs.model(0, 0)[0] == 0 && backs.model(0, 0)[1] == 3);
    CHECK(backs.model(0, 1)[0] == 3 && backs.model(0, 1)[1] == 6);
    CHECK(backs.vertices[0].nrm[2] == scene.vertices[0].nrm[2]);
    CHECK(((backs.vertices[0].color >> 24) < 255) == translucent);

    build(3, 19);
    CHECK(scene.moving == 12 && backs.vertices.size() == 6);
    for (const auto& x : backs.vertices) CHECK(x.pos[2] == -19 && x.prev[2] == -20);

    // Turn each triangle towards the camera, then away again.
    memory.poly(MODEL + 24, normal(-1.0f) | 0x02 | 0x04);
    build(4, 18);
    CHECK(scene.vertices.size() == 18 && backs.vertices.empty());
    CHECK(backs.viewport(0).count == 0 && backs.model(0, 1)[1] == 0);
    for (const auto& x : scene.vertices) CHECK(x.pos[2] == -18 && x.prev[2] == -19);
    memory.poly(MODEL + 24, normal(1.0f) | 0x02 | 0x04);
    build(5, 17);
    CHECK(backs.vertices.size() == 6);
    for (const auto& x : backs.vertices) CHECK(x.pos[2] == -17 && x.prev[2] == -18);
    if (!translucent) {
        // Texture alpha draws two passes but keeps just one hidden triangle.
        memory.poly(MODEL + 29, 0x800000u | 0x400 | 1);
        build(6, 16);
        CHECK(backs.vertices.size() == 6);
        memory.poly(MODEL + 24, normal(1.0f) | 0x10 | 0x02 | 0x04);
        build(7, 15);
        CHECK(backs.vertices.empty() && scene.vertices.size() == 24);
        for (const auto& x : scene.vertices) CHECK(x.prev[2] == -16);
    }
    return 0;
}

static void repeat_model(Memory& memory, uint32_t (&words)[42]) {
    for (unsigned i = 0; i < 20; ++i) {
        if (i != 19) words[24] &= ~4u;
        else words[24] |= 4;
        for (unsigned j = 0; j < 42; ++j) memory.poly(MODEL + 42 * i + j, words[j]);
    }
}

// The tunnel wall and its overlay use the same texture but different
// starting coordinates. A different panel or reused RAM must be untouched.
static int check_tunnel_uv(uint32_t model, unsigned u, unsigned tx, float expected, unsigned ty = 1280) {
    const bool vrom = model >= 0x100000;
    std::vector<uint8_t> rom(VROM_WORDS * 4);
    auto memory = test_frame(model, vrom ? &rom : nullptr);
    auto put = [&](unsigned offset, uint32_t word) {
        if (vrom) memcpy(rom.data() + ((model + offset) & (VROM_WORDS - 1)) * 4, &word, 4);
        else memory.poly(model + offset, word);
    };
    put(3, (2u << 3) | 2u);   // 128 x 128
    put(4, 0xFF804040u | (tx / 64));
    put(5, (ty - 1024) / 32);   // page 1
    put(10, (u * 8) << 16);
    put(14, (143u * 8) << 16);
    R3DSceneBuilder builder;
    if (vrom) builder.set_vrom(rom.data(), rom.size());
    builder.set_live_effects(false);
    R3DScene scene;
    builder.build(*memory.state(1), scene);
    CHECK(scene.vertices.size() == 12);
    for (unsigned base : {0u, 6u}) {
        CHECK(scene.vertices[base].uv[0] == expected / 128);
        CHECK(scene.vertices[base + 3].uv[0] == expected / 128);
        CHECK(scene.vertices[base + 1].uv[0] == 143.0f / 128);
        CHECK(scene.vertices[base + 2].uv[1] == 32.0f / 128);
    }
    return 0;
}

// Two synthetic modules on the 25-unit grid. A one-step gap closes on
// the first frame, including the duplicate of the corner in triangle two.
// A two-step gap, an exact join and a different model range stay as drawn.
static int check_tunnel_join(uint32_t model, unsigned axis, bool repair) {
    constexpr float step = 1.0f / 2048;
    std::vector<uint8_t> rom(VROM_WORDS * 4);
    auto memory = test_frame(model, &rom);
    test_frame(model + 42, &rom);
    memory.cull(NODE_B + 7, 0x01000000 | (model + 42));
    memory.cullf(NODE_B + 5, 0);
    memory.cullf(NODE_B + 4 + axis, axis == 0 ? 45.0f : 25.0f);
    auto put = [&](unsigned offset, float value) {
        uint32_t word = coord(value);
        memcpy(rom.data() + ((model + offset) & (VROM_WORDS - 1)) * 4, &word, 4);
    };
    constexpr float gaps[] = {step, 0, 2 * step, step};
    for (unsigned i = 0; i < 4; ++i) {
        // Distinct positions along the edge, even when the quad is edge-on.
        put(8 + i * 4, float(i));
        put(42 + 8 + i * 4, float(i));
        put(7 + i * 4 + axis, 12.5f - gaps[i]);
        put(42 + 7 + i * 4 + axis, -12.5f);
    }
    R3DSceneBuilder builder;
    builder.set_live_effects(false);
    builder.set_vrom(rom.data(), rom.size());
    R3DScene scene;
    const unsigned component = axis == 0 ? 2 : 1;
    const float edge = axis == 0 ? -32.5f : -12.5f;
    const float expected[] = {repair ? 0 : step, 0, 2 * step, repair ? 0 : step};
    for (unsigned frame : {1u, 2u}) {
        builder.build(*memory.state(frame), scene);
        CHECK(scene.vertices.size() == 12);
        for (unsigned i : {0u, 1u, 2u, 3u}) {
            const auto& a = scene.vertices[i];
            const auto& b = scene.vertices[6 + i];
            CHECK(std::min(a.pos[component], b.pos[component]) == edge);
            CHECK(std::max(a.pos[component], b.pos[component]) == edge + expected[i]);
            CHECK(a.uv[0] == b.uv[0] && a.uv[1] == b.uv[1]);
        }
    }
    // The same builder can be rebound to a different ROM without the join.
    const auto original = std::move(rom);
    rom = original;
    put(42 + 7 + axis, -12.0f);
    memory.cull(NODE_A + 8, 0);
    builder.set_vrom(rom.data(), rom.size());
    builder.build(*memory.state(3), scene);
    CHECK(scene.vertices.size() == 6);
    CHECK(scene.vertices[0].pos[component] == edge + step);
    return 0;
}

static int check_wall() {
    auto memory = test_frame();
    // Eight aligned models of 40 polygons to establish a tracked world.
    // The first quad extends eight units in depth along the camera path.
    memory.poly(MODEL + 11, coord(8));
    memory.poly(MODEL + 15, coord(8));
    uint32_t words[42];
    memcpy(words, memory.pages.at(0x9800)->data() + 4 * MODEL, sizeof(words));
    repeat_model(memory, words);
    R3DSceneBuilder builder;
    game::setup_builder(builder);
    R3DScene scene;
    auto build = [&](unsigned frame, float depth) {
        for (unsigned i = 0; i < 8; ++i) {
            const uint32_t node = 0x2000 + i * 0x20;
            memory.cull(node, 0x11);
            memory.cull(node + 3, 0x7fu << 12);
            memory.cullf(node + 4, depth);
            memory.cullf(node + 5, 4.0f * i);
            memory.cull(node + 7, 0x01000000 | MODEL);
            memory.cull(node + 8, i == 7 ? 0 : node + 0x20);
        }
        memory.cull(VIEWPORT + 2, 0x2000);
        builder.build(*memory.state(frame), scene);
    };
    build(12008, 26);
    build(12010, 20);
    CHECK(scene.vertices.size() == 960 && scene.backs.size() == 480);
    CHECK(scene.viewports[0].world && (scene.backs.back().flags & R3D_WORLD));
    const auto &near_edge = scene.vertices[0], &far_edge = scene.vertices[1];
    CHECK(near_edge.pos[2] == -20 && far_edge.pos[2] == -28);
    CHECK(near_edge.prev[2] == -26 && far_edge.prev[2] == -34);
    // One tick, a longer gap and a large cut keep the normal jump guard.
    build(12011, 14);
    CHECK(scene.vertices[0].prev[2] == -14);
    build(12014, 9);
    CHECK(scene.vertices[0].prev[2] == -9);
    build(12016, 2);
    CHECK(scene.vertices[0].prev[2] == -2);
    return 0;
}

static int check_floor(bool module) {
    // Eight background models for camera tracking and a ninth panel that
    // changes mesh as it crosses 200 units. Its two meshes have different
    // corners. The front edge of the detailed one comes very close.
    auto memory = test_frame();
    uint32_t words[42];
    memcpy(words, memory.pages.at(0x9800)->data() + 4 * MODEL, sizeof(words));
    std::vector<uint8_t> rom(VROM_WORDS * 4);
    constexpr uint32_t fine = 0x100000, coarse = fine + 64;
    memcpy(rom.data() + 64 * 4, words, sizeof(words));
    words[7] = words[19] = coord(-40);
    words[11] = words[15] = coord(40);
    memcpy(rom.data(), words, sizeof(words));
    repeat_model(memory, words);
    constexpr uint32_t table = 0x600;
    memory.cull(table, 0x01000000 | fine);
    for (int i = 1; i < 4; ++i) memory.cull(table + i, 0x01000000 | coarse);
    memory.cullf(LODS, 1.4f / 200);
    memory.cullf(LODS + 1, 1e6f);
    memory.cullf(LODS + 3, 1e6f);
    R3DSceneBuilder builder;
    if (module) game::setup_builder(builder);
    builder.set_vrom(rom.data(), rom.size());
    R3DScene scene;
    auto build = [&](unsigned frame, float depth, float offset = 0) {
        for (unsigned i = 0; i <= 8; ++i) {
            const uint32_t node = 0x2000 + i * 0x20;
            memory.cull(node, i == 8 ? 0x19 : 0x11);
            memory.cull(node + 3, i == 8 ? 0 : 0x7fu << 12);
            memory.cullf(node + 4, depth + (i == 8 ? offset : 0));
            memory.cullf(node + 5, 4.0f * i);
            memory.cull(node + 7, 0x01000000 | (i == 8 ? table : MODEL));
            memory.cull(node + 8, i == 8 ? 0 : node + 0x20);
        }
        memory.cull(VIEWPORT + 2, 0x2000);
        builder.build(*memory.state(frame), scene);
    };
    build(1, 208);
    CHECK(scene.vertices.size() == 966 && scene.vertices[0].pos[2] == -208);
    CHECK(scene.backs.empty() == !module);
    build(2, 192);
    CHECK(scene.vertices[0].pos[2] == -152 && scene.vertices[0].prev[2] == -168);
    CHECK(scene.vertices[1].pos[2] == -232 && scene.vertices[1].prev[2] == -248);
    for (int i = 3; i <= 10; ++i) build(i, float(224 - 16 * i));
    // At depth 64 the near corner used to freeze, stretching the floor.
    CHECK(scene.vertices[0].pos[2] == -24 && scene.vertices[0].prev[2] == -40);
    CHECK(scene.vertices[1].pos[2] == -104 && scene.vertices[1].prev[2] == -120);
    build(11, 48, 80);   // the game recycled this node
    CHECK(scene.vertices[0].prev[2] == scene.vertices[0].pos[2]);
    build(12, 240);      // camera cut
    CHECK(scene.vertices[0].prev[2] == scene.vertices[0].pos[2]);
    build(15, 192);      // stale history across a longer gap
    CHECK(scene.vertices[0].prev[2] == scene.vertices[0].pos[2]);
    return 0;
}

// Two copies trade places in the list and each shifts one unit to the right.
// Reassign the hidden triangles along with the visible quads.
static int check_copies(bool keep_backs) {
    auto memory = test_frame();
    R3DSceneBuilder builder;
    builder.set_keep_backs(keep_backs);
    builder.set_live_effects(false);
    R3DScene scene;
    builder.build(*memory.state(1), scene);
    memory.cullf(NODE_A + 5, 7);
    memory.cullf(NODE_B + 5, 1);
    builder.build(*memory.state(2), scene);
    CHECK(scene.vertices.size() == 12 && scene.backs.size() == (keep_backs ? 6u : 0u));
    CHECK(scene.moving == 12);
    for (const auto* list : {&scene.vertices, &scene.backs})
        for (const auto& v : *list) CHECK(v.prev[0] == v.pos[0] - 1);

    // An empty scene breaks history, even if the same two models return.
    R3DFrameState empty{};
    empty.frame = 3;
    builder.build(empty, scene);
    CHECK(!scene.moving && scene.vertices.empty() && scene.backs.empty());
    memory.cullf(NODE_B + 5, 2);
    builder.build(*memory.state(4), scene);
    CHECK(!scene.moving && scene.vertices.size() == 12);
    return 0;
}

// Move two copies to a different viewport and reverse their draw order.
// Hoth's scenery keeps its identity. Reused polygon RAM must not (#80).
static int check_viewport_change(bool vrom, bool backs) {
    std::vector<uint8_t> rom(VROM_WORDS * 4);
    auto memory = vrom ? test_frame(VROM_MODEL, &rom) : test_frame();
    constexpr uint32_t second = VIEWPORT + 0x80;
    auto original = memory.state(0);
    R3DStateReader reader;
    reader.reset(*original);
    for (uint32_t i = 0; i < 0x26; ++i) memory.cull(second + i, reader.cull(VIEWPORT + i));

    R3DSceneBuilder builder;
    builder.set_keep_backs(backs);
    builder.set_live_effects(false);
    if (vrom) builder.set_vrom(rom.data(), rom.size());
    R3DScene scene;
    builder.build(*memory.state(1), scene);
    const auto& views = builder.instances();
    CHECK(views.size() == 1 && views[0].size() == 2);
    const auto first = views[0];
    CHECK(first[0].key != first[1].key);
    memory.cull(VIEWPORT, 0x20);   // skip the old viewport
    memory.cull(VIEWPORT + 1, second);
    memory.cullf(NODE_A + 5, 7);
    memory.cullf(NODE_B + 5, 1);
    builder.build(*memory.state(2), scene);
    CHECK(views.size() == 1 && views[0].size() == 2);
    CHECK(views[0][0].path != first[0].path);
    CHECK(scene.vertices.size() == 12 && scene.backs.size() == (backs ? 6u : 0u));
    if (!vrom) {
        CHECK(!scene.moving);
        for (const auto& in : views[0])
            CHECK(in.key != first[0].key && in.key != first[1].key);
        return 0;
    }
    CHECK(views[0][0].key == first[1].key && views[0][1].key == first[0].key);
    CHECK(scene.moving == 12);
    for (const auto* list : {&scene.vertices, &scene.backs})
        for (const auto& v : *list) CHECK(v.prev[0] == v.pos[0] - 1);

    // Pair again along the new path using the recovered keys.
    memory.cullf(NODE_A + 5, 2);
    memory.cullf(NODE_B + 5, 8);
    builder.build(*memory.state(3), scene);
    CHECK(views.size() == 1 && views[0].size() == 2);
    CHECK(views[0][0].key == first[0].key && views[0][1].key == first[1].key);
    CHECK(scene.moving == 12);
    for (const auto* list : {&scene.vertices, &scene.backs})
        for (const auto& v : *list) CHECK(v.prev[0] == v.pos[0] - 1);
    return 0;
}

static int check_pairing() {
    auto mode = [](const char* value) {
#ifdef _WIN32
        return _putenv_s("NICO_R3D_PAIR_COPIES", value);
#else
        return *value ? setenv("NICO_R3D_PAIR_COPIES", value, 1) : unsetenv("NICO_R3D_PAIR_COPIES");
#endif
    };
    CHECK(!mode("") && R3DSceneBuilder().fast_copy_pairing());
    CHECK(!mode("invalid") && !R3DSceneBuilder().fast_copy_pairing());
    for (bool fast : {false, true}) {
        CHECK(!mode(fast ? "1" : "0"));
        CHECK(R3DSceneBuilder().fast_copy_pairing() == fast);
        for (bool backs : {false, true}) {
            if (check_copies(backs) || check_viewport_change(true, backs) ||
                check_viewport_change(false, backs)) return 1;
        }
    }
    return 0;
}

// The same VROM quad and triangle are drawn twice. Compare the whole
// motion history with the uncached polygon path, including hidden faces.
static int check_mesh_motion() {
    auto set = [](const char* name, const char* value) {
#ifdef _WIN32
        return _putenv_s(name, value);
#else
        return *value ? setenv(name, value, 1) : unsetenv(name);
#endif
    };
    CHECK(!set("NICO_R3D_MESH", "off") && !set("NICO_R3D_MOTION_TRIANGLES", "0"));
    CHECK(!set("NICO_R3D_FAST_LINKS", "1"));
    R3DSceneBuilder reference;
    CHECK(!reference.triangle_motion() && !reference.fast_links());
    CHECK(!set("NICO_R3D_MESH", "") && !set("NICO_R3D_MOTION_TRIANGLES", "") && !set("NICO_R3D_LINK_TRIPLES", ""));
    CHECK(!set("NICO_R3D_FAST_LINKS", ""));
    R3DSceneBuilder replay;
    CHECK(replay.triangle_motion() && replay.batch_motion() && replay.fast_links());
    CHECK(!set("NICO_R3D_FAST_LINKS", "0"));
    {
        R3DSceneBuilder baseline;
        CHECK(baseline.batch_motion() && !baseline.fast_links() && replay.fast_links());
    }
    CHECK(!set("NICO_R3D_FAST_LINKS", "1"));
    CHECK(!set("NICO_R3D_MESH", "check") && !set("NICO_R3D_LINK_TRIPLES", "0"));
    R3DSceneBuilder check;
    CHECK(check.triangle_motion() && !check.batch_motion() && !check.fast_links());
    std::vector<uint8_t> rom(VROM_WORDS * 4);
    auto memory = test_frame(VROM_MODEL, &rom);
    for (auto* b : {&reference, &replay, &check}) {
        b->set_live_effects(false);
        b->set_keep_backs(true);
        b->set_vrom(rom.data(), rom.size());
    }
    R3DScene a, b;
    for (unsigned frame = 1; frame <= 3; ++frame) {
        memory.cullf(NODE_A + 5, float(frame));
        memory.cullf(NODE_B + 5, 6 + float(frame));
        auto state = memory.state(frame);
        reference.build(*state, a);
        CHECK(a.vertices.size() == 12 && a.backs.size() == 6 && a.moving == (frame == 1 ? 0u : 12u));
        for (auto* builder : {&replay, &check}) {
            builder->build(*state, b);
            CHECK(builder->indexed_triangles() && a.moving == b.moving);
            CHECK(a.vertices.size() == b.vertices.size() && a.backs.size() == b.backs.size());
            CHECK(!memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(R3DVertex)));
            CHECK(!memcmp(a.backs.data(), b.backs.data(), a.backs.size() * sizeof(R3DVertex)));
            CHECK(builder->meshes().size() == 1 && builder->meshes().hits() == frame * 2 - 1);
        }
    }
    CHECK(!reference.meshes().size() && !reference.meshes().hits());
    replay.set_vrom(rom.data(), rom.size());
    CHECK(replay.meshes().size() == 1);
    auto other = rom;
    replay.set_vrom(other.data(), other.size());
    CHECK(!replay.meshes().size() && !replay.meshes().hits());
    auto ram = test_frame();
    replay.build(*ram.state(4), b);
    CHECK(b.vertices.size() == 12 && !replay.meshes().size());
    return 0;
}


// A native scene supplies its own model transforms in a full-size viewport.
static int check_native() {
    auto memory = test_frame();
    memory.cull(VIEWPORT, 1u << 3);   // priority 1, after the star field
    R3DSceneBuilder builder;
    builder.set_live_effects(false);
    R3DScene scene;
    auto build = [&](unsigned frame, float depth) {
        auto state = memory.state(frame);
        auto native = std::make_shared<R3DNativeScene>();
        auto& item = native->items.emplace_back();
        item.key = 7;
        item.count = 1;
        item.models[0] = MODEL;
        item.m[2] = item.m[4] = item.m[9] = item.m[15] = 1;
        item.m[14] = depth;
        state->extra = native;
        builder.build(*state, scene);
    };
    build(1, 20);
    build(2, 19);
    CHECK(scene.vertices.size() == 6 && scene.moving == 6);
    for (const auto& v : scene.vertices) CHECK(v.pos[2] == -19 && v.prev[2] == -20);
    return 0;
}

// Build the same two viewports in both modes. The second starts after
// the first one's translucent pass, but instance ranges are local to it.
static int check_output(bool backs, bool viewer) {
    auto mode = [](const char* value) {
#ifdef _WIN32
        return _putenv_s("NICO_R3D_DIRECT_EMIT", value);
#else
        return *value ? setenv("NICO_R3D_DIRECT_EMIT", value, 1) : unsetenv("NICO_R3D_DIRECT_EMIT");
#endif
    };
    CHECK(!mode("invalid") && !R3DSceneBuilder().direct_emit());
    CHECK(!mode("1") && R3DSceneBuilder().direct_emit());
    CHECK(!mode(""));
    R3DSceneBuilder direct;   // SWT default in both the game and the module
    CHECK(!mode("0"));
    R3DSceneBuilder reference;
    CHECK(direct.direct_emit() && !reference.direct_emit());
    CHECK(!mode(""));
    CHECK(!reference.direct_emit() && direct.direct_emit());
    for (auto* b : {&reference, &direct}) {
        b->set_keep_backs(backs);
        b->set_live_effects(false);
        if (viewer) b->set_view_models({MODEL}, 0, 0);
    }

    auto memory = test_frame();
    constexpr uint32_t second = VIEWPORT + 0x80;
    auto original = memory.state(0);
    R3DStateReader reader;
    reader.reset(*original);
    for (uint32_t i = 0; i < 0x26; ++i) memory.cull(second + i, reader.cull(VIEWPORT + i));
    memory.cull(VIEWPORT + 1, second);
    memory.cull(second, 1u << 3);
    auto same = [](const std::vector<R3DVertex>& a, const std::vector<R3DVertex>& b) {
        return a.size() == b.size() && (a.empty() || !memcmp(a.data(), b.data(), a.size() * sizeof(R3DVertex)));
    };
    R3DScene a, b;
    for (unsigned frame = 1; frame <= 5; ++frame) {
        memory.cullf(NODE_A + 5, float(frame));
        // Opaque, both passes, translucent only, then opaque again.
        memory.poly(MODEL + 6, frame == 3 ? (16u << 18) | 0x400 : 0x800400u | (frame == 2 ? 1u : 0u));
        auto state = memory.state(frame);
        reference.build(*state, a);
        direct.build(*state, b);
        CHECK(a.viewports.size() == 2 && b.viewports.size() == 2);
        CHECK(a.moving == b.moving && same(a.vertices, b.vertices) && same(a.backs, b.backs));
        CHECK(reference.instances().size() == 2 && direct.instances().size() == 2);
        for (size_t i = 0; i < 2; ++i) {
            const auto& v = a.viewports[i];
            const auto& w = b.viewports[i];
            CHECK(v.opaque_first == w.opaque_first && v.opaque_count == w.opaque_count);
            CHECK(v.trans_first == w.trans_first && v.trans_count == w.trans_count);
            CHECK(v.back_first == w.back_first && v.back_count == w.back_count);
            const auto& left = reference.instances()[i];
            const auto& right = direct.instances()[i];
            CHECK(left.size() == right.size());
            for (size_t j = 0; j < left.size(); ++j) {
                CHECK(left[j].key == right[j].key);
                for (int k : {0, 1}) {
                    CHECK(left[j].opaque[k] == right[j].opaque[k]);
                    CHECK(left[j].trans[k] == right[j].trans[k]);
                    CHECK(left[j].back[k] == right[j].back[k]);
                }
            }
        }
        if (!viewer) {
            CHECK(b.viewports[1].opaque_first > 0 && direct.instances()[1].size() == 2);
            CHECK(!backs || b.viewports[1].back_first > 0);
            if (frame == 2) CHECK(b.viewports[0].opaque_count && b.viewports[0].trans_count);
            if (frame == 3) CHECK(!b.viewports[0].opaque_count && b.viewports[0].trans_count);
        }
    }
    return 0;
}

static int check_world() {
    auto mode = [](const char* value) {
#ifdef _WIN32
        return _putenv_s("NICO_R3D_WORLD_COMPACT", value);
#else
        return *value ? setenv("NICO_R3D_WORLD_COMPACT", value, 1) : unsetenv("NICO_R3D_WORLD_COMPACT");
#endif
    };
    CHECK(!mode("") && R3DSceneBuilder().compact_world());
    CHECK(!mode("invalid") && !R3DSceneBuilder().compact_world());
    CHECK(!mode("0"));
    R3DWorldTracker reference;
    CHECK(!mode("1") && R3DSceneBuilder().compact_world());
    CHECK(!mode(""));
    R3DWorldTracker compact;
    CHECK(!mode("0") && !reference.compact_history() && compact.compact_history());

    // Cross table growth boundaries, reuse rows, and change every path at once.
    // Repeated models must still give the camera the same translation.
    bool faded = false;
    for (unsigned frame = 1; frame <= 10; ++frame) {
        unsigned count = frame == 6 ? 0 : frame == 4 ? 12 : 72;
        std::vector<std::vector<R3DInstance>> lists(1);
        R3DScene a;
        a.frame = frame;
        auto& vp = a.viewports.emplace_back();
        vp.opaque_count = vp.trans_count = vp.back_count = count * 3;
        vp.trans_first = vp.opaque_count;
        a.vertices.resize(count * 6);
        a.backs.resize(count * 3);
        for (unsigned i = 0; i < count; ++i) {
            auto& in = lists[0].emplace_back();
            in.key = i + (frame >= 3 ? 1000 : 0);
            in.model = i % 40;
            if (frame == 2 && i == 71) in.model = in.key = ~0u;
            in.axes[0] = in.axes[4] = in.axes[8] = 1;
            in.origin[0] = float(i * 4) - float(frame);
            in.origin[2] = -100;
            in.polygons = 40;
            for (auto range : {in.opaque, in.trans, in.back}) {
                range[0] = i * 3;
                range[1] = i * 3 + 3;
            }
            auto& v = a.vertices[i * 3];
            v.pos[1] = -10;
            v.pos[2] = -100 - float(i);
            v.nrm[1] = 1;
        }
        R3DScene b = a;
        bool tracked = reference.track(lists, a);
        CHECK(compact.track(lists, b) == tracked);
        const auto& w = b.viewports.front();
        CHECK(vp.world == w.world && w.world == (count != 0));
        CHECK(!memcmp(vp.world_axes, w.world_axes, sizeof(w.world_axes)));
        CHECK(!memcmp(vp.camera, w.camera, sizeof(w.camera)));
        CHECK(vp.ground == w.ground && vp.scenery_far == w.scenery_far);
        if (frame == 3) CHECK(tracked && w.camera[0] == 2);
        if (frame == 7) CHECK(!tracked);
        for (size_t i = 0; i < a.vertices.size(); ++i) {
            CHECK(a.vertices[i].flags == b.vertices[i].flags);
            faded |= (b.vertices[i].flags >> R3D_FADE_IN_SHIFT) != 0;
        }
        for (size_t i = 0; i < a.backs.size(); ++i) CHECK(a.backs[i].flags == b.backs[i].flags);
    }
    CHECK(faded == (std::getenv("SWT_APPEAR_FADE") != nullptr));
    return 0;
}

// The sky can share a world with foreground geometry in another pass.
// Keep the other half of a quad even when it fails the depth test itself.
static int check_screen_fills() {
    auto vertex = [](float x, float y, float depth) {
        R3DVertex v{};
        v.pos[0] = x;
        v.pos[1] = y;
        v.pos[2] = -depth;
        v.nrm[2] = 1;
        return v;
    };
    for (bool shared : {false, true}) {
        R3DScene scene;
        R3DViewport v{};
        v.proj[0] = v.proj[5] = v.proj[15] = 1;
        v.world = !shared;
        v.shares_world = shared;
        v.opaque_count = v.trans_first = 6;
        v.trans_count = 3;
        scene.viewports.push_back(v);
        scene.vertices = {
            vertex(-1, -1, 98), vertex(1, -1, 98), vertex(-1, 1, 98),
            vertex(-1, 1, 98), vertex(1, -1, 98), vertex(1, 1, 97),
            vertex(-1, -1, 100), vertex(1, -1, 100), vertex(-1, 1, 97),
        };
        const auto original = scene.vertices;
        r3d_widen_screen_fills(scene, 1);
        for (size_t i = 0; i < original.size(); ++i) CHECK(scene.vertices[i].pos[0] == original[i].pos[0]);
        r3d_widen_screen_fills(scene, 2);
        for (size_t i = 0; i < original.size(); ++i)
            CHECK(scene.vertices[i].pos[0] == original[i].pos[0] * (i < 6 ? 2 : 1));
        // The flat overlay uses the whole viewport regardless of depth.
        scene.vertices = original;
        scene.viewports[0].world = scene.viewports[0].shares_world = false;
        r3d_widen_screen_fills(scene, 2);
        for (size_t i = 0; i < original.size(); ++i) CHECK(scene.vertices[i].pos[0] == original[i].pos[0] * 2);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "--screen-fills")) return check_screen_fills();
    if (argc == 2 && !strcmp(argv[1], "--mesh-motion")) return check_mesh_motion();
    if (argc == 2 && !strcmp(argv[1], "--world")) return check_world();
    if (argc == 2 && !strcmp(argv[1], "--output"))
        return check_output(false, false) || check_output(true, false) || check_output(true, true);
    if (argc == 2 && !strcmp(argv[1], "--pairing")) return check_pairing();
    if (argc == 2 && !strcmp(argv[1], "--copies")) return check_copies(false) || check_copies(true);
    if (argc == 2 && !strcmp(argv[1], "--native")) return check_native();
    if (argc == 2 && !strcmp(argv[1], "--floor")) return check_floor(false) || check_floor(true);
    if (argc == 2 && !strcmp(argv[1], "--wall"))
        return check_wall() || check_tunnel_join(0xD85165, 0, true) || check_tunnel_join(0xD93A24, 2, true) ||
               check_tunnel_join(VROM_MODEL, 2, false) || check_tunnel_uv(0xD886DC, 127, 1280, 128.5f) ||
               check_tunnel_uv(0xCA80, 128, 1280, 128.5f) || check_tunnel_uv(0xCA80, 128, 640, 128) ||
               check_tunnel_uv(0xD886DC, 127, 384, 128.5f, 1152) || check_tunnel_uv(0xCA80, 128, 384, 128.5f, 1152) ||
               check_tunnel_uv(0xCA80, 128, 384, 128) || check_tunnel_uv(0xCA80, 127, 384, 127, 1152) ||
               check_tunnel_uv(VROM_MODEL, 127, 384, 127, 1152) ||
               check_tunnel_uv(VROM_MODEL, 127, 1280, 127) || check_tunnel_uv(0xCA80, 127, 1280, 127);
    if (argc == 2 && !strcmp(argv[1], "--backs")) return check_backs(false) || check_backs(true);
    R3DFrameState state{};
    R3DTextureRam ram;
    std::vector<uint8_t> vrom;
    ViewBacks backs;
    R3DSceneBuilder live, snapshot;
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
        // Building an unrelated snapshot must leave the live simulation intact.
        R3DScene empty_snapshot;
        game::setup_builder(snapshot);
        snapshot.build(state, empty_snapshot);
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
