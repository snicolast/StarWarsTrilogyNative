#include "r3d_scene.h"

#include <chrono>

#include "r3d_catalog.h"
#include "r3d_explosions.h"
#include "native_images.h"
#include "r3d_screen.h"
#include "../runtime/env_switches.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <intrin.h>   // __popcnt: MSVC knows it without this, clang for Windows does not
#endif

namespace {

using std::uint32_t;

inline float as_float(uint32_t v) {
    float f;
    memcpy(&f, &v, 4);
    return f;
}

// Column-major 4x4 helpers
struct M4 {
    static void identity(float* m) {
        memset(m, 0, 64);
        m[0] = m[5] = m[10] = m[15] = 1;
    }
    static void mul(const float* a, const float* b, float* out) {
        float r[16];
        for (int c = 0; c < 4; c++)
            for (int rr = 0; rr < 4; rr++)
                r[c * 4 + rr] = a[0 * 4 + rr] * b[c * 4 + 0] + a[1 * 4 + rr] * b[c * 4 + 1] +
                                a[2 * 4 + rr] * b[c * 4 + 2] + a[3 * 4 + rr] * b[c * 4 + 3];
        memcpy(out, r, 64);
    }
    static void point(const float* m, const float* p, float* out) {
        for (int i = 0; i < 3; i++) out[i] = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i];
    }
    static void vec(const float* m, const float* v, float* out) {
        for (int i = 0; i < 3; i++) out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2];
    }
};

// Real3D 16-bit radius float: 6-bit signed exponent, 10-bit mantissa (spec 3.7)
float float16(uint32_t u) {
    int e = int(u >> 10) & 63;
    if (e >= 32) e -= 64;
    return std::ldexp(1.0f + float(u & 0x3FF) / 1024.0f, e);
}

inline float fixed_normal(uint32_t w) {   // 2.22 fixed point in bits 8-31
    return float(int32_t(w) >> 8) / 4194304.0f;
}

inline float vertex_normal(uint32_t w) {   // signed byte in bits 0-7
    return (2.0f * float(int8_t(w & 0xFF)) + 1.0f) / 255.0f;
}

}  // namespace

R3DSceneBuilder::Mat R3DSceneBuilder::matrix(uint32_t index) const {
    // 12 floats: translation, then rows 0..2 (spec 4.1)
    float f[12];
    for (int i = 0; i < 12; i++) f[i] = rd_.cullf(matrix_base_ + index * 12 + i);
    Mat m{};
    m.m[0] = f[3]; m.m[4] = f[4]; m.m[8] = f[5];  m.m[12] = f[0];
    m.m[1] = f[6]; m.m[5] = f[7]; m.m[9] = f[8];  m.m[13] = f[1];
    m.m[2] = f[9]; m.m[6] = f[10]; m.m[10] = f[11]; m.m[14] = f[2];
    m.m[15] = 1;
    return m;
}

uint32_t R3DSceneBuilder::model_word(uint32_t addr) const {
    addr &= 0xFFFFFF;
    if (addr < 0x100000) return rd_.poly(addr);
    if (!vrom_words_) return 0;
    // VROM mirrored over 64 MB (a mask for the usual power-of-two size: a
    // division per vertex word was measurable)
    size_t at = vrom_mask_ ? (addr & vrom_mask_) : addr % vrom_words_;
    uint32_t v;
    memcpy(&v, vrom_ + at * 4, 4);
    return v;
}

void R3DSceneBuilder::build(const R3DFrameState& state, R3DScene& out) {
    rd_.reset(state);
    native_ = native_scene(state);
    out_ = &out;
    keys_.clear();
    back_keys_.clear();
    out.backs.clear();
    instance_count_.clear();
    node_key_ = 0;
    out.vertices.clear();
    out.viewports.clear();
    out.glows.clear();
    out.casters.reset();
    out.blasts.clear();
    out.blast_viewport = 0;
    out.exposure_average = native_ ? native_->exposure_average : 0;
    out.frame = state.frame;
    out.polygons = 0;
    visited_viewports_.clear();
    viewport_instances_.clear();
    node_stack_.clear();
    view_drawn_ = false;
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point a, clock::time_point b) { return std::chrono::duration<float, std::milli>(b - a).count(); };
    auto t0 = clock::now();
    viewport(0x800000, 0);
    auto t1 = clock::now();
    const bool tracked = world_.track(viewport_instances_, out);
    auto t2 = clock::now();
    // Draw order: priority 0..3, list order within a priority
    std::stable_sort(out.viewports.begin(), out.viewports.end(),
                     [](const R3DViewport& a, const R3DViewport& b) { return a.priority < b.priority; });
    if (remove_letterbox_) r3d_strip_letterbox(out);
    // Star Wars Trilogy: the shadows of C-3PO and R2-D2 on the floor at the
    // end of Hoth's base are the actors again, flattened onto the floor, in
    // a viewport with no light at all (black). r3d_share_world gives that
    // viewport the world's light, as the same viewport draws the actors too
    // (issue #15), so the flattened copies are made black first (issue #59)
    for (const R3DViewport& v : out.viewports) {
        if (v.sun_intensity > 0 || v.ambient > 0 || v.build_index >= viewport_instances_.size()) continue;
        for (const R3DInstance& in : viewport_instances_[v.build_index]) {
            if (!in.flat) continue;
            auto black = [](std::vector<R3DVertex>& list, uint32_t first, const uint32_t* range) {
                for (uint32_t i = range[0]; i < range[1]; i++) {
                    R3DVertex& x = list[first + i];
                    x.color &= 0xFF000000u;
                    x.flags &= ~R3D_SPECULAR;
                }
            };
            black(out.vertices, v.opaque_first, in.opaque);
            black(out.vertices, v.trans_first, in.trans);
            black(out.backs, v.back_first, in.back);
        }
    }
    r3d_share_world(out);
    r3d_find_glows(out, viewport_instances_);
    // The star field's orientation, from its biggest model
    for (const R3DViewport& v : out.viewports) {
        if (!v.stars || v.build_index >= viewport_instances_.size()) continue;
        const R3DInstance* big = nullptr;
        for (const R3DInstance& in : viewport_instances_[v.build_index])
            if (!big || in.polygons > big->polygons) big = &in;
        if (big) memcpy(out.star_axes, big->axes, sizeof(out.star_axes));
    }
    r3d_widen_screen_fills(out, std::max(fov_widened_, view_wide_));
    r3d_anchor_swt_hud(out);
    r3d_hide_wires(out);
    out.sky_dome_hidden = procedural_sky_ && r3d_hide_sky_dome(out);
    // A native scene under the procedural space: the set's star field is not
    // drawn (the renderer leaves it out), only looked at above. Its 23000
    // triangles were near half of the pairing below and of what goes to the
    // GPU each frame, and DOGFIGHT's frames were ready late for it
    if (native_ && procedural_sky_ && !out.viewports.empty() && out.viewports.front().stars) {
        R3DViewport& stars = out.viewports.front();
        const uint32_t from = stars.opaque_first, n = stars.opaque_count + stars.trans_count;
        if (stars.trans_first == from + stars.opaque_count && size_t(from) + n <= out.vertices.size() &&
            keys_.size() == out.vertices.size()) {
            out.vertices.erase(out.vertices.begin() + from, out.vertices.begin() + from + n);
            keys_.erase(keys_.begin() + from, keys_.begin() + from + n);
            for (R3DViewport& v : out.viewports) {
                if (&v == &stars) continue;
                if (v.opaque_first >= from + n) v.opaque_first -= n;
                if (v.trans_first >= from + n) v.trans_first -= n;
            }
            stars.opaque_count = stars.trans_count = 0;
            stars.trans_first = from;
        }
    }
    auto t3 = clock::now();
    link_previous(out, tracked);
    if (live_effects_) r3d_swt_explosions(out, viewport_instances_);   // adds vertices: after the pairing
    if (native_ && view_drawn_) native_fixed(out);   // (so does this)
    auto t4 = clock::now();
    if (live_effects_ && r3d_catalog_on()) r3d_catalog_frame(state.frame);
    stage_ms_[0] = ms(t0, t1), stage_ms_[1] = ms(t1, t2), stage_ms_[2] = ms(t2, t3), stage_ms_[3] = ms(t3, t4);
}

uint32_t R3DSceneBuilder::instance_key(uint32_t model_addr) {
    uint32_t k = r3d_mix_key(r3d_mix_key(node_key_, model_addr), viewport_key_);
    return r3d_mix_key(k, instance_count_[k]++);   // the same model drawn again through the same path
}

