// World tracking for the atmosphere. The scenery is made of many models
// that share the world's orientation; their origins move only with the
// camera, which gives the camera position in a fixed world frame.
#pragma once
#include <cstdint>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

#include "scene/world_history.h"

struct R3DScene;

// Hash step shared by the scene builder's instance keys and the tracker
inline uint32_t r3d_mix_key(uint32_t h, uint32_t v) {
    h ^= v + 0x9E3779B9u + (h << 6) + (h >> 2);
    return h * 0x85EBCA6Bu;
}

// A model drawn in a viewport: where it stands in view space and which
// vertices of the viewport's lists are its
struct R3DInstance {
    uint32_t key;
    uint32_t model;    // model address
    float axes[9];     // model x, y, z axes in view space (normalised)
    float origin[3];   // model origin in view space
    uint32_t polygons;
    uint32_t opaque[2], trans[2];   // its vertices in the viewport's lists (first, end)
    uint32_t path = 0;              // the same for every copy of the model in the viewport
    uint32_t start = 0;             // model address (where its polygons start)
    bool flat = false;              // its matrix flattens it onto a plane (rank 2): a shadow on the floor
    uint32_t lod = 0;              // a VROM LOD group, stable across changes of detail
    uint32_t back[2] = {};          // same range in the viewport's culled faces
};

class R3DWorldTracker {
public:
    R3DWorldTracker();
    bool compact_history() const { return std::holds_alternative<History<true>>(history_); }

    // Finds the viewport showing the game world among the instances drawn
    // this frame (one list per viewport, in build order), fills its world
    // fields and tags its vertices (R3D_WORLD, fade-in of appearing scenery)
    // Returns true if the scenery agrees on the camera motion from the previous frame.
    bool track(const std::vector<std::vector<R3DInstance>>& viewport_instances, R3DScene& out);

private:
    struct Placement {   // a model in view space: origin, then its x, y, z axes
        float origin[3], axes[9];
    };
    // Scenery seen recently, by model address: where it stood in the world,
    // the last frame it was drawn and how dissolved it was (fading in after
    // appearing far away). Instance keys are not stable enough for this: the
    // game reorders whole blocks of its display list from frame to frame.
    struct Seen {
        float world[3];
        uint64_t frame;
        float fade;
    };
    template<bool Compact>
    struct History {
        template<class T>
        using Table = std::conditional_t<Compact, model3_world::FrameTable<T>, std::unordered_map<uint32_t, T>>;
        struct Scenery {
            Table<Placement> by_key, by_model;
        };
        Scenery previous, current;
        // In compact mode the copy counts also identify last frame's scenery.
        std::conditional_t<Compact, Table<uint32_t>, std::unordered_set<uint32_t>> models;
        Table<std::vector<Seen>> seen, next;
    };
    std::variant<History<false>, History<true>> history_;
    template<bool Compact>
    bool track_frame(const std::vector<std::vector<R3DInstance>>& instances, R3DScene& out, History<Compact>& history);

    float camera_[3] = {}, velocity_[3] = {};
    float loop_offset_[3] = {};   // added to the camera for the atmosphere when the game loops its scenery
    int lost_ = 0;   // frames in a row the scenery could not be matched
    float ground_ = 0, far_ = 0;
    bool tracking_ = false;
};
