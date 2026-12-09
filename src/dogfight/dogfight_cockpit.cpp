// DOGFIGHT's cockpit: a 3D model (models/cockpit/cockpit.mesh, made by
// tools/import_cockpit.py from MichaelEGA's X-Wing Cockpit, Open Galaxy
// project, CC BY 4.0; another can be imported the same way) fixed round the
// camera, and what its screen shows, drawn as glowing rectangles just over the
// model's screen (a texture would have to be uploaded again at every change).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "dogfight.h"
#include "dogfight_font.h"

namespace {

using Vertex = R3DNativeScene::Vertex;

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 unit(V3 a) {
    float l = std::sqrt(dot(a, a));
    return l > 0 ? a * (1 / l) : V3{0, 0, 1};
}
V3 at(const float* p) { return {p[0], p[1], p[2]}; }

// The model's screen in view space: a corner, its sides and what faces the eye
struct Panel {
    bool found = false;
    V3 top_left, right, down, out;   // right and down: the whole side; out: a unit
    float aspect = 1.4f;             // width over height
};

// A lamp or LED of the model: the triangles of the "Glow" group that touch one another
struct Lamp {
    V3 centre, facing;
    float area = 0;      // square metres
    uint32_t seed = 0;   // how it blinks
    float uv[2] = {};    // a place of its own in the lamps' image (the middle of its biggest triangle): its colour
    float biggest = 0;
};

struct Cockpit {
    bool on = false;
    std::shared_ptr<const std::vector<R3DNativeScene::Mesh>> meshes;
    std::shared_ptr<const std::vector<float>> casters;   // every triangle of it, three corners each (the sun's shadows inside)
    Panel panel;
    Panel heat;   // the narrow slot left of the screen: the cannons' heat
    float fov = 52;
    std::string lamp_texture;
    std::vector<Vertex> lamp_verts;     // three a triangle
    std::vector<uint32_t> lamp_of;      // per triangle: its lamp
    std::vector<Lamp> lamps;
    std::vector<R3DNativeScene::Glow> glows;   // the light of the biggest lamps on what is near
};
Cockpit g_cockpit;

// The screen's picture, in its own pixels (y downwards), as rectangles
struct Display {
    const Panel& p;
    std::vector<Vertex>& out;
    float w, h;   // its size in pixels
    void box(float x0, float y0, float x1, float y1, uint32_t color, float lift = 1) {
        // (what is drawn later lies a little nearer the eye: letters over their ground)
        V3 base = p.top_left + p.out * (lift * 0.02f * std::sqrt(dot(p.down, p.down)));
        auto corner = [&](float x, float y) {
            V3 q = base + p.right * (x / w) + p.down * (y / h);
            Vertex v;
            v.pos[0] = q.x, v.pos[1] = q.y, v.pos[2] = q.z;
            v.color = color;
            return v;
        };
        Vertex a = corner(x0, y0), b = corner(x1, y0), c = corner(x1, y1), d = corner(x0, y1);
        for (const Vertex& v : {a, b, c, a, c, d}) out.push_back(v);
    }
    // A line `width` pixels thick
    void line(float x0, float y0, float x1, float y1, uint32_t color, float width = 1, float lift = 1) {
        float dx = x1 - x0, dy = y1 - y0, l = std::sqrt(dx * dx + dy * dy);
        if (l < 1e-4f) return;
        float nx = -dy / l * width * 0.5f, ny = dx / l * width * 0.5f;
        V3 base = p.top_left + p.out * (lift * 0.02f * std::sqrt(dot(p.down, p.down)));
        auto corner = [&](float x, float y) {
            V3 q = base + p.right * (x / w) + p.down * (y / h);
            Vertex v;
            v.pos[0] = q.x, v.pos[1] = q.y, v.pos[2] = q.z;
            v.color = color;
            return v;
        };
        Vertex a = corner(x0 + nx, y0 + ny), b = corner(x1 + nx, y1 + ny), c = corner(x1 - nx, y1 - ny), d = corner(x0 - nx, y0 - ny);
        for (const Vertex& v : {a, b, c, a, c, d}) out.push_back(v);
    }
    // The outline of a rectangle
    void frame(float x0, float y0, float x1, float y1, uint32_t color, float width = 1, float lift = 1) {
        const float e = width * 0.5f;
        line(x0 - e, y0, x1 + e, y0, color, width, lift);
        line(x0 - e, y1, x1 + e, y1, color, width, lift);
        line(x0, y0, x0, y1, color, width, lift);
        line(x1, y0, x1, y1, color, width, lift);
    }
    // Letters `size` pixels to the dot; returns the x after the text
    float text(float x, float y, const char* s, uint32_t color, float size = 1) {
        for (const char* c = s; *c; c++, x += 6 * size) {
            for (const DogfightGlyph& g : DOGFIGHT_GLYPHS) {
                if (g.c != *c) continue;
                for (int r = 0; r < 7; r++)
                    for (int i = 0; i < 5; i++) {
                        if (g.rows[r][i] != '#') continue;
                        int j = i;   // a run of lit dots is one rectangle
                        while (j < 5 && g.rows[r][j] == '#') j++;
                        box(x + i * size, y + r * size, x + j * size, y + (r + 1) * size, color, 2);
                        i = j;
                    }
                break;
            }
        }
        return x;
    }
};

// RGBA8, R in the low byte
// The screen is drawn as the films' targeting computer: orange-red lines on
// black, yellow figures
constexpr uint32_t GROUND = 0xFF03050Eu, LINE = 0xFF1848FFu, YELLOW = 0xFF30E0F0u, DIM = 0xFF081C68u;
constexpr uint32_t HEAT_RED = 0xFF1410FFu, HEAT_DIM = 0xFF04041Cu;   // (the cannons' heat)

// The lamps of the "Glow" group: its triangles joined where they share a
// corner. The biggest light what is around them
void find_lamps() {
    Cockpit& c = g_cockpit;
    const size_t tris = c.lamp_verts.size() / 3;
    std::vector<uint32_t> parent(tris);
    for (uint32_t i = 0; i < tris; i++) parent[i] = i;
    auto root = [&](uint32_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    // Corners by place (to a tenth of a millimetre), sorted: equal neighbours are one corner
    struct Corner {
        int32_t x, y, z;
        uint32_t tri;
        bool operator<(const Corner& o) const { return x != o.x ? x < o.x : y != o.y ? y < o.y : z < o.z; }
    };
    std::vector<Corner> corners;
    for (uint32_t i = 0; i < tris * 3; i++) {
        const float* p = c.lamp_verts[i].pos;
        corners.push_back({int32_t(std::lround(p[0] * 1e4f)), int32_t(std::lround(p[1] * 1e4f)), int32_t(std::lround(p[2] * 1e4f)), i / 3});
    }
    std::sort(corners.begin(), corners.end());
    for (size_t i = 1; i < corners.size(); i++)
        if (!(corners[i - 1] < corners[i])) parent[root(corners[i].tri)] = root(corners[i - 1].tri);
    std::vector<int> index(tris, -1);
    c.lamp_of.resize(tris);
    c.lamps.clear();
    for (uint32_t i = 0; i < tris; i++) {
        uint32_t r = root(i);
        if (index[r] < 0) index[r] = int(c.lamps.size()), c.lamps.push_back({});
        c.lamp_of[i] = uint32_t(index[r]);
        Lamp& l = c.lamps[size_t(index[r])];
        V3 a = at(c.lamp_verts[i * 3].pos), b = at(c.lamp_verts[i * 3 + 1].pos), d = at(c.lamp_verts[i * 3 + 2].pos);
        V3 n = cross(b - a, d - a);
        float area = 0.5f * std::sqrt(dot(n, n));
        l.centre = l.centre + (a + b + d) * (area / 3);
        if (area > l.biggest) {
            l.biggest = area;
            for (int k = 0; k < 2; k++)
                l.uv[k] = (c.lamp_verts[i * 3].uv[k] + c.lamp_verts[i * 3 + 1].uv[k] + c.lamp_verts[i * 3 + 2].uv[k]) / 3;
        }
        l.facing = l.facing + n;
        l.area += area;
    }
    for (Lamp& l : c.lamps) {
        if (l.area > 0) l.centre = l.centre * (1 / l.area);
        l.facing = unit(l.facing);
        // (the same from run to run: from where it is)
        l.seed = uint32_t(std::lround(l.centre.x * 977) * 73856093 ^ std::lround(l.centre.y * 977) * 19349663 ^
                          std::lround(l.centre.z * 977) * 83492791);
        l.seed = (l.seed ^ (l.seed >> 13)) * 0x5BD1E995u;
        l.seed ^= l.seed >> 15;
    }
    // The light of the three biggest, from a little in front of each
    std::vector<const Lamp*> big;
    for (const Lamp& l : c.lamps) big.push_back(&l);
    std::sort(big.begin(), big.end(), [](const Lamp* a, const Lamp* b) { return a->area > b->area; });
    c.glows.clear();
    for (size_t i = 0; i < big.size() && i < 3; i++) {
        R3DNativeScene::Glow g;
        V3 p = big[i]->centre + big[i]->facing * 0.04f;
        g.pos[0] = p.x, g.pos[1] = p.y, g.pos[2] = p.z;
        g.color[0] = 1.0f, g.color[1] = 0.22f, g.color[2] = 0.16f;   // the red of the model's lamps
        g.radius = 0.14f;
        g.strength = 0.4f;
        c.glows.push_back(g);
    }
}

// How bright a lamp is now, 0..1: most are steady, some blink at their own
// pace, a few flicker now and then; the big ones only breathe
float lamp_level(const Lamp& l, double time) {
    if (l.area > 4e-4f) return 0.82f + 0.08f * float(std::sin(time * 1.3 + (l.seed & 255) * 0.1));
    uint32_t kind = l.seed % 100;
    if (kind < 50) return 1.0f;
    double period = 0.5 + double((l.seed >> 8) % 1000) / 1000.0 * 2.2, phase = double((l.seed >> 18) % 1000) / 1000.0;
    double at_ = time / period + phase;
    double f = at_ - std::floor(at_);
    if (kind < 85) return f < 0.5 ? 1.0f : 0.12f;   // on and off
    return f < 0.06 || (f > 0.12 && f < 0.16) ? 0.12f : 1.0f;   // two short dips
}

}  // namespace

static std::atomic<bool> g_hidden{false};
bool dogfight_cockpit_on() { return g_cockpit.on && !g_hidden; }
void dogfight_cockpit_toggle() { g_hidden = !g_hidden; }
bool dogfight_cockpit_have() { return g_cockpit.on; }
void dogfight_cockpit_show() { g_hidden = false; }
bool dogfight_cockpit_screen(float* middle) {
    if (!dogfight_cockpit_on() || !g_cockpit.panel.found) return false;
    const Panel& p = g_cockpit.panel;
    V3 c = p.top_left + p.right * 0.5f + p.down * 0.5f;
    middle[0] = c.x, middle[1] = c.y, middle[2] = c.z;
    return true;
}

// The radar's place (SWT_DOGFIGHT_RADAR=right,up,back,size; "off": none)
struct RadarPlace {
    bool on = true;
    float right = -0.16f, up = -0.155f, back = 0.50f, size = 0.05f;
    RadarPlace() {
        if (const char* e = getenv("SWT_DOGFIGHT_RADAR"))
            if (sscanf(e, "%f,%f,%f,%f", &right, &up, &back, &size) < 1) on = false;
    }
};
const RadarPlace& radar_place() {
    static const RadarPlace place;
    return place;
}

int dogfight_cockpit_points(const R3DNativeScene& scene, int focus, float* out) {
    if (!dogfight_cockpit_on()) return 0;
    std::vector<V3> pts;
    if (focus == DOGFIGHT_STEP_SHIELD && g_cockpit.panel.found) {
        // (the screen's pixels: dogfight_cockpit_add's shield row, its frame)
        const Panel& p = g_cockpit.panel;
        const float w = 100 * p.aspect, h = 100, x0 = 12 - 4, x1 = w - 12 + 4, y0 = 72.5f, y1 = 81.5f;
        for (float x : {x0, x1})
            for (float y : {y0, y1}) pts.push_back(p.top_left + p.right * (x / w) + p.down * (y / h));
    } else if (focus == DOGFIGHT_STEP_HEAT && g_cockpit.heat.found) {
        // (the heat's slot, a little round it: dogfight_cockpit_add's frame)
        const Panel& p = g_cockpit.heat;
        const float w = 100 * p.aspect, h = 100;
        for (float x : {-3.0f, w + 3})
            for (float y : {-3.0f, h + 3}) pts.push_back(p.top_left + p.right * (x / w) + p.down * (y / h));
    } else if (focus == DOGFIGHT_STEP_RADAR && radar_place().on) {
        // (round the globe, and the figures over it)
        const RadarPlace& rp = radar_place();
        const V3 C{rp.right, rp.up, -rp.back};
        const float R = rp.size * 1.35f;
        const V3 er = unit(cross(V3{0, 1, 0}, C)), eu = unit(cross(C, er));
        for (float a : {-1.0f, 1.0f})
            for (float b : {-1.0f, 1.0f}) pts.push_back(C + er * (a * R) + eu * (b * R));
    }
    // As the cockpit sways (scene.fixed_m: its turn and shift)
    const float* m = scene.fixed_m;
    for (size_t i = 0; i < pts.size(); i++) {
        const V3 q = pts[i];
        for (int r = 0; r < 3; r++) out[i * 3 + r] = m[r] * q.x + m[4 + r] * q.y + m[8 + r] * q.z + m[12 + r];
    }
    return int(pts.size());
}

std::vector<std::string> dogfight_cockpit_textures() {
    std::vector<std::string> out;
    if (g_cockpit.on)
        for (const R3DNativeScene::Mesh& m : *g_cockpit.meshes)
            if (!m.texture.empty()) out.push_back(m.texture);
    if (g_cockpit.on && !g_cockpit.lamp_texture.empty() && !g_cockpit.lamp_verts.empty()) out.push_back(g_cockpit.lamp_texture);
    return out;
}

bool dogfight_cockpit_load(const char* dir) {
    static bool tried = false;   // once: it is asked for when the mode is chosen and again when the flight starts
    if (tried) return g_cockpit.on;
    tried = true;
    g_cockpit = Cockpit{};
    // Where the eye sits: right, up and back from the model's origin (its
    // units), looking down by `tilt` degrees; the view's vertical field
    float right = 0, up = 3, back = 8, tilt = 0, fov = 52;
    if (const char* e = getenv("SWT_DOGFIGHT_COCKPIT"))
        if (sscanf(e, "%f,%f,%f,%f,%f", &right, &up, &back, &tilt, &fov) < 1) return false;   // "off"
    const float SCALE = 0.01f;   // the model's centimetres to the game's units (metres, roughly)

    std::string base = dir;
    FILE* f = fopen((base + "/cockpit.mesh").c_str(), "rb");
    if (!f) return false;
    char magic[8];
    uint32_t groups = 0;
    bool ok = fread(magic, 1, 8, f) == 8 && !memcmp(magic, "SWTMESH1", 8) && fread(&groups, 4, 1, f) == 1 && groups <= 64;

    const float t = tilt * 3.14159265f / 180.0f;
    const V3 eye{right, up, back};
    const V3 view_up{0, std::cos(t), -std::sin(t)}, view_fwd{0, -std::sin(t), -std::cos(t)};
    auto turn = [&](V3 q) { return V3{q.x, dot(q, view_up), -dot(q, view_fwd)}; };   // to the view's axes: x right, y up, -z ahead

    auto meshes = std::make_shared<std::vector<R3DNativeScene::Mesh>>();
    auto casters = std::make_shared<std::vector<float>>();
    size_t triangles = 0;
    for (uint32_t g = 0; ok && g < groups; g++) {
        char name[33] = {}, texture[65] = {};
        uint32_t count = 0;
        ok = fread(name, 1, 32, f) == 32 && fread(texture, 1, 64, f) == 64 && fread(&count, 4, 1, f) == 1 && count <= 3000000 &&
             count % 3 == 0;
        if (!ok) break;
        std::vector<float> raw(size_t(count) * 8);
        ok = fread(raw.data(), 4, raw.size(), f) == raw.size();
        if (!ok) break;
        if (!strcmp(name, "Windows")) continue;   // the canopy's glass: not drawn
        if (!strcmp(name, "Screen")) {
            // The screen: a flat polygon. Its sides from the corners of its
            // vertices along the plane's own right and up
            V3 n{}, centre{};
            for (uint32_t i = 0; i < count; i++) n = n + turn(at(&raw[i * 8 + 3])), centre = centre + turn(at(&raw[i * 8]) - eye);
            if (!count) continue;
            n = unit(n);
            centre = centre * (1.0f / float(count));
            if (dot(n, centre) > 0) n = n * -1;   // towards the eye
            V3 r = unit(V3{1, 0, 0} - n * n.x), u = cross(n, r);
            float r0 = 1e30f, r1 = -1e30f, u0 = 1e30f, u1 = -1e30f;
            for (uint32_t i = 0; i < count; i++) {
                V3 q = turn(at(&raw[i * 8]) - eye) - centre;
                r0 = std::min(r0, dot(q, r)), r1 = std::max(r1, dot(q, r));
                u0 = std::min(u0, dot(q, u)), u1 = std::max(u1, dot(q, u));
            }
            Panel& p = g_cockpit.panel;
            p.found = r1 > r0 && u1 > u0;
            p.out = n;
            p.top_left = (centre + r * r0 + u * u1) * SCALE;
            p.right = r * ((r1 - r0) * SCALE);
            p.down = u * (-(u1 - u0) * SCALE);
            p.aspect = (r1 - r0) / std::max(u1 - u0, 1e-6f);
            continue;
        }
        const bool glow = !strcmp(name, "Glow");
        // (the lamps are drawn a hair nearer the eye than the surface they are part of)
        const float scale = glow ? SCALE * 0.997f : SCALE;
        R3DNativeScene::Mesh mesh;
        if (texture[0]) mesh.texture = base + "/" + texture;
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            V3 p[3];
            for (int k = 0; k < 3; k++) p[k] = at(&raw[(i + k) * 8]) - eye;
            // All of it stands between the sun and the inside, seen or not
            if (!glow)
                for (int k = 0; k < 3; k++) {
                    V3 q = turn(p[k]) * SCALE;
                    casters->insert(casters->end(), {q.x, q.y, q.z});
                }
            // The eye never moves in it: what faces away from it, or lies
            // all behind it, is never seen
            if (dot(cross(p[1] - p[0], p[2] - p[0]), p[0]) >= 0) continue;
            V3 q[3] = {turn(p[0]), turn(p[1]), turn(p[2])};
            if (q[0].z > 0 && q[1].z > 0 && q[2].z > 0) continue;
            for (int k = 0; k < 3; k++) {
                Vertex v;
                V3 nrm = unit(turn(at(&raw[(i + k) * 8 + 3])));
                v.pos[0] = q[k].x * scale, v.pos[1] = q[k].y * scale, v.pos[2] = q[k].z * scale;
                v.nrm[0] = nrm.x, v.nrm[1] = nrm.y, v.nrm[2] = nrm.z;
                v.uv[0] = raw[(i + k) * 8 + 6], v.uv[1] = raw[(i + k) * 8 + 7];
                mesh.verts.push_back(v);
            }
        }
        if (glow) {
            g_cockpit.lamp_texture = mesh.texture;
            g_cockpit.lamp_verts = std::move(mesh.verts);
            continue;
        }
        // The nearest triangles first: what lies behind them is then not
        // shaded at all (the dashboard is many layers deep, and at 1440p the
        // picture no longer kept up with a 120 Hz display)
        {
            const size_t count3 = mesh.verts.size() / 3;
            std::vector<std::pair<float, uint32_t>> order(count3);
            for (size_t i = 0; i < count3; i++) {
                float d = 1e30f;
                for (int k = 0; k < 3; k++) d = std::min(d, dot(at(mesh.verts[i * 3 + k].pos), at(mesh.verts[i * 3 + k].pos)));
                order[i] = {d, uint32_t(i)};
            }
            std::sort(order.begin(), order.end());
            std::vector<Vertex> sorted;
            sorted.reserve(mesh.verts.size());
            for (const auto& o : order)
                for (int k = 0; k < 3; k++) sorted.push_back(mesh.verts[size_t(o.second) * 3 + k]);
            mesh.verts.swap(sorted);
        }
        triangles += mesh.verts.size() / 3;
        if (!mesh.verts.empty()) meshes->push_back(std::move(mesh));
    }
    fclose(f);
    if (!ok || meshes->empty()) {
        printf("[dogfight] %s/cockpit.mesh could not be read\n", dir);
        g_cockpit = Cockpit{};
        return false;
    }
    // The cannons' heat: the narrow upright slot painted left of the screen,
    // inside its white outline (this model's centimetres, found on a view of it)
    if (g_cockpit.panel.found) {
        auto view = [&](V3 q) { return turn(q - eye) * SCALE; };
        const V3 tl = view({-8.07f, -15.35f, -50.55f}), tr = view({-7.13f, -15.35f, -50.55f}), bl = view({-8.07f, -23.95f, -47.15f});
        Panel& h = g_cockpit.heat;
        h.top_left = tl, h.right = tr - tl, h.down = bl - tl;
        h.out = unit(cross(h.down, h.right));
        if (dot(h.out, tl) > 0) h.out = h.out * -1;   // (towards the eye)
        h.aspect = std::sqrt(dot(h.right, h.right) / std::max(dot(h.down, h.down), 1e-12f));
        h.found = true;
    }
    find_lamps();
    g_cockpit.meshes = meshes;
    g_cockpit.casters = casters;
    g_cockpit.fov = std::clamp(fov, 20.0f, 120.0f);
    g_cockpit.on = true;
    printf("[dogfight] cockpit: %zu triangles in view%s, %zu lamps (eye %g,%g,%g tilt %g, field of view %g)\n", triangles,
           g_cockpit.panel.found ? ", with a screen" : "", g_cockpit.lamps.size(), right, up, back, tilt, g_cockpit.fov);
    return true;
}