// Copies of one model (the ammo counter's cartridges) are told apart by the
// path and order they are drawn in, and the game reorders its list from frame
// to frame: a cartridge would then be interpolated towards its neighbour and
// bob up and down. Each copy takes the key of the nearest copy of the
// previous frame instead.
void R3DSceneBuilder::pair_copies() {
    auto& now = copies_now_;
    auto& before = copies_before_;
    auto& rekey = rekey_;
    // The lists keep their room; the paths come and go slowly (with the
    // stages), so the tables start over before they fill up with old ones
    if (now.size() > 4096) now.clear();
    if (before.size() > 4096) before.clear();
    for (auto& [path, list] : now) list.clear();
    for (auto& [path, list] : before) list.clear();
    rekey.clear();
    for (auto& list : viewport_instances_)
        for (R3DInstance& in : list) now[in.path].push_back(&in);
    for (const PrevInstance& p : prev_instances_) before[p.path].push_back(&p);
    for (auto& [path, copies] : now) {
        if (copies.empty()) continue;
        auto it = before.find(path);   // (an empty list: the path was not drawn last frame)
        if (it == before.end() || it->second.empty() || (copies.size() < 2 && it->second.size() < 2)) continue;
        if (copies.size() > 64 || it->second.size() > 64) continue;   // scenery repeated everywhere: as drawn
        const auto& old = it->second;
        // Closest pairs first. Moving copies (fence posts as the camera pans)
        // keep their order partner; a swapped list puts a copy right where
        // another one was.
        struct Pair { float d; uint32_t a, b; };
        std::vector<Pair> pairs;
        for (uint32_t a = 0; a < copies.size(); a++)
            for (uint32_t b = 0; b < old.size(); b++) {
                float d = 0;
                for (int c = 0; c < 3; c++) d += std::fabs(copies[a]->origin[c] - old[b]->origin[c]);
                // The partner found by list order wins unless another is clearly closer
                if (copies[a]->key == old[b]->key) d *= 0.5f;
                pairs.push_back({d, a, b});
            }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.d < y.d; });
        std::vector<uint32_t> key(copies.size(), 0);
        std::vector<bool> paired(copies.size()), taken(old.size());
        std::unordered_set<uint32_t> used;
        for (const Pair& p : pairs)
            if (!paired[p.a] && !taken[p.b]) {
                paired[p.a] = taken[p.b] = true;
                key[p.a] = old[p.b]->key;
                used.insert(old[p.b]->key);
            }
        // Copies without a partner keep a key of the group nobody else has
        uint32_t n = 0;
        for (uint32_t a = 0; a < copies.size(); a++) {
            if (paired[a]) continue;
            uint32_t k;
            do k = r3d_mix_key(path, n++);
            while (used.count(k));
            used.insert(k);
            key[a] = k;
        }
        for (uint32_t a = 0; a < copies.size(); a++)
            if (key[a] != copies[a]->key) {
                rekey[copies[a]->key] = key[a];
                copies[a]->key = key[a];
            }
    }
    // A scenery module the game moved to another viewport (Hoth's base is cut
    // into many, and modules change viewport as the player walks) gets a new
    // path, so it would not be interpolated for one frame while its neighbours
    // are: the joints between them open and flicker. It takes the key of the
    // same model in the previous frame, at the place it was, if nobody else has it.
    // Only models in VROM: one in polygon RAM is a buffer the game fills anew
    // each frame, and the same address at the same place is not the same
    // object (the cape of a snowtrooper lying in Hoth's base, drawn from such
    // a buffer in a different viewport each frame, was paired with what the
    // buffer held the frame before and stretched towards it, issue #80)
    {
        auto in_vrom = [](uint32_t model) { return (model & 0xFFFFFF) >= 0x100000; };   // as model_word reads it
        std::unordered_set<uint32_t> prev_keys, now_keys;
        for (const PrevInstance& p : prev_instances_) prev_keys.insert(p.key);
        for (const auto& list : viewport_instances_)
            for (const R3DInstance& in : list) now_keys.insert(in.key);
        std::unordered_map<uint32_t, std::vector<const PrevInstance*>> by_model;
        for (const PrevInstance& p : prev_instances_)
            if (!now_keys.count(p.key) && in_vrom(p.start)) by_model[p.start].push_back(&p);
        if (!by_model.empty()) {
            std::unordered_set<uint32_t> taken;
            // rekey's values back to their keys (a chain is followed in one
            // step: looping over rekey for every module took 20 ms a frame in
            // the Death Star's trench)
            std::unordered_map<uint32_t, uint32_t> back;
            for (auto& [from, to] : rekey) back[to] = from;
            for (auto& list : viewport_instances_)
                for (R3DInstance& in : list) {
                    if (prev_keys.count(in.key) || !in_vrom(in.start)) continue;
                    auto it = by_model.find(in.start);
                    if (it == by_model.end()) continue;
                    const PrevInstance* best = nullptr;
                    float limit = 0.25f * std::max(1.0f, std::fabs(in.origin[2])), best_d = limit * limit;
                    for (const PrevInstance* p : it->second) {
                        if (taken.count(p->key)) continue;
                        float d = 0;
                        for (int c = 0; c < 3; c++) d += (in.origin[c] - p->origin[c]) * (in.origin[c] - p->origin[c]);
                        if (d < best_d) best_d = d, best = p;
                    }
                    if (!best) continue;
                    taken.insert(best->key);
                    auto chain = back.find(in.key);
                    uint32_t from = chain != back.end() ? chain->second : in.key;
                    if (chain != back.end()) back.erase(chain);
                    rekey[from] = best->key;
                    back[best->key] = from;
                    in.key = best->key;
                }
        }
    }
    if (!rekey.empty()) {
        uint32_t last = 0, to = 0;   // a model's vertices come together: one lookup per run
        bool have = false, found = false;
        for (uint64_t& k : keys_) {
            uint32_t hi = uint32_t(k >> 32);
            if (!have || hi != last) {
                auto it = rekey.find(hi);
                found = it != rekey.end();
                if (found) to = it->second;
                last = hi, have = true;
            }
            if (found) k = uint64_t(to) << 32 | (k & 0xFFFFFFFFull);
        }
    }
    prev_instances_.clear();
    for (const auto& list : viewport_instances_)
        for (const R3DInstance& in : list)
            prev_instances_.push_back({in.key, in.path, in.start, {in.origin[0], in.origin[1], in.origin[2]}});
}

// A panel can change detail while it moves past the camera. Its new mesh
// has no matching corners in the old one. Recover the previous placement
// of the *current* mesh from the node, never by matching different meshes.
void R3DSceneBuilder::track_lods(const R3DScene& out, bool continuous) {
    lod_motion_.clear();
    lods_.clear();
    for (const auto& v : out.viewports) {
        if (!v.world || native_ || v.build_index >= viewport_instances_.size()) continue;
        for (const auto& in : viewport_instances_[v.build_index]) {
            if (!in.lod || in.flat) continue;
            bool aligned = true;
            for (int k = 0; k < 9; ++k)
                if (std::fabs(in.axes[k] - v.world_axes[k]) > 0.001f) aligned = false;
            if (!aligned) continue;
            auto& now = lods_[in.lod];
            memcpy(now.origin, in.origin, sizeof(now.origin));
            memcpy(now.axes, in.axes, sizeof(now.axes));
            for (int c = 0; c < 3; ++c) {
                now.world[c] = v.camera[c];
                for (int j = 0; j < 3; ++j) now.world[c] += in.axes[3 * c + j] * in.origin[j];
            }
            if (!continuous) continue;
            auto it = prev_lods_.find(in.lod);
            if (it == prev_lods_.end()) continue;
            const auto& old = it->second;
            // Reject a recycled node, moving prop or camera cut. The origin
            // must agree with the motion independently tracked by the world.
            float error = 0, trace = 0;
            for (int j = 0; j < 3; ++j) error += std::fabs(now.world[j] - old.world[j]);
            for (int j = 0; j < 9; ++j) trace += now.axes[j] * old.axes[j];
            if (error >= 0.5f || trace < 1.0f + 2.0f * 0.866f) continue;
            // Previous view = old origin + old axes * transpose(new axes)
            //                 * (current view - new origin).
            auto& m = lod_motion_[in.key].m;
            M4::identity(m);
            if (!memcmp(old.axes, now.axes, sizeof(now.axes))) {
                for (int r = 0; r < 3; ++r) m[12 + r] = old.origin[r] - now.origin[r];
                continue;
            }
            for (int r = 0; r < 3; ++r) {
                m[12 + r] = old.origin[r];
                for (int c = 0; c < 3; ++c) {
                    float x = 0;
                    for (int k = 0; k < 3; ++k) x += old.axes[3 * k + r] * now.axes[3 * k + c];
                    m[4 * c + r] = x;
                    m[12 + r] -= x * now.origin[c];
                }
            }
        }
    }
    prev_lods_.swap(lods_);
}

