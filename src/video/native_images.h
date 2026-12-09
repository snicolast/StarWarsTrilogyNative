// Images of the PC's own for a native scene (DOGFIGHT's cockpit and its
// lamps), in a few slots of the 3D pass of their own: r3d.frag's
// native_images. A vertex picks one by its texture word: format
// R3D_NATIVE_FORMAT, the slot in the low bits (r3d_native_tex)
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "image_io.h"

constexpr uint32_t R3D_NATIVE_FORMAT = 15;   // a texture format the game never uses
constexpr uint32_t R3D_NATIVE_SLOTS = 8;     // r3d.frag: native_images[8]

// The texture word of a native image's slot (1..R3D_NATIVE_SLOTS)
constexpr uint32_t r3d_native_tex(uint32_t slot) { return R3D_NATIVE_FORMAT << 28 | slot; }

class NativeImages {
public:
    // The slot of a PNG file (1..R3D_NATIVE_SLOTS), loaded the first time;
    // 0 if it cannot be read or every slot is taken
    uint32_t add_file(const std::string& path);
    // Images loaded since the last call, for the renderer (RgbaImage::slot)
    std::vector<RgbaImage> take_new_images();

private:
    std::mutex mutex_;
    std::unordered_map<std::string, uint32_t> slots_;   // path -> slot (0: could not be loaded)
    uint32_t used_ = 0;
    std::vector<RgbaImage> pending_;
};