namespace {

// The radar's picture: thin strips and small squares facing the eye (which
// is the origin), see-through, in the colours of a hologram
struct Holo {
    std::vector<Vertex>& out;
    float fade;   // its flicker: all of it a little more or less solid
    uint32_t tint(uint32_t rgb, float alpha) const { return (rgb & 0xFFFFFFu) | uint32_t(std::clamp(alpha * fade, 0.0f, 1.0f) * 255.0f + 0.5f) << 24; }
    void vertex(V3 p, uint32_t color) {
        Vertex v;
        v.pos[0] = p.x, v.pos[1] = p.y, v.pos[2] = p.z;
        v.color = color;
        out.push_back(v);
    }
    void line(V3 a, V3 b, float width, uint32_t rgb, float alpha) {
        V3 side = unit(cross(b - a, (a + b) * 0.5f)) * (width * 0.5f);
        uint32_t c = tint(rgb, alpha);
        for (V3 p : {a - side, b - side, b + side, a - side, b + side, a + side}) vertex(p, c);
    }
    void dot(V3 p, float size, uint32_t rgb, float alpha) {   // a square
        V3 r = unit(cross(V3{0, 1, 0}, p)) * size, u = unit(cross(p, r)) * size;
        uint32_t c = tint(rgb, alpha);
        for (V3 q : {p - r - u, p + r - u, p + r + u, p - r - u, p + r + u, p - r + u}) vertex(q, c);
    }
    void triangle(V3 a, V3 b, V3 c, uint32_t rgb, float alpha) {
        uint32_t col = tint(rgb, alpha);
        vertex(a, col), vertex(b, col), vertex(c, col);
    }
};

void add_radar(R3DNativeScene& scene, double time, const std::vector<DogfightContact>& contacts, const float* level_up) {
    const RadarPlace& place = radar_place();
    if (!place.on) return;
    const V3 C0{place.right, place.up, -place.back};
    const float R = place.size;
    // The ship's axes in the globe: right is right, ahead is away from the
    // pilot and tipped up by 35 degrees, so its level plane is seen from
    // above. Laid out about the line from the eye to the globe, not the
    // view's own axes: so far off to the side those came out sheared
    const float tip = 35.0f * 3.14159265f / 180.0f;
    const V3 away = unit(C0), X = unit(cross(V3{0, 1, 0}, away * -1)), up = cross(away * -1, X);
    const V3 F = away * std::cos(tip) + up * std::sin(tip), U = up * std::cos(tip) - away * std::sin(tip);
    auto globe = [&](V3 d) { return X * d.x + U * d.y + F * d.z; };   // (right, up, ahead) of the ship
    // A hologram's colours (R in the low byte): the projector's pale blue,
    // the level plane in white, the enemy red, friends green
    const uint32_t BLUE = 0xFFB060u, WHITE = 0xFFF0E0u, RED = 0x3030FFu, GREEN = 0x60FF50u, PALE = 0xFFE0C0u, HOLO_YELLOW = 0x30E0F0u, ORANGE = 0x1080FFu;
    // Now and then the whole picture slips sideways for an instant, as a
    // poor signal does (the scan lines and the flicker are r3d.frag's)
    scene.holo_time = float(std::fmod(time, 1000.0));
    const double tick = std::floor(time * 20.0);
    const double chance = std::fabs(std::sin(tick * 78.233) * 43758.5453);
    const float slip = chance - std::floor(chance) > 0.965 ? R * 0.07f * (std::sin(tick * 3.7) > 0 ? 1.0f : -1.0f) : 0.0f;
    const V3 C{C0.x + slip, C0.y, C0.z};
    Holo h{scene.holo, 1.0f};
    const float thin = R * 0.014f;
    const int N = 40;
    auto ring = [&](V3 a, V3 b, float radius, float width, uint32_t rgb, float alpha) {   // a circle about C in the plane of a and b
        for (int i = 0; i < N; i++) {
            float t0 = float(i) * (6.2831853f / N), t1 = float(i + 1) * (6.2831853f / N);
            h.line(C + (a * std::cos(t0) + b * std::sin(t0)) * radius, C + (a * std::cos(t1) + b * std::sin(t1)) * radius, width, rgb, alpha);
        }
    };
    // The projector's light from under it, the ship's level plane as a faint disc
    const V3 foot = C - V3{0, 1, 0} * (R * 1.55f);
    for (int i = 0; i < 20; i++) {
        float t0 = float(i) * (6.2831853f / 20), t1 = float(i + 1) * (6.2831853f / 20);
        V3 a = C + (X * std::cos(t0) + F * std::sin(t0)) * R, b = C + (X * std::cos(t1) + F * std::sin(t1)) * R;
        h.triangle(foot, a, b, BLUE, 0.05f);
        h.triangle(C, a, b, BLUE, 0.13f);
    }
    // The globe's outline as the eye sees it, the rim of the ship's plane and
    // a grid over it (the lines of a targeting computer), the line ahead brighter
    const V3 er = unit(cross(V3{0, 1, 0}, C)), eu = unit(cross(C, er));
    ring(er, eu, R, thin, BLUE, 0.4f);
    // (the tutorial showing the radar: a yellow ring round it, blinking)
    if (dogfight_focus() == DOGFIGHT_STEP_RADAR && std::fmod(time, 0.7) < 0.45) ring(er, eu, R * 1.3f, thin * 3.0f, HOLO_YELLOW, 0.95f);
    ring(X, F, R, thin, BLUE, 0.85f);
    for (int i = -3; i <= 3; i++) {
        float k = float(i) / 4.0f, half = std::sqrt(1.0f - k * k);
        if (i) h.line(C + (X * k - F * half) * R, C + (X * k + F * half) * R, thin, BLUE, 0.28f);
        h.line(C + (F * k - X * half) * R, C + (F * k + X * half) * R, thin, BLUE, 0.28f);
    }
    h.line(C - F * R, C, thin, BLUE, 0.28f);
    h.line(C, C + F * R, thin * 1.7f, BLUE, 0.95f);
    h.dot(C, R * 0.035f, 0xFFFFFFu, 0.9f);   // the player
    // The battle's level plane: a ring that tips and rolls as the ship does,
    // and a mast on it towards its up, ending in a bar (seen under the ring:
    // the ship is upside down)
    if (level_up) {
        V3 n = unit(globe(V3{level_up[0], level_up[1], level_up[2]}));
        V3 a = unit(cross(n, std::fabs(n.x) < 0.9f ? X : U)), b = cross(n, a);
        ring(a, b, R, thin * 1.8f, WHITE, 0.9f);
        V3 top = C + n * (R * 0.6f);
        h.line(C, top, thin * 1.8f, WHITE, 0.9f);
        // (the bar across, as the eye sees it)
        V3 across = unit(cross(n, C)) * (R * 0.16f);
        h.line(top - across, top + across, thin * 1.8f, WHITE, 0.9f);
    }
    // Over the globe, the fighters left on each side: the friends' in green
    // at the left (the player among them), the enemy's in red at the right,
    // each a big figure over a row of pips, one a fighter (faint: fallen).
    // When one falls its side's figure swells and blinks for a moment.
    // A side's number is told big at the top of the view, and then comes
    // down to its place here; until it is told that side shows nothing
    {
        static int was[2] = {0, 0};
        static double fell[2] = {-99, -99};
        static const uint8_t strokes[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};   // bit 0 the top, then clockwise, bit 6 the middle
        const V3 top{0, 0.125f, -0.5f};
        const float big = 0.058f / (R * 0.42f);   // how much bigger at the top
        auto figure = [&](V3 at, V3 bx, V3 by, uint8_t lit, float high, float wide, float stroke, uint32_t rgb, float alpha) {
            const V3 x0 = bx * (-wide * 0.5f), x1 = bx * (wide * 0.5f), y1 = by * (high * 0.5f), y0 = by * (-high * 0.5f), ym{0, 0, 0};
            const V3 seg[7][2] = {{x0 + y1, x1 + y1}, {x1 + y1, x1 + ym}, {x1 + ym, x1 + y0}, {x0 + y0, x1 + y0}, {x0 + ym, x0 + y0}, {x0 + y1, x0 + ym}, {x0 + ym, x1 + ym}};
            for (int j = 0; j < 7; j++)
                if (lit >> j & 1) h.line(at + seg[j][0], at + seg[j][1], stroke, rgb, alpha);
        };
        // Words in letters of points of light, centred, `up` over the top place
        auto say = [&](const char* words, float up, float cell, uint32_t rgb, float alpha) {
            float x = -cell * (6 * float(strlen(words)) - 1) * 0.5f;
            for (const char* p = words; *p; p++, x += 6 * cell)
                for (const DogfightGlyph& g : DOGFIGHT_GLYPHS) {
                    if (g.c != *p) continue;
                    for (int r = 0; r < 7; r++)
                        for (int c = 0; c < 5; c++)
                            if (g.rows[r][c] == '#') h.dot(top + V3{x + cell * float(c), up - cell * float(r), 0}, cell * 0.42f, rgb, alpha);
                    break;
                }
        };
        const float hold = 1.1f, land = 0.8f;   // seconds big at the top, and on the way down
        for (int k = 0; k < 2; k++) {
            const float told = dogfight_told(k == 1);
            if (told < 0) {   // (not told yet: nothing of this side)
                was[k] = 0, fell[k] = -99;
                continue;
            }
            float home = std::clamp((told - hold) / land, 0.0f, 1.0f);   // 0 at the top of the view, 1 at its place over the globe
            home = home * home * (3 - 2 * home);
            const bool telling = home < 1;
            // (it comes on with a flicker)
            const bool on = told > 0.4f || std::fmod(told, 0.09f) < 0.05f;
            auto mix = [&](V3 a, V3 b) { return a + (b - a) * home; };
            const V3 bx = mix(V3{1, 0, 0}, X), by = mix(V3{0, 1, 0}, eu);
            const float scale = 1 + (big - 1) * (1 - home);
            const int side = dogfight_side(k == 1), left = std::clamp(telling ? side : dogfight_left(k == 1), 0, 99);
            if (left < was[k] && !telling) fell[k] = time;
            if (time < fell[k] || telling) fell[k] = -99;   // (a new flight)
            was[k] = left;
            const float since = float(time - fell[k]);
            const bool news = since < 2.5f;
            const bool lit = on && (!news || std::fmod(since, 0.3f) < 0.19f);
            const float grow = (news ? 1.0f + 0.5f * std::max(0.0f, 1 - since / 0.6f) : 1.0f) * scale;
            const uint32_t rgb = news && lit ? WHITE : k ? RED : GREEN;
            const float apart = k ? 1.0f : -1.0f;
            const V3 at = mix(top, C + eu * (R * 1.58f) + X * (R * 0.5f * apart));
            const float high = R * 0.42f * grow, wide = R * 0.24f * grow, stroke = thin * (news ? 3.2f : 2.4f) * (1 + 0.8f * (scale - 1) / (big - 1));
            if (lit && left >= 10) {   // two figures, side by side
                figure(at - bx * (wide * 0.68f), bx, by, strokes[left / 10], high, wide, stroke, rgb, 0.95f);
                figure(at + bx * (wide * 0.68f), bx, by, strokes[left % 10], high, wide, stroke, rgb, 0.95f);
            } else if (lit) {
                figure(at, bx, by, strokes[left], high, wide, stroke, rgb, 0.95f);
            }
            // (what the number is of, under it while it is at the top)
            if (telling && on) say(k ? "TIE FIGHTERS" : "X-WINGS", -0.042f, 0.0019f, k ? RED : GREEN, 0.9f * (1 - home));
            const float gap = R * std::min(0.105f, 0.92f / float(std::max(side, 1)));   // (a row no wider than its half of the globe)
            for (int i = 0; i < side && !telling; i++) {
                V3 pip = C + eu * (R * 1.2f) + X * (R * 0.5f * apart + gap * (float(i) - float(side - 1) * 0.5f));
                h.dot(pip, R * (side > 9 ? 0.02f : 0.03f), k ? RED : GREEN, i < left ? 0.9f : 0.16f);
            }
        }
        // What is going on before the fight, over all that: a line of words
        // (blinking as it comes), or the round and the seconds to it counted down
        static int banner_was = 0;
        static double banner_at = 0;
        const int banner = dogfight_banner();
        if (banner != banner_was) banner_was = banner, banner_at = time;
        if (banner && !dogfight_result()) {
            char words[32];
            if (banner == DOGFIGHT_BANNER_CLEAR) snprintf(words, sizeof(words), "ROUND %d CLEAR", dogfight_round());
            else snprintf(words, sizeof(words), "%s", banner == DOGFIGHT_BANNER_ENEMIES ? "ENEMIES DETECTED" : "REINFORCEMENTS ARE COMING");
            const float since = float(time - banner_at);
            if (since > 1.2f || std::fmod(since, 0.24f) < 0.15f) say(words, 0.062f, banner == DOGFIGHT_BANNER_REINFORCEMENTS ? 0.0021f : 0.0026f, banner == DOGFIGHT_BANNER_ENEMIES ? RED : PALE, 0.95f);
        }
        if (const float count = dogfight_countdown(); count > 0 && !dogfight_result()) {
            char words[24];
            if (dogfight_round() >= dogfight_rounds()) snprintf(words, sizeof(words), "FINAL ROUND");
            else snprintf(words, sizeof(words), "ROUND %d", dogfight_round());
            say(words, 0.062f, 0.0026f, PALE, 0.95f);
            // (each second's figure comes big and settles)
            const float part = std::ceil(count) - count, grow = 1 + 0.5f * std::max(0.0f, 1 - part / 0.25f);
            // (not while the enemy's number is still on its way down from here)
            if (const float told = dogfight_told(true); told < 0 || told > hold + land * 0.5f)
                figure(top, V3{1, 0, 0}, V3{0, 1, 0}, strokes[std::clamp(int(std::ceil(count)), 0, 9)], 0.058f * grow, 0.033f * grow, thin * 4.3f, HOLO_YELLOW, 0.95f);
        }
    }
    // The ships: how far from the middle by the root of the distance (3000 at the rim)
    for (const DogfightContact& c : contacts) {
        V3 d{c.right, c.up, c.ahead};
        float dist = std::sqrt(dot(d, d));
        if (dist < 1e-3f) continue;
        float r = R * std::min(1.0f, std::sqrt(dist / 3000.0f)) / dist;
        V3 level = C + X * (d.x * r) + F * (d.z * r), p = level + U * (d.y * r);
        uint32_t rgb = c.locked ? HOLO_YELLOW : c.threat ? ORANGE : c.kind == DogfightContact::FOE ? RED : c.kind == DogfightContact::FRIEND ? GREEN : PALE;
        h.line(level, p, thin, rgb, 0.55f);
        h.dot(level, R * 0.018f, rgb, 0.5f);
        if (c.kind != DogfightContact::CAPITAL) {
            // (one that has the player in its sights: bigger, blinking)
            h.dot(p, R * (c.attacking ? (std::fmod(time, 0.3) < 0.15 ? 0.055f : 0.02f) : 0.032f), rgb, 1.0f);
            if (c.locked) {   // the locked one: a yellow diamond round it, faint, blinking
                const float s = R * (std::fmod(time, 0.5) < 0.35 ? 0.085f : 0.07f);
                V3 e[4] = {p + X * s, p + U * s, p - X * s, p - U * s};
                for (int k = 0; k < 4; k++) h.line(e[k], e[(k + 1) & 3], thin * 1.5f, HOLO_YELLOW, 0.6f);
            }
            continue;
        }
        // A capital ship: its wedge, pointing where it heads
        V3 nose = unit(globe(V3{c.nose[0], c.nose[1], c.nose[2]}));
        V3 wing = unit(cross(nose, std::fabs(dot(nose, U)) < 0.9f ? U : X));
        const float size = R * 0.22f;
        V3 bow = p + nose * size, port = p - nose * (size * 0.6f) - wing * (size * 0.55f), star = p - nose * (size * 0.6f) + wing * (size * 0.55f);
        h.triangle(bow, port, star, rgb, 0.25f);
        h.line(bow, port, thin * 1.3f, rgb, 1.0f);
        h.line(port, star, thin * 1.3f, rgb, 1.0f);
        h.line(star, bow, thin * 1.3f, rgb, 1.0f);
    }
    // Its light on the dashboard under it
    if (scene.glows.size() < 8) {
        R3DNativeScene::Glow g;
        g.pos[0] = C.x, g.pos[1] = C.y, g.pos[2] = C.z;
        g.color[0] = 0.35f, g.color[1] = 0.7f, g.color[2] = 1.0f;
        g.radius = R * 2.2f;
        g.strength = 0.3f;
        scene.glows.push_back(g);
    }
}

}  // namespace