// Fills R3DVertex::prev from the previous frame. Vertices that are new, or
// jumped too far (a camera cut, a reused model), are not interpolated.
// Neither are models that turned a lot since the previous frame (wheels):
// blending their vertices in a straight line folds the polygons.
void R3DSceneBuilder::link_previous(R3DScene& out, bool tracked) {
    // The engine can pick up the next frame two ticks later. A wall then
    // travels twice as far. Testing that as one tick can freeze just its
    // near edge. Only allow the extra step for continuously tracked scenery.
    const uint64_t ticks = out.frame - previous_frame_;
#ifdef NICO_IN_ENGINE
    const bool two_ticks = tracked && ticks == 2;
#else
    constexpr bool two_ticks = false;
#endif
    previous_frame_ = out.frame;
    out.moving = 0;
    // A face can turn into view between frames. Pair both lists with the
    // same instance keys, including the remapping of repeated models.
    const size_t drawn = out.vertices.size(), total = drawn + out.backs.size();
    keys_.insert(keys_.end(), back_keys_.begin(), back_keys_.end());
    pair_copies();
    if (follow_lods_) track_lods(out, tracked && (ticks == 1 || ticks == 2));
    auto& axes = axes_;
    auto& spinning = spinning_;
    axes.clear();
    spinning.clear();
    for (const auto& list : viewport_instances_)
        for (const R3DInstance& in : list) {
            std::array<float, 9>& a = axes[in.key];
            memcpy(a.data(), in.axes, sizeof(in.axes));
            auto it = prev_axes_.find(in.key);
            if (it == prev_axes_.end()) continue;
            // Rotation angle between both frames: trace(prev^T now) = 1 + 2 cos(angle)
            float trace = 0;
            for (int i = 0; i < 9; i++) trace += a[i] * it->second[i];
            if (trace < 1.0f + 2.0f * 0.866f) spinning.insert(in.key);   // more than 30 degrees
        }
    prev_axes_.swap(axes);
    // One entry per polygon (its key without the corner, the low 3 bits:
    // its first vertex), its corners following it; a vertex's partner is
    // checked by its whole key (a per-vertex map took most of the frame
    // with 40000 polygons), in an open-addressing table kept from frame to
    // frame (Lost World's: a new std::unordered_map each frame was most of
    // the preparation's time)
    index_.reset(total / 3 + 16);
    uint32_t last_hi = 0;
    bool last_spin = false, have_hi = false;
    const Mat* motion = nullptr;
    for (size_t i = 0; i < total; i++) {
        R3DVertex& v = i < drawn ? out.vertices[i] : out.backs[i - drawn];
        memcpy(v.prev, v.pos, sizeof(v.pos));
        uint64_t key = keys_[i], poly = key & ~7ull;
        uint32_t corner = uint32_t(key & 7);
        if (corner == 0) index_.insert(poly, uint32_t(i));
        uint32_t hi = uint32_t(key >> 32);
        if (!have_hi || hi != last_hi) {
            last_hi = hi;
            have_hi = true;
            last_spin = spinning.count(hi) != 0;
            if (follow_lods_ && !lod_motion_.empty()) {
                auto it = lod_motion_.find(hi);
                motion = it == lod_motion_.end() ? nullptr : &it->second;
            }
        }
        if (last_spin) continue;
        if (motion && (v.flags & (R3D_WORLD | R3D_ACTOR)) == R3D_WORLD) {
            M4::point(motion->m, v.pos, v.prev);
            if (i < drawn) out.moving += memcmp(v.pos, v.prev, sizeof(v.pos)) != 0;
            continue;
        }
        uint32_t was = prev_index_.find(poly);
        if (was == KeyIndex::EMPTY) continue;
        size_t j = size_t(was) + corner;
        if (j >= prev_positions_.size() || j >= prev_keys_.size() || prev_keys_[j] != key) continue;
        const float* p = prev_positions_[j].data();
        float dx = p[0] - v.pos[0], dy = p[1] - v.pos[1], dz = p[2] - v.pos[2];
        float limit = 0.25f * std::max(1.0f, std::fabs(v.pos[2]));
        if (two_ticks && (v.flags & (R3D_WORLD | R3D_ACTOR)) == R3D_WORLD) limit *= 2;
        if (dx * dx + dy * dy + dz * dz > limit * limit) continue;
        memcpy(v.prev, p, sizeof(v.prev));
        if (i < drawn) out.moving += dx != 0 || dy != 0 || dz != 0;
    }
    std::swap(prev_index_, index_);
    // Only the positions are kept (a copy of every whole vertex was most of
    // the rest); the vectors keep their room
    prev_positions_.resize(total);
    for (size_t i = 0; i < drawn; i++) memcpy(prev_positions_[i].data(), out.vertices[i].pos, 12);
    for (size_t i = 0; i < out.backs.size(); i++) memcpy(prev_positions_[drawn + i].data(), out.backs[i].pos, 12);
    prev_keys_.swap(keys_);
}

void R3DSceneBuilder::KeyIndex::reset(size_t count) {
    size_t size = 1024;
    while (size < 2 * count) size *= 2;
    if (vertex.size() != size) {
        keys.resize(size);
        vertex.assign(size, EMPTY);
        mask = uint32_t(size - 1);
    } else {
        std::fill(vertex.begin(), vertex.end(), EMPTY);
    }
}

void R3DSceneBuilder::KeyIndex::insert(uint64_t key, uint32_t v) {
    for (uint32_t at = uint32_t((key * 0x9E3779B97F4A7C15ull) >> 32) & mask;; at = (at + 1) & mask) {
        if (vertex[at] == EMPTY) {
            keys[at] = key;
            vertex[at] = v;
            return;
        }
        if (keys[at] == key) return;
    }
}

uint32_t R3DSceneBuilder::KeyIndex::find(uint64_t key) const {
    if (vertex.empty()) return EMPTY;
    for (uint32_t at = uint32_t((key * 0x9E3779B97F4A7C15ull) >> 32) & mask;; at = (at + 1) & mask) {
        if (vertex[at] == EMPTY) return EMPTY;
        if (keys[at] == key) return vertex[at];
    }
}

