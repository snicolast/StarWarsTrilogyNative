#include "native_images.h"

#include <cstdio>

uint32_t NativeImages::add_file(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto known = slots_.find(path);
    if (known != slots_.end()) return known->second;
    uint32_t& slot = slots_[path];
    slot = 0;
    RgbaImage img;
    if (used_ >= R3D_NATIVE_SLOTS || !png_load(path, img.w, img.h, img.rgba) || img.w <= 0 || img.h <= 0) {
        fprintf(stderr, "[images] could not load %s\n", path.c_str());
        return 0;
    }
    slot = ++used_;
    img.slot = slot;
    pending_.push_back(std::move(img));
    return slot;
}

std::vector<RgbaImage> NativeImages::take_new_images() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RgbaImage> out;
    out.swap(pending_);
    return out;
}