void dogfight_cockpit_add(R3DNativeScene& scene, double time, const float* sway, const std::vector<DogfightContact>& contacts,
                          const float* level_up) {
    if (!dogfight_cockpit_on()) return;
    scene.fixed = g_cockpit.meshes;
    scene.casters = g_cockpit.casters;
    // The exposure as for a typical scene: measured, the dark inside opened
    // it as far as it goes and the ships outside went white
    scene.exposure_average = 0.17f;
    scene.fov = g_cockpit.fov;
    // A dim inside: little of the sun gets in, the lamps and the screen light it
    // (SWT_DOGFIGHT_LIGHT=floor,sun: the light in the dark and what the sun adds, 0..1)
    static const struct Light {
        float floor = 0.115f, sun = 0.345f;
        Light() {
            if (const char* e = getenv("SWT_DOGFIGHT_LIGHT")) sscanf(e, "%f,%f", &floor, &sun);
        }
    } light;
    scene.fixed_light[0] = light.floor, scene.fixed_light[1] = light.sun;
    // The sway: a turn (a small rotation vector, radians) about the eye and a
    // shift back or ahead (Rodrigues' formula; view axes: x right, y up, -z ahead)
    if (sway) {
        V3 w{sway[0], sway[1], sway[2]};
        float angle = std::sqrt(dot(w, w));
        V3 k = angle > 1e-6f ? w * (1 / angle) : V3{1, 0, 0};
        float cs = std::cos(angle), sn = std::sin(angle);
        const V3 e[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        for (int c = 0; c < 3; c++) {
            V3 r = e[c] * cs + cross(k, e[c]) * sn + k * (dot(k, e[c]) * (1 - cs));
            scene.fixed_m[c * 4] = r.x, scene.fixed_m[c * 4 + 1] = r.y, scene.fixed_m[c * 4 + 2] = r.z;
        }
        scene.fixed_m[12] = sway[3], scene.fixed_m[13] = sway[4], scene.fixed_m[14] = sway[5];
    }
    if (!g_cockpit.lamp_verts.empty()) {
        scene.lamp_texture = g_cockpit.lamp_texture;
        scene.lamps = g_cockpit.lamp_verts;
        std::vector<uint8_t> level(g_cockpit.lamps.size());
        for (size_t i = 0; i < level.size(); i++) level[i] = uint8_t(std::clamp(lamp_level(g_cockpit.lamps[i], time), 0.0f, 1.0f) * 255.0f + 0.5f);
        for (size_t i = 0; i < scene.lamps.size(); i++) scene.lamps[i].color = 0xFF000000u | level[g_cockpit.lamp_of[i / 3]] * 0x010101u;
        // A halo round each small one that is lit: a disc in its plane, a
        // little nearer the eye, fading out to three and a half times its size
        // (the bloom is too coarse for lamps a few pixels wide)
        for (size_t i = 0; i < g_cockpit.lamps.size(); i++) {
            const Lamp& l = g_cockpit.lamps[i];
            if (l.area > 4e-4f || level[i] < 40 || dot(l.facing, l.centre) >= 0) continue;
            const float size = std::sqrt(l.area / 3.14159265f);
            const V3 mid = l.centre * 0.994f;
            const V3 r = unit(cross(l.facing, std::fabs(l.facing.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0})), u = cross(l.facing, r);
            const uint32_t inner = uint32_t(0.25f * float(level[i]) + 0.5f) << 24 | 0xFFFFFFu, outer = 0xFFFFFFu;
            auto corner = [&](float radius, int step, uint32_t color) {
                const float a = float(step) * (6.2831853f / 12);
                V3 q = mid + (r * std::cos(a) + u * std::sin(a)) * radius;
                Vertex v;
                v.pos[0] = q.x, v.pos[1] = q.y, v.pos[2] = q.z;
                v.uv[0] = l.uv[0], v.uv[1] = l.uv[1];
                v.color = color;
                return v;
            };
            const float r1 = size * 1.2f, r2 = size * 3.5f + 0.002f;
            for (int k = 0; k < 12; k++) {
                Vertex c0 = corner(0, 0, inner), a1 = corner(r1, k, inner), b1 = corner(r1, k + 1, inner);
                Vertex a2 = corner(r2, k, outer), b2 = corner(r2, k + 1, outer);
                for (const Vertex& v : {c0, a1, b1, a1, a2, b2, a1, b2, b1}) scene.halos.push_back(v);
            }
        }
        scene.glows = g_cockpit.glows;
    }
    if (!g_cockpit.panel.found) return;
    {   // the screen's own light on the dashboard, orange
        const Panel& p = g_cockpit.panel;
        V3 c = p.top_left + p.right * 0.5f + p.down * 0.5f + p.out * 0.05f;
        R3DNativeScene::Glow g;
        g.pos[0] = c.x, g.pos[1] = c.y, g.pos[2] = c.z;
        g.color[0] = 1.0f, g.color[1] = 0.42f, g.color[2] = 0.12f;
        g.radius = 0.12f;
        g.strength = 0.35f;
        scene.glows.push_back(g);
    }
    // The screen: 100 pixels high. Its corners are round under the model's
    // glass, so a margin is left
    Display d{g_cockpit.panel, scene.lights, 100 * g_cockpit.panel.aspect, 100};
    d.box(0, 0, d.w, d.h, GROUND, 0);
    const float x = 12, wide = d.w - 2 * x;
    char number[32];

    // The scope: a frame, lines running from its corners to a box at the
    // middle, and frames that come out of the middle as the ship flies on
    const float sx0 = x, sx1 = x + wide, sy0 = 9, sy1 = 48;
    const float cx = (sx0 + sx1) * 0.5f, cy = (sy0 + sy1) * 0.5f, half_w = (sx1 - sx0) * 0.5f, half_h = (sy1 - sy0) * 0.5f;
    const float mid = 0.13f;   // the middle box, as a part of the frame
    d.frame(sx0, sy0, sx1, sy1, LINE, 1.2f);
    for (int k = 0; k < 4; k++) {
        float qx = k & 1 ? 1.0f : -1.0f, qy = k & 2 ? 1.0f : -1.0f;
        d.line(cx + qx * half_w, cy + qy * half_h, cx + qx * half_w * mid, cy + qy * half_h * mid, DIM, 1);
    }
    static double travel = 0, travel_time = 0;   // how far the frames have run
    travel += std::clamp(time - travel_time, 0.0, 0.1) * (0.15 + 0.85 * dogfight_speed_part());
    travel_time = time;
    for (int k = 0; k < 3; k++) {
        double f = travel * 0.9 + k / 3.0;
        float part = float(f - std::floor(f));
        float s = mid + (1 - mid) * part * part;   // slow at the middle, fast at the rim: depth
        d.frame(cx - half_w * s, cy - half_h * s, cx + half_w * s, cy + half_h * s, part < 0.25f ? DIM : LINE, 1);
    }
    d.line(cx, sy0, cx, cy - half_h * mid, DIM, 1);
    d.line(cx, cy + half_h * mid, cx, sy1, DIM, 1);

    // The locked enemy fighter on it, or the nearest when none is: where it is from the nose (40 degrees
    // to the frame's side). At the rim and dim when it is farther round
    const DogfightContact* foe = nullptr;
    float foe_range = 0;
    for (const DogfightContact& c : contacts) {
        if (c.kind != DogfightContact::FOE) continue;
        float range = std::sqrt(c.right * c.right + c.up * c.up + c.ahead * c.ahead);
        if (c.locked) {   // the locked one before any nearer
            foe = &c, foe_range = range;
            break;
        }
        if (!foe || range < foe_range) foe = &c, foe_range = range;
    }
    bool locked = false;
    if (foe) {
        const float span = 40 * 3.14159265f / 180;
        float ax = std::atan2(foe->right, foe->ahead) / span;
        float ay = std::atan2(foe->up, std::sqrt(foe->right * foe->right + foe->ahead * foe->ahead)) / span;
        bool on = std::fabs(ax) <= 1 && std::fabs(ay) <= 1;
        float big = std::max(std::fabs(ax), std::fabs(ay));
        if (!on) ax /= big, ay /= big;
        float mx = cx + ax * (half_w - 3), my = cy - ay * (half_h - 3);
        locked = on && big < mid;
        bool blink = std::fmod(time, 0.25) < 0.125;
        uint32_t color = on ? YELLOW : DIM;
        if (on) {
            // two bars that close on it from the sides, as the film's do
            d.line(mx - 5, sy0 + 1, mx - 5, sy1 - 1, locked && blink ? YELLOW : LINE, 1, 2);
            d.line(mx + 5, sy0 + 1, mx + 5, sy1 - 1, locked && blink ? YELLOW : LINE, 1, 2);
        }
        d.box(mx - 2, my - 2, mx + 2, my + 2, color, 3);
    }
    d.frame(cx - half_w * mid, cy - half_h * mid, cx + half_w * mid, cy + half_h * mid, locked ? YELLOW : LINE, 1.2f, 2);

    // Under it the range to that enemy, as the film's countdown: big yellow figures
    // Under the scope, a thin line: what is left for the braking turn
    d.box(x, 50, x + wide, 51.2f, DIM);
    d.box(x, 50, x + wide * dogfight_charge(), 51.2f, YELLOW, 2);
    // A friend's line takes the row for a moment (the game's own words, as far as the letters go)
    const bool blink = std::fmod(time, 0.3) < 0.18;
    const int message = dogfight_message();
    const int result = dogfight_result();
    if (message || result) {
        // (how the match went comes before anything said)
        const char* words = result == DOGFIGHT_VICTORY ? "VICTORY" : result == DOGFIGHT_DEFEAT ? "DEFEATED" : message == DOGFIGHT_VOICE_THANKS ? "THAT WAS CLOSE" : message == DOGFIGHT_VOICE_CHEER ? "THATS IT" :
                            message == DOGFIGHT_VOICE_HELP ? "CANT SHAKE HIM" : message == DOGFIGHT_ALONE ? "YOU ARE ALONE" : "TAIL CLEAR";
        float width = 6 * float(strlen(words)) - 1, size = width > wide ? 1 : std::min(2.0f, std::floor(wide / width));
        d.text(x + (wide - width * size) * 0.5f, size > 1 ? 54.0f : 58.0f, words, YELLOW, size);
    } else {
        d.text(x, 54, foe && foe->locked ? "LOCK" : "RANGE", foe && foe->locked ? YELLOW : LINE);
        if (foe) snprintf(number, sizeof(number), "%05d", std::clamp(int(foe_range + 0.5f), 0, 99999));
        else snprintf(number, sizeof(number), "-----");
        d.text(x + wide - 60, 54, number, YELLOW, 2);
        // Under the word: a warning while an enemy has the ship in its sights, or the kills
        // ... and under them its shield: four pips, the ones it has left lit
        if (const float theirs = dogfight_target_shield(); theirs >= 0)
            for (int k = 0; k < 4; k++) d.box(x + wide - 60 + 15.0f * k, 68.6f, x + wide - 60 + 15.0f * k + 12, 70.2f, theirs * 4 - 0.01f > k ? YELLOW : DIM, 2);
        // Under the word: a warning while an enemy has the ship in its sights,
        // or the fighters left on each side (the friends', the player among them, first)
        if (dogfight_warning()) {
            if (blink) d.text(x, 63, "WARN", YELLOW);
        } else {
            snprintf(number, sizeof(number), "%d V %d", dogfight_left(false), dogfight_left(true));
            d.text(x, 63, number, LINE);
        }
    }
    d.box(x, 71, x + wide, 72, DIM);
    // The shield, and the speed: a bar that fills with what the ship has; a
    // mark stands where the throttle asks it to be, and the bar comes up to it
    float bar = d.text(x, 74, "SHD", LINE) + 5 + 24;
    const float bar_w = x + wide - bar;
    const float shield = dogfight_shield();
    d.box(bar, 75, bar + bar_w, 80, DIM);
    if (shield > 0.3f || blink) d.box(bar, 75, bar + bar_w * shield, 80, shield > 0.3f ? LINE : YELLOW, 2);
    snprintf(number, sizeof(number), "SPD %03d", std::clamp(int(dogfight_speed() + 0.5f), 0, 999));
    d.text(x, 84, number, LINE);
    d.box(bar, 85, bar + bar_w, 90, DIM);
    d.box(bar, 85, bar + bar_w * dogfight_speed_part(), 90, YELLOW, 2);
    const float mark = bar + (bar_w - 2) * std::clamp(dogfight_throttle(), 0.0f, 1.0f);
    d.box(mark, 83, mark + 2, 92, LINE, 3);
    // (the tutorial showing the shield: a yellow frame round its row, blinking)
    if (dogfight_focus() == DOGFIGHT_STEP_SHIELD && std::fmod(time, 0.7) < 0.45) d.frame(x - 4, 72.5f, x + wide + 4, 81.5f, YELLOW, 1.5f, 3);
    // The cannons' heat in the slot beside it: red rising from the bottom; overheated, blinking until it has gone
    if (g_cockpit.heat.found) {
        Display hd{g_cockpit.heat, scene.lights, 100 * g_cockpit.heat.aspect, 100};
        const float heat = dogfight_heat(), m = 1.0f;
        const bool hot = dogfight_overheated();
        hd.box(0, 0, hd.w, hd.h, HEAT_DIM, 0);
        if (!hot || std::fmod(time, 0.4) < 0.25) hd.box(m, hd.h - m - (hd.h - 2 * m) * heat, hd.w - m, hd.h - m, HEAT_RED, 2);
        // (the tutorial's heat step: framed, blinking)
        int step = dogfight_step_shown(nullptr, nullptr, nullptr, nullptr);
        if (step == DOGFIGHT_STEP_HEAT && std::fmod(time, 0.7) < 0.45) hd.frame(-2.5f, -2.5f, hd.w + 2.5f, hd.h + 2.5f, YELLOW, 1.2f, 3);
    }
    add_radar(scene, time, contacts, level_up);
}