void R3DSceneBuilder::viewport(uint32_t addr, int depth) {
    if (depth > 64 || !rd_.cull_valid(addr) || !visited_viewports_.insert(addr & 0xFFFFFF).second) return;
    auto vp = [&](uint32_t i) { return rd_.cull(addr + i); };
    auto vpf = [&](uint32_t i) { return rd_.cullf(addr + i); };
    uint32_t w0 = vp(0);
    if (vp(1) == 0) return;   // memory not set up yet

    if (!(w0 & 0x20)) {
        R3DViewport v;
        v.priority = (w0 >> 3) & 3;
        viewport_priority_ = v.priority;
        v.node = addr;
        for (int i = 0; i < 12; i++) v.frustum[i] = vp(0x08 + uint32_t(i));
        v.w = float(vp(0x14) & 0xFFFF) / 4.0f;
        v.h = float(vp(0x14) >> 16) / 4.0f;
        v.x = float(vp(0x1A) & 0xFFFF) / 16.0f;
        v.y = float(vp(0x1A) >> 16) / 16.0f;
        // Star Wars Trilogy's cutscenes draw a 496x248 picture at the top of
        // the screen and leave the rest black: it is centred instead (black
        // bars above and below, as a letterbox)
        if (v.x == 0 && v.y == 0 && v.w >= 495 && v.h >= 200 && v.h < 380) v.y = std::floor((384 - v.h) / 2);

        // Frustum from the viewport coefficients (spec 4.4); Vulkan clip space has Y down
        float cv = vpf(0x08), cw = vpf(0x09), io = vpf(0x0A), jo = vpf(0x0B);
        if (cv == 0 || cw == 0) { cv = 1; cw = 1; io = 0.5f; jo = 0.5f; }
        // (the widescreen culling of runtime.cpp widens only the game's own
        // viewport records: the Real3D nodes keep the 4:3 projection)
        // Now and then the game rebuilds a node from its widened record (the
        // Hoth base, a viewport per stormtrooper): that one is narrowed back
        // to 4:3, or its trooper would be drawn smaller and elsewhere for a
        // frame (a flickering double) and lose the world's lighting
        if (fov_widened_ > 1.001f && v.x == 0 && v.w >= 495 && io > 0 && jo > 0) {
            float ratio = (jo / cv) / (io / cw);   // horizontal / vertical half-angle tangents
            if (ratio > 1.15f * v.w / v.h) cv *= fov_widened_;
        }
        float l = -jo / cv, r = (1 - jo) / cv, b = -(1 - io) / cw, t = io / cw;
        const float near_z = 1e-3f;
        float* p = v.proj;
        memset(p, 0, 64);
        p[0] = 2 / (r - l);
        p[8] = (r + l) / (r - l);
        p[5] = -2 / (t - b);
        p[9] = -(t + b) / (t - b);
        p[14] = near_z;
        p[11] = -1;
        // A native scene with a field of view of its own (DOGFIGHT's cockpit
        // needs a wider one): the same for every full-screen view of the set
        // below the HUD, the stars too
        if (native_ && native_->fov > 1 && native_->fov < 170 && v.priority < 3 && v.w >= 495 && v.h >= 380 && p[5] != 0) {
            float k = 1.0f / std::tan(native_->fov * 3.14159265f / 360.0f) / std::fabs(p[5]);
            p[0] *= k;
            p[5] *= k;
        }

        v.sun[0] = vpf(0x05);
        v.sun[1] = -vpf(0x06);
        v.sun[2] = -vpf(0x04);
        v.sun_intensity = std::clamp(vpf(0x07), 0.0f, 1.0f);
        // A native scene: the set's camera stood as the native camera does
        // with its axes on the world's, so what the set gives in view space
        // (the sun, the stars' orientation) turns by the native camera's
        // rotation since: view = D * A^T * world, D = diag(1, -1, -1), so
        // turn = D * A^T * D
        float native_turn[16];
        if (native_) {
            static const float D[3] = {1, -1, -1};
            memset(native_turn, 0, 64);
            native_turn[15] = 1;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) native_turn[c * 4 + r] = D[r] * native_->cam_axes[r * 3 + c] * D[c];
            float s[3] = {v.sun[0], v.sun[1], v.sun[2]};
            for (int r = 0; r < 3; r++) v.sun[r] = native_turn[r] * s[0] + native_turn[4 + r] * s[1] + native_turn[8 + r] * s[2];
        }
        v.ambient = float((vp(0x24) >> 8) & 0xFF) / 255.0f;
        uint32_t fc = vp(0x22);
        v.fog_color[0] = float((fc >> 16) & 0xFF) / 255.0f;
        v.fog_color[1] = float((fc >> 8) & 0xFF) / 255.0f;
        v.fog_color[2] = float(fc & 0xFF) / 255.0f;
        float density = std::fabs(vpf(0x23));
        v.fog_density = density < 99999.0f ? density : 0.0f;
        v.fog_start = float(int16_t(vp(0x25) & 0xFFFF)) / 255.0f;
        v.fog_ambient = float((vp(0x25) >> 16) & 0xFF) / 255.0f;
        static const bool debug_no_fog = swt_env_on("SWT_NOFOG");   // debugging aid
        if (debug_no_fog) v.fog_density = v.fog_start = 0;
        v.scroll_fog = float(vp(0x20) & 0xFF) / 255.0f;
        v.scroll_attenuation = float(vp(0x24) & 0xFF) / 255.0f;
        v.fog_attenuation = float((vp(0x24) >> 16) & 0xFF) / 255.0f;
        uint32_t spot_fog = (vp(0x20) >> 8) & 7;   // colour index: bit 2 = R, bit 1 = G, bit 0 = B
        for (int i = 0; i < 3; i++) v.spot_fog_color[i] = float((spot_fog >> (2 - i)) & 1);
        uint32_t spot = (vp(0x20) >> 11) & 7;
        for (int i = 0; i < 3; i++) v.spot_color[i] = float((spot >> (2 - i)) & 1);
        {
            // Centre in screen pixels from the top left, radius 2047 / size pixels per axis
            float cx = float(int16_t(vp(0x1E) & 0xFFFF)) / 8.0f, cy = float(int16_t(vp(0x1D) & 0xFFFF)) / 8.0f;
            float rx = std::round(2047.0f / float(std::max(1u, vp(0x1E) >> 16)));
            float ry = std::round(2047.0f / float(std::max(1u, vp(0x1D) >> 16)));
            // Pixel -> slope through the projection: ndc = p0 * x/-z - p8, ndc_y = p5 * y/-z - p9
            v.spot_center[0] = ((cx - v.x) / v.w * 2.0f - 1.0f + p[8]) / p[0];
            v.spot_center[1] = ((cy - v.y) / v.h * 2.0f - 1.0f + p[9]) / p[5];
            v.spot_radius[0] = rx * 2.0f / (v.w * std::fabs(p[0]));
            v.spot_radius[1] = ry * 2.0f / (v.h * std::fabs(p[5]));
            float start = vpf(0x21);
            v.spot_start = start != 0 && std::isfinite(1.0f / start) ? 1.0f / start : 0.0f;
            float extent = std::fabs(vpf(0x1F));
            v.spot_extent = std::isfinite(extent) ? extent : 0.0f;
        }

        matrix_base_ = vp(0x16) & 0xFFFFFF;
        lod_base_ = vp(0x17) & 0xFFFFFF;

        // Coordinate system: GL view = C * matrix 0 (spec 4.2)
        Mat c{};
        c.m[1] = 0;
        float cm[16] = {0, 0, -1, 0,   // column 0: R.x -> GL -z
                        1, 0, 0, 0,    // column 1: R.y -> GL x
                        0, -1, 0, 0,   // column 2: R.z -> GL -y
                        0, 0, 0, 1};
        memcpy(c.m, cm, 64);
        Mat m0 = matrix(0);
        Mat base{};
        M4::mul(c.m, m0.m, base.m);
        if (native_) {   // (the stars: they turn with the native camera)
            Mat set = base;
            M4::mul(native_turn, set.m, base.m);
        }
        coord_sys_ = base;
        coord_sys_.m[12] = coord_sys_.m[13] = coord_sys_.m[14] = 0;

        opaque_.clear();
        trans_.clear();
        opaque_keys_.clear();
        trans_keys_.clear();
        viewport_key_ = addr;
        v.back_first = back_base_ = uint32_t(out_->backs.size());
        instances_.clear();
        bool own = native_ || !view_models_.empty();   // the PC's own scene in place of the game's (the stars stay)
        bool first_full = !view_drawn_ && v.priority < 3 && v.w >= 495 && v.h >= 380;
        if (!own || v.priority == 0) node_ptr(vp(0x02), base, Attribs{}, 0);
        else if (first_full && native_) {
            native_items();
            v.sun_intensity *= native_->sun;
        }
        else if (first_full) view_models(v);
        v.build_index = uint32_t(viewport_instances_.size());
        viewport_instances_.push_back(std::move(instances_));
        instances_.clear();

        auto& verts = out_->vertices;
        v.opaque_first = uint32_t(verts.size());
        v.opaque_count = uint32_t(opaque_.size());
        verts.insert(verts.end(), opaque_.begin(), opaque_.end());
        keys_.insert(keys_.end(), opaque_keys_.begin(), opaque_keys_.end());
        v.trans_first = uint32_t(verts.size());
        v.trans_count = uint32_t(trans_.size());
        verts.insert(verts.end(), trans_.begin(), trans_.end());
        keys_.insert(keys_.end(), trans_keys_.begin(), trans_keys_.end());
        v.back_count = uint32_t(out_->backs.size()) - v.back_first;
        out_->viewports.push_back(v);
    }

    uint32_t next = vp(1);
    if (next != 0x01000000 && (next & 0xFFFFFF)) viewport(next & 0xFFFFFF, depth + 1);
}

// A native scene's objects (R3DNativeScene), in the first full-screen viewport
// of the set: GL view = D * [A^T | -A^T * pos] * model-to-world
void R3DSceneBuilder::native_items() {
    view_drawn_ = true;
    native_viewport_ = viewport_key_;
    const float* a = native_->cam_axes;
    const float* p = native_->cam_pos;
    static const float D[3] = {1, -1, -1};
    Mat view{};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) view.m[c * 4 + r] = D[r] * a[r * 3 + c];
        view.m[12 + r] = -D[r] * (a[r * 3] * p[0] + a[r * 3 + 1] * p[1] + a[r * 3 + 2] * p[2]);
    }
    view.m[15] = 1;
    uint32_t saved = node_key_;
    for (const R3DNativeScene::Item& it : native_->items) {
        Mat m{};
        M4::mul(view.m, it.m, m.m);
        node_key_ = r3d_mix_key(0xD06F1647u, it.key);   // the object's own path, whatever is drawn before it
        for (int i = 0; i < it.count; i++) model(it.models[i], m, Attribs{});
    }
    node_key_ = saved;

    // Its streaks of light: each a strip facing the eye in the translucent
    // list (they cast no shadows), never thinner than a couple of pixels
    auto to_view = [](const float* t, const float* q, float* o) {
        for (int r = 0; r < 3; r++) o[r] = t[r] * q[0] + t[4 + r] * q[1] + t[8 + r] * q[2] + t[12 + r];
    };
    for (const R3DNativeScene::Beam& beam : native_->beams) {
        float a[3], b[3];
        to_view(view.m, beam.a, a);
        to_view(view.m, beam.b, b);
        if (a[2] > -0.5f && b[2] > -0.5f) continue;   // behind the eye
        float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, mid[3] = {(a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2};
        float side[3] = {d[1] * mid[2] - d[2] * mid[1], d[2] * mid[0] - d[0] * mid[2], d[0] * mid[1] - d[1] * mid[0]};
        float len = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
        if (len < 1e-6f) side[0] = 1, side[1] = side[2] = 0, len = 1;
        // As the game draws its own bolts: a solid body in its colour ending
        // in a point, and a thin yellow line along its middle. Its tail
        // narrows and fades out: seen from behind, as its own pilot sees
        // it, a blunt end near the eye looked cut off
        float waist[3], neck[3];   // where the tail ends, and where the point begins
        for (int c = 0; c < 3; c++) waist[c] = a[c] + d[c] * 0.4f, neck[c] = a[c] + d[c] * 0.9f;
        auto half = [&](const float* at) {
            float far = std::sqrt(at[0] * at[0] + at[1] * at[1] + at[2] * at[2]);
            return std::max(beam.width, beam.least * far) * 0.5f / len;
        };
        auto corner = [&](const float* at, float off, uint32_t color) {
            R3DVertex q{};
            for (int c = 0; c < 3; c++) q.pos[c] = q.prev[c] = at[c] + side[c] * off;
            q.nrm[2] = 1;
            q.color = color;
            q.flags = R3D_LUMINOUS;
            return q;
        };
        const uint32_t rgb = beam.color & 0x00FFFFFFu, body = rgb | 0xFF000000u, yellow = beam.plain ? rgb : 0x0050E6FFu, line = yellow | 0xFF000000u;
        const float wa = half(a) * 0.3f, ww = half(waist), wn = half(neck), la = wa * 0.12f, lw = ww * 0.12f, lb = half(b) * 0.12f;
        const R3DVertex strip[27] = {
            corner(a, -wa, rgb), corner(waist, -ww, body), corner(waist, ww, body),
            corner(a, -wa, rgb), corner(waist, ww, body), corner(a, wa, rgb),
            corner(waist, -ww, body), corner(neck, -wn, body), corner(neck, wn, body),
            corner(waist, -ww, body), corner(neck, wn, body), corner(waist, ww, body),
            corner(neck, -wn, body), corner(b, 0, body), corner(neck, wn, body),
            corner(a, -la, yellow), corner(waist, -lw, line), corner(waist, lw, line),
            corner(a, -la, yellow), corner(waist, lw, line), corner(a, la, yellow),
            corner(waist, -lw, line), corner(b, -lb, line), corner(b, lb, line),
            corner(waist, -lw, line), corner(b, lb, line), corner(waist, lw, line),
        };
        for (int k = 0; k < 27; k++) {
            trans_.push_back(strip[k]);
            // (a key of its own: the next frame finds where each corner was)
            trans_keys_.push_back(0xBEA3000000000000ull | uint64_t(beam.key) << 8 | uint64_t(k));
        }
    }
    // Its explosions, for r3d_swt_explosions: where each is in this view and
    // where it was in the last one
    const bool follows = out_->frame == native_view_frame_ + 1;
    for (const R3DNativeScene::Blast& blast : native_->blasts) {
        R3DScene::Blast o{};
        to_view(view.m, blast.pos, o.at);
        to_view(follows ? native_view_was_ : view.m, blast.pos, o.was);
        o.radius = blast.radius;
        o.frame = blast.frame;
        out_->blasts.push_back(o);
    }
    out_->blast_viewport = viewport_key_;
    memcpy(native_view_was_, view.m, sizeof(native_view_was_));
    native_view_frame_ = out_->frame;
}

// A native scene's things fixed to the camera (R3DNativeScene::fixed and
// lights: DOGFIGHT's cockpit and its screen), in a viewport of their own
// after every other: the scene's projection, the HUD's priority (drawn last,
// over a cleared depth: nothing of the world comes before them, and the
// world's ambient occlusion and atmosphere leave them alone). They do not
// move on the screen, so they need no pairing with the previous frame.
void R3DSceneBuilder::native_fixed(R3DScene& out) {
    if ((!native_->fixed || native_->fixed->empty()) && native_->lights.empty() && native_->holo.empty() && native_->marks.empty()) return;
    const R3DViewport* scene = nullptr;
    for (const R3DViewport& v : out.viewports)
        if (v.node == native_viewport_) scene = &v;
    if (!scene) return;
    R3DViewport v;
    memcpy(v.proj, scene->proj, sizeof(v.proj));
    v.priority = 3;
    v.x = scene->x, v.y = scene->y, v.w = scene->w, v.h = scene->h;
    v.node = scene->node;
    v.build_index = UINT32_MAX;   // (no models of the game's in it)
    // Lit by the set's sun over a floor, so the side away from the sun is not
    // black. R3D_NO_SHADOW without R3D_WORLD: with ray tracing the sun's
    // shadows on them are those of the scene's casters (r3d.frag)
    const float* sun = scene->sun;
    float sun_len = std::sqrt(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
    for (int i = 0; i < 3; i++) v.sun[i] = sun_len > 0 ? sun[i] / sun_len : 0;
    const float floor = native_->fixed_light[0];
    v.sun_intensity = sun_len > 0 ? native_->fixed_light[1] : 0;
    v.ambient = floor;

    // They stand where the scene says now, and stood where it said in the
    // frame before (the display goes from one to the other)
    const float* m = native_->fixed_m;
    const bool follows = out.frame == fixed_frame_ + 1;
    const float* was = follows ? fixed_m_ : m;
    auto place = [](const float* t, const float* p, float* o) {
        for (int r = 0; r < 3; r++) o[r] = t[r] * p[0] + t[4 + r] * p[1] + t[8 + r] * p[2] + t[12 + r];
    };
    auto turn = [](const float* t, const float* p, float* o) {
        for (int r = 0; r < 3; r++) o[r] = t[r] * p[0] + t[4 + r] * p[1] + t[8 + r] * p[2];
    };

    if (fixed_src_ != native_->fixed) {
        fixed_src_ = native_->fixed;
        fixed_.clear();
        if (fixed_src_)
            for (const R3DNativeScene::Mesh& mesh : *fixed_src_) {
                uint32_t slot = !mesh.texture.empty() && images_ ? images_->add_file(mesh.texture) : 0;
                for (const R3DNativeScene::Vertex& q : mesh.verts) {
                    R3DVertex o{};
                    memcpy(o.uv, q.uv, 8);
                    o.color = q.color;
                    o.flags = R3D_NO_SHADOW | (slot ? R3D_TEXTURED : 0);
                    o.tex = slot ? r3d_native_tex(slot) : 0;
                    fixed_.push_back(o);
                }
            }
    }
    if (fixed_src_) {
        size_t i = 0;
        for (const R3DNativeScene::Mesh& mesh : *fixed_src_)
            for (const R3DNativeScene::Vertex& q : mesh.verts) {
                R3DVertex& o = fixed_[i++];
                place(m, q.pos, o.pos);
                place(was, q.pos, o.prev);
                turn(m, q.nrm, o.nrm);
            }
    }

    auto& verts = out.vertices;
    v.opaque_first = uint32_t(verts.size());
    verts.insert(verts.end(), fixed_.begin(), fixed_.end());
    // The lamps: their image where its alpha is solid, glowing, as bright as
    // their colour says (R3D_FIXED_SHADE on a luminous polygon: 1 + shade + the viewport's ambient)
    uint32_t lamp_slot = !native_->lamps.empty() && !native_->lamp_texture.empty() && images_ ? images_->add_file(native_->lamp_texture) : 0;
    if (lamp_slot)
        for (const R3DNativeScene::Vertex& q : native_->lamps) {
            R3DVertex o{};
            place(m, q.pos, o.pos);
            place(was, q.pos, o.prev);
            memcpy(o.uv, q.uv, 8);
            o.color = 0xFFFFFFFFu;
            o.shade = float(q.color & 0xFF) / 255.0f - 1.0f - floor;
            o.flags = R3D_TEXTURED | R3D_ALPHA_TEST | R3D_LUMINOUS | R3D_FIXED_SHADE;
            o.tex = r3d_native_tex(lamp_slot);
            verts.push_back(o);
        }
    for (const R3DNativeScene::Vertex& q : native_->lights) {
        R3DVertex o{};
        place(m, q.pos, o.pos);
        place(was, q.pos, o.prev);
        o.color = q.color;
        o.shade = -floor;   // (its colour as it is)
        o.flags = R3D_LUMINOUS | R3D_FIXED_SHADE;
        verts.push_back(o);
    }
    // The marks: where the scene says, with no sway; from where they were in
    // the frame before when they are the same ones
    {
        const bool same = follows && marks_was_.size() == native_->marks.size();
        for (size_t i = 0; i < native_->marks.size(); i++) {
            const R3DNativeScene::Vertex& q = native_->marks[i];
            R3DVertex o{};
            memcpy(o.pos, q.pos, 12);
            memcpy(o.prev, same ? marks_was_[i].pos : q.pos, 12);
            o.color = q.color;
            o.shade = -floor;
            o.flags = R3D_LUMINOUS | R3D_FIXED_SHADE;
            verts.push_back(o);
        }
        marks_was_ = native_->marks;
    }
    v.opaque_count = uint32_t(verts.size()) - v.opaque_first;
    v.trans_first = uint32_t(verts.size());
    // The lamps' halos: see-through, the colour of the lamps' image where
    // each says, as solid as its vertices' alpha
    if (lamp_slot)
        for (const R3DNativeScene::Vertex& q : native_->halos) {
            R3DVertex o{};
            place(m, q.pos, o.pos);
            place(was, q.pos, o.prev);
            memcpy(o.uv, q.uv, 8);
            o.color = q.color;
            o.shade = -floor;
            o.flags = R3D_TEXTURED | R3D_LUMINOUS | R3D_FIXED_SHADE;
            o.tex = r3d_native_tex(lamp_slot);
            verts.push_back(o);
        }
    for (const R3DNativeScene::Vertex& q : native_->holo) {
        R3DVertex o{};
        place(m, q.pos, o.pos);
        place(was, q.pos, o.prev);
        o.color = q.color;
        o.shade = -floor;
        o.spec = native_->holo_time;
        o.flags = R3D_LUMINOUS | R3D_FIXED_SHADE | R3D_NO_SHADOW;   // (untextured, luminous, not of the world: a hologram to r3d.frag)
        verts.push_back(o);
    }
    v.trans_count = uint32_t(verts.size()) - v.trans_first;
    out.polygons += (v.opaque_count + v.trans_count) / 3;
    out.viewports.push_back(v);
    // Their light on what is near (the shader's glow lights: the lightsabres' in the duels)
    for (const R3DNativeScene::Glow& g : native_->glows) {
        if (out.glows.size() >= size_t(R3DScene::MAX_GLOWS)) break;
        R3DScene::Glow o{};
        place(m, g.pos, o.a);
        memcpy(o.b, o.a, 12);
        memcpy(o.color, g.color, 12);
        o.radius = g.radius;
        o.strength = g.strength;
        out.glows.push_back(o);
    }
    if (native_->casters && !native_->casters->empty() && fixed_src_) {
        out.casters = native_->casters;
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) out.casters_m[r * 4 + c] = m[c * 4 + r], out.casters_was[r * 4 + c] = was[c * 4 + r];
    }
    memcpy(fixed_m_, m, sizeof(fixed_m_));
    fixed_frame_ = out.frame;
}

// --view-model (debugging aid): the models asked for, alone before the
// camera of the first full-screen viewport of the scene (the stars, priority
// 0, stay; everything else is left out), turned and as far away as fills the view
void R3DSceneBuilder::view_models(const R3DViewport& v) {
    view_drawn_ = true;
    const float DEG = 3.14159265f / 180.0f;
    float yaw = view_yaw_;
    if (!std::isfinite(yaw)) {   // none given: a turn every 8 seconds (a scene built once, as --replay's, stays still)
        using clock = std::chrono::steady_clock;
        static const clock::time_point start = clock::now();
        yaw = std::chrono::duration<float>(clock::now() - start).count() * 45.0f;
    }
    float cy = std::cos(yaw * DEG), sy = std::sin(yaw * DEG), cp = std::cos(view_pitch_ * DEG), sp = std::sin(view_pitch_ * DEG);
    // GL view = T * Rx(pitch) * Ry(yaw) * C. C: the models' own axes to GL. The
    // ships point along their z with y up and x to the left (seen with the
    // viewport's C, which is for the camera's matrix, they stood on their
    // noses): turned half a turn about y, so they are seen from behind, upright
    float ry[16] = {cy, 0, -sy, 0, 0, 1, 0, 0, sy, 0, cy, 0, 0, 0, 0, 1};
    float rx[16] = {1, 0, 0, 0, 0, cp, sp, 0, 0, -sp, cp, 0, 0, 0, 0, 1};
    float cm[16] = {-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1};
    Mat r{}, m{};
    M4::mul(rx, ry, r.m);
    M4::mul(r.m, cm, m.m);
    for (uint32_t addr : view_models_) model(addr, m, Attribs{});
    // Centred on its bounding box, at the distance where its sphere fits the view
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (auto* list : {&opaque_, &trans_})
        for (const R3DVertex& p : *list)
            for (int i = 0; i < 3; i++) lo[i] = std::min(lo[i], p.pos[i]), hi[i] = std::max(hi[i], p.pos[i]);
    if (opaque_.empty() && trans_.empty()) {
        static bool told = false;
        if (!told) printf("[view] nothing drawn (no polygons at those addresses)\n");
        told = true;
        return;
    }
    float centre[3], radius = 0;
    for (int i = 0; i < 3; i++) centre[i] = (lo[i] + hi[i]) * 0.5f;
    for (auto* list : {&opaque_, &trans_})
        for (const R3DVertex& p : *list) {
            float d[3] = {p.pos[0] - centre[0], p.pos[1] - centre[1], p.pos[2] - centre[2]};
            radius = std::max(radius, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        }
    float narrow = std::max(std::fabs(v.proj[0]), std::fabs(v.proj[5]));
    float dist = 1.15f * radius * std::sqrt(1.0f + narrow * narrow);
    for (auto* list : {&opaque_, &trans_})
        for (R3DVertex& p : *list) {
            p.pos[0] -= centre[0], p.pos[1] -= centre[1];
            p.pos[2] += -dist - centre[2];
        }
    for (R3DInstance& in : instances_) in.origin[0] -= centre[0], in.origin[1] -= centre[1], in.origin[2] += -dist - centre[2];
    static bool told = false;
    if (!told) {
        printf("[view] %zu model(s): %zu polygons, radius %.2f, size %.2f x %.2f x %.2f (view x, y, z), seen from %.2f\n",
               view_models_.size(), out_->polygons, radius, hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], dist);
        for (const R3DInstance& in : instances_) printf("[view]   model %06X: %u polygons\n", in.start & 0xFFFFFF, in.polygons);
        fflush(stdout);
        told = true;
    }
}

void R3DSceneBuilder::node_ptr(uint32_t ptr, const Mat& m, const Attribs& a, int depth) {
    uint32_t addr = ptr & 0xFFFFFF;
    if (!addr) return;
    switch ((ptr >> 24) & 5) {
    case 0: node(addr, m, a, depth); break;
    case 1: model(addr, m, a); break;
    case 4: pointer_list(addr, m, a, depth); break;
    default: break;
    }
}

void R3DSceneBuilder::pointer_list(uint32_t addr, const Mat& m, const Attribs& a, int depth) {
    for (uint32_t i = 0; i < 0x10000; i++) {
        uint32_t e = rd_.cull(addr + i);
        if (!(e & 0x01000000)) node(e & 0xFFFFFF, m, a, depth + 1);
        if (e & 0x02000000) break;
    }
}

void R3DSceneBuilder::node(uint32_t addr, const Mat& parent, Attribs a, int depth) {
    if (depth > 1024 || !rd_.cull_valid(addr)) return;
    uint32_t w[10];
    for (int i = 0; i < 10; i++) w[i] = rd_.cull(addr + i);
    if ((w[0] & 3) == 0) return;               // viewport reached as a node
    if ((w[0] & 0x300) == 0x300) return;       // discarded with its children

    // Siblings first (spec 3.2)
    uint32_t sib = w[8] & 0x1FFFFFF;
    bool colour_table_node = (w[0] & 7) == 6, point_ref = w[0] & 0x10000000;
    if ((!colour_table_node || point_ref) && !(sib & 0x1000000) && sib) node(sib, parent, a, depth + 1);

    // Interpolation key of everything below this node
    struct KeyScope {
        uint32_t& key;
        uint32_t saved;
        ~KeyScope() { key = saved; }
    } key_scope{node_key_, node_key_};
    node_key_ = r3d_mix_key(node_key_, addr);
    // The nodes above the models drawn from here (the model catalogue)
    struct ParentScope {
        std::vector<uint32_t>& stack;
        ~ParentScope() { stack.pop_back(); }
    } parent_scope{node_stack_};
    node_stack_.push_back(addr);

    if (w[0] & 0x04)
        color_table_ = ((w[3] >> 19) | ((w[7] >> 28) << 13) | ((w[8] >> 25) << 17)) & 0x0FFFFF;

    if (w[1] & 1) a.model_scale = as_float(w[1] & ~3u);
    if (w[1] & 2) a.no_cull = true;
    if (w[2] & 0x8000) {
        a.tex_x = 32 * ((w[2] >> 7) & 0x3F);
        a.tex_y = 32 * (w[2] & 0x1F);
        a.page = (w[2] >> 14) & 1;
    }

    Mat m = parent;
    if (w[0] & 0x10) {
        Mat t{};
        M4::identity(t.m);
        t.m[12] = as_float(w[4]);
        t.m[13] = as_float(w[5]);
        t.m[14] = as_float(w[6]);
        M4::mul(parent.m, t.m, m.m);
    } else if (w[3] & 0xFFF) {
        Mat n = matrix(w[3] & 0xFFF);
        M4::mul(parent.m, n.m, m.m);
    }
    if (w[0] & 0x80) {   // reset matrix: keep translation and scale, rotation = coordinate system
        float len[3];
        for (int c = 0; c < 3; c++)
            len[c] = std::sqrt(m.m[c * 4] * m.m[c * 4] + m.m[c * 4 + 1] * m.m[c * 4 + 1] + m.m[c * 4 + 2] * m.m[c * 4 + 2]);
        Mat r = coord_sys_;
        for (int c = 0; c < 3; c++)
            for (int i = 0; i < 3; i++) r.m[c * 4 + i] *= len[c];
        r.m[12] = m.m[12];
        r.m[13] = m.m[13];
        r.m[14] = m.m[14];
        m = r;
    }

    // LOD selection from the blend radius and the distance to the camera
    uint32_t lod_index = (w[3] >> 12) & 0x7F;
    bool no_lod = lod_index == 0x7F;
    float dist = std::sqrt(m.m[12] * m.m[12] + m.m[13] * m.m[13] + m.m[14] * m.m[14]);
    float blend_r = float16(w[9] >> 16) * a.model_scale;
    // Star Wars Trilogy: the detail (the Death Star trench's raised panels)
    // switched on 1.4 times as far as the game asks, fading in there as it does
    // (SWT_LOD=1 keeps the original distances)
    static const float lod_far = [] {
        const char* e = swt_env("SWT_LOD");
        float f = e ? float(atof(e)) : 1.4f;   // (2 hung the window in the trench: too many polygons)
        return f > 0.1f ? f : 1.0f;
    }();
    float lod_scale = (a.no_cull || no_lod || dist == 0) ? 1e30f : std::max(0.0f, blend_r / dist) * lod_far;
    float del[4], fac[4];
    for (int k = 0; k < 4; k++) {
        del[k] = rd_.cullf(lod_base_ + lod_index * 8 + k * 2);
        fac[k] = rd_.cullf(lod_base_ + lod_index * 8 + k * 2 + 1);
    }
    // (SWT_LOD_FADE: how much longer the detail takes to fade in, 1 = the game's)
    static const float lod_fade = [] {
        const char* e = swt_env("SWT_LOD_FADE");
        float f = e ? float(atof(e)) : 4.0f;
        return f >= 1.0f ? f : 1.0f;
    }();
    static const bool debug_no_lod = swt_env_on("SWT_NOLOD");   // debugging aid
    if (!debug_no_lod && !a.no_cull && !no_lod && lod_scale < del[3]) return;   // too far away

    uint32_t child = w[7] & 0x07FFFFFF;
    if (w[0] & 0x08) {   // 4-entry LOD table
        uint32_t table = child & 0xFFFFFF;
        uint32_t entry[4];
        for (int k = 0; k < 4; k++) entry[k] = rd_.cull(table + k);
        int k = 0;
        for (; k < 3; k++)
            if (lod_scale >= del[k] && (entry[k] & 0x01000000)) break;
        // Star Wars Trilogy: the detail fades in over a stretch four times as
        // long (the trench's raised panels popped in), over the plainer model
        // kept solid under it (both see-through, the trench showed holes)
        bool soft = lod_fade > 1.0f;
        float fade = std::clamp(fac[k] / (soft ? lod_fade : 1.0f) * (lod_scale - del[k]), 0.0f, 1.0f);
        if (no_lod || a.no_cull || fade > 31.0f / 32.0f) fade = 1;
        else if (fade < 1.0f / 32.0f) fade = 0;
        float parent_alpha = a.alpha;
        bool models = child & 0x01000000;
        // Identify the table independently of the selected entry. Only
        // rigid VROM geometry can use a previous node transform.
        uint32_t lod = 0;
        if (follow_lods_ && models) {
            lod = r3d_mix_key(node_key_, viewport_key_);
            for (uint32_t e : entry) lod = r3d_mix_key(lod, e);
        }
        auto visit = [&](uint32_t e, float alpha) {
            Attribs b = a;
            b.alpha = alpha;
            if (models) model(e & 0xFFFFFF, m, b, lod);
            else node(e & 0xFFFFFF, m, b, depth + 1);
        };
        if (fade > 0) visit(entry[k], parent_alpha * fade);
        if (fade < 1 && k != 3) visit(entry[k + 1], soft ? parent_alpha : parent_alpha * (1 - fade));
    } else {
        // (Star Wars Trilogy: softer too, as above)
        float stretch = lod_fade > 1.0f ? lod_fade : 1.0f;
        if (!no_lod && !a.no_cull) a.alpha *= std::clamp(fac[3] / stretch * (lod_scale - del[3]), 0.0f, 1.0f);
        node_ptr(child, m, a, depth + 1);
    }
}

void R3DSceneBuilder::model(uint32_t addr, const Mat& m, const Attribs& a, uint32_t lod) {
    if (a.alpha <= 0) return;
    // Rotation part used for normals; normals are divided by the model scale
    float inv_scale = a.model_scale != 0 ? 1.0f / a.model_scale : 1.0f;
    uint32_t end = (addr & 0xFFFFFF) < 0x100000 ? 0x100000 : 0x1000000;
    int tex_w = 32, tex_h = 32;
    float uv_scale = 1.0f / 8;
    uint32_t path = r3d_mix_key(addr, viewport_key_);
    uint64_t instance = uint64_t(instance_key(addr)) << 32;
    uint32_t drawn = 0;
    const uint32_t start_addr = addr;
    const uint32_t back_from = uint32_t(out_->backs.size()) - back_base_;
    uint32_t opaque_from = uint32_t(opaque_.size()), trans_from = uint32_t(trans_.size());

    for (int guard = 0; guard < 65536; guard++) {
        uint32_t h[7];
        for (int i = 0; i < 7; i++) h[i] = model_word(addr + i);
        if (h[6] == 0) break;
        int nverts = (h[0] & 0x40) ? 4 : 3;
        int shared = __popcnt(h[0] & 0xF);
        if (addr + 7 + 4 * uint32_t(std::max(0, nverts - shared)) > end) break;

        // Texture state of this polygon (affects reused vertices' UVs as well)
        int wcode = (h[3] >> 3) & 7, hcode = h[3] & 7;
        if (wcode > 5) wcode = 0;
        if (hcode > 5) hcode = 0;
        tex_w = 32 << wcode;
        tex_h = 32 << hcode;
        uv_scale = (h[1] & 0x40) ? 1.0f : 1.0f / 8;

        bool smooth = h[1] & 0x08;
        bool fixed_shading = (h[1] & 0x20) && !smooth;
        bool specular = h[0] & 0x80;
        float face[3] = {fixed_normal(h[1]), fixed_normal(h[2]), fixed_normal(h[3])};

        PrevVertex v[4];
        int j = 0;
        for (int i = 0; i < 4; i++)
            if ((h[0] >> i) & 1) v[j++] = prev_[i];
        uint32_t p = addr + 7;
        for (; j < nverts; j++) {
            uint32_t x = model_word(p), y = model_word(p + 1), z = model_word(p + 2), t = model_word(p + 3);
            p += 4;
            v[j].pos[0] = float(int32_t(x) >> 8) / 2048.0f;
            v[j].pos[1] = float(int32_t(y) >> 8) / 2048.0f;
            v[j].pos[2] = float(int32_t(z) >> 8) / 2048.0f;
            v[j].nrm[0] = vertex_normal(x);
            v[j].nrm[1] = vertex_normal(y);
            v[j].nrm[2] = vertex_normal(z);
            v[j].shade = specular ? float(x & 0xFF) / 255.0f : vertex_normal(x);
            v[j].u = uint16_t(t >> 16);
            v[j].v = uint16_t(t & 0xFFFF);
        }
        if (!smooth)
            for (int i = 0; i < nverts; i++) memcpy(v[i].nrm, face, 12);
        for (int i = 0; i < 4; i++) prev_[i] = v[i];
        addr = p;

        bool last = h[1] & 0x04;
        bool discard = (h[0] & 0x300) == 0x300;
        if (!discard) {
            out_->polygons++;
            drawn++;
            // Colour and alpha
            uint32_t r, g, b;
            if (h[1] & 0x02) {
                r = h[4] >> 24;
                g = (h[4] >> 16) & 0xFF;
                b = (h[4] >> 8) & 0xFF;
            } else {
                uint32_t c = rd_.poly(color_table_ + ((h[4] >> 8) & 0xFFF));
                r = (c >> 16) & 0xFF;
                g = (c >> 8) & 0xFF;
                b = c & 0xFF;
            }
            bool poly_alpha = !(h[6] & 0x800000);
            float alpha = poly_alpha ? float((h[6] >> 18) & 0x3F) / 32.0f : 1.0f;
            if (h[0] & 0x200) alpha *= 0.5f;
            alpha = std::min(1.0f, alpha * a.alpha);
            if (alpha > 0) {
                uint32_t color = r | g << 8 | b << 16 | uint32_t(alpha * 255.0f + 0.5f) << 24;

                bool textured = h[6] & 0x400;
                uint32_t fmt = (h[6] >> 7) & 7;
                bool contour = h[6] & 0x80000000;
                if (contour && fmt >= 1 && fmt <= 4) fmt += 7;
                int tx = 32 * (int(((h[4] & 0x1F) << 1) | ((h[5] >> 7) & 1))) + a.tex_x;
                int ty = 32 * int(h[5] & 0x1F) + a.tex_y;
                int page = int((h[4] >> 6) & 1) ^ a.page;
                uint32_t tex = uint32_t(tx & 2047) | uint32_t((ty + 1024 * page) & 2047) << 11 |
                               uint32_t(wcode) << 22 | uint32_t(hcode) << 25 | fmt << 28;

                bool tex_alpha = (h[6] & 7) != 0;
                uint32_t flags = 0;
                if (textured) flags |= R3D_TEXTURED;
                if (contour) flags |= R3D_ALPHA_TEST;
                if (h[2] & 2) flags |= R3D_MIRROR_U;
                if (h[2] & 1) flags |= R3D_MIRROR_V;
                if (h[3] & 0x80) flags |= R3D_SMOOTH_U;
                if (h[3] & 0x40) flags |= R3D_SMOOTH_V;
                if (h[6] & 0x10000) flags |= R3D_LUMINOUS;
                if (fixed_shading) flags |= R3D_FIXED_SHADE;
                if (specular) flags |= R3D_SPECULAR;
                if (tex_alpha) flags |= R3D_TEX_ALPHA;
                flags |= ((h[6] >> 5) & 3) << R3D_SHININESS_SHIFT;
                if (((h[6] >> 24) & 0x7F) == 2) flags |= R3D_INVERT_RGB;
                if (h[4] & 0x80) flags |= R3D_TRANSLATOR;
                float fog = float((h[6] >> 11) & 0x1F) / 16.0f;
                float spec_coef = float(h[0] >> 26) / 63.0f;

                // To view space
                R3DVertex out[4];
                for (int i = 0; i < nverts; i++) {
                    M4::point(m.m, v[i].pos, out[i].pos);
                    float n[3];
                    M4::vec(m.m, v[i].nrm, n);
                    for (int k = 0; k < 3; k++) out[i].nrm[k] = n[k] * inv_scale;
                    out[i].uv[0] = float(v[i].u) * uv_scale / float(tex_w);
                    out[i].uv[1] = float(v[i].v) * uv_scale / float(tex_h);
                    out[i].color = color;
                    out[i].tex = tex;
                    out[i].flags = flags;
                    out[i].shade = v[i].shade;
                    out[i].fog = fog;
                    out[i].spec = spec_coef;
                }
                // Back-face test with the face normal (spec 5.4)
                float fn[3];
                M4::vec(m.m, face, fn);
                float facing = out[0].pos[0] * fn[0] + out[0].pos[1] * fn[1] + out[0].pos[2] * fn[2];
                bool double_sided = h[1] & 0x10;
                // A solid polygon with texture alpha goes to both passes: its
                // solid texels are drawn opaque (and occlude by depth), the
                // others translucent (spec 7.2)
                bool translucent = poly_alpha || a.alpha < 1.0f;
                uint64_t poly_key = instance | (uint64_t(guard) << 3);
                auto emit_to = [&](std::vector<R3DVertex>& list, std::vector<uint64_t>& keys, const R3DVertex* q,
                                   uint64_t key) {
                    list.push_back(q[0]);
                    list.push_back(q[1]);
                    list.push_back(q[2]);
                    if (nverts == 4) {
                        list.push_back(q[0]);
                        list.push_back(q[2]);
                        list.push_back(q[3]);
                    }
                    for (int c = 0; c < (nverts == 4 ? 6 : 3); c++) keys.push_back(key | uint64_t(c));
                };
                auto emit = [&](R3DVertex* q) {
                    if (!translucent) emit_to(opaque_, opaque_keys_, q, poly_key);
                    // Both passes of a texture-alpha face share its single culled history.
                    if (translucent || tex_alpha)
                        emit_to(trans_, trans_keys_, q, translucent || !keep_backs_ ? poly_key | (1ull << 31) : poly_key);
                };
                // SWT_HIDE_TEX=a,b,... (debugging aid): polygons with those texture
                // words (as out/scene.txt and the F9 .txt print them) are not drawn
                static const std::vector<uint32_t> hide_tex = [] {
                    std::vector<uint32_t> list;
                    if (const char* e = swt_env("SWT_HIDE_TEX"))
                        for (const char* q = e; *q;) {
                            char* end = nullptr;
                            unsigned long w = strtoul(q, &end, 16);
                            if (end == q) break;
                            list.push_back(uint32_t(w));
                            q = *end ? end + 1 : end;
                        }
                    return list;
                }();
                if (!hide_tex.empty() && std::find(hide_tex.begin(), hide_tex.end(), tex) != hide_tex.end()) {
                } else if (facing <= 0) emit(out);
                else if (double_sided || keep_backs_) {
                    for (int i = 0; i < nverts; i++)
                        for (int k = 0; k < 3; k++) out[i].nrm[k] = -out[i].nrm[k];
                    if (double_sided) emit(out);
                    // Keep a texture-alpha face once, even if drawn in two passes.
                    else emit_to(out_->backs, back_keys_, out, translucent ? poly_key | (1ull << 31) : poly_key);
                }
            }
        }
        if (last) break;
    }
    if (drawn) {   // world tracking: where this model is and how it is turned
        R3DInstance in{uint32_t(instance >> 32), addr, {}, {m.m[12], m.m[13], m.m[14]}, drawn,
                    {opaque_from, uint32_t(opaque_.size())}, {trans_from, uint32_t(trans_.size())}};
        for (int c = 0; c < 3; c++) {
            const float* col = m.m + c * 4;
            float len = std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]);
            for (int i = 0; i < 3; i++) in.axes[c * 3 + i] = len > 0 ? col[i] / len : 0;
        }
        const float* q = m.m;
        float det = q[0] * (q[5] * q[10] - q[9] * q[6]) - q[4] * (q[1] * q[10] - q[9] * q[2]) +
                    q[8] * (q[1] * q[6] - q[5] * q[2]);
        float size = 1;
        for (int c = 0; c < 3; c++)
            size *= std::sqrt(q[c * 4] * q[c * 4] + q[c * 4 + 1] * q[c * 4 + 1] + q[c * 4 + 2] * q[c * 4 + 2]);
        in.flat = size > 0 && std::fabs(det) < 1e-3f * size;
        in.path = path;
        in.start = start_addr;
        if (lod && start_addr >= 0x100000) {
            // The transpose in track_lods is an inverse only for an orthonormal basis.
            bool rigid = true;
            for (int c = 0; c < 3; ++c)
                for (int r = 0; r <= c; ++r) {
                    float dot = 0;
                    for (int j = 0; j < 3; ++j) dot += q[c * 4 + j] * q[r * 4 + j];
                    if (std::fabs(dot - (c == r ? 1.0f : 0.0f)) > 0.001f) rigid = false;
                }
            if (rigid) in.lod = lod;
        }
        in.back[0] = back_from;
        in.back[1] = uint32_t(out_->backs.size()) - back_base_;
        instances_.push_back(in);
        if (live_effects_ && r3d_catalog_on()) {
            uint32_t parents[4];
            R3DCatalogModel c;
            c.model = start_addr;
            c.polygons = drawn;
            c.priority = viewport_priority_;
            c.viewport = viewport_key_;
            c.tex_x = a.tex_x, c.tex_y = a.tex_y, c.page = a.page;
            c.model_scale = a.model_scale;
            c.matrix_scale = std::sqrt(m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2]);
            for (int i = 0; i < 3; i++) c.origin[i] = m.m[12 + i];
            for (; c.parent_count < 4 && c.parent_count < int(node_stack_.size()); c.parent_count++)
                parents[c.parent_count] = node_stack_[node_stack_.size() - 1 - c.parent_count];
            c.parents = parents;
            r3d_catalog_add(c, opaque_.data() + opaque_from, uint32_t(opaque_.size()) - opaque_from, trans_.data() + trans_from,
                            uint32_t(trans_.size()) - trans_from, out_->frame);
        }
    }
}
