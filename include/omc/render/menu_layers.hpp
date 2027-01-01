#pragma once

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <vector>

#include "omc/ui/paint_probe.hpp"

namespace omc::render {

struct LayerImage;

struct LayerSink {
    std::uint32_t w = 0, h = 0;
    bool over = false;
    std::shared_ptr<LayerImage> got;
};

inline LayerSink*& layer_sink() {
    static thread_local LayerSink* s = nullptr;
    return s;
}

struct MenuCursor {
    bool on = false;
    const std::uint8_t* rgba = nullptr;
    std::uint32_t w = 0, h = 0;
    float x = 0.0f, y = 0.0f;
    float scale = 1.0f;
};

struct CanvasNews {
    bool taken = false, wanted = false, stays = false;
    const std::vector<std::uint8_t>* picture = nullptr;
    std::uint64_t from = 0, serial = 0, last = 0;
    std::vector<ui::PaintRect> rects;
    std::uint64_t handed = 0, still = 0;

    void ground(std::vector<std::uint8_t>& out) {
        if (picture) out = *picture;
        picture = nullptr;
    }
};

struct MenuLayers {
    struct Dirty {
        int layer = 0;
        ui::PaintRect rect;
    };
    bool supported = false;
    bool window = false;
    bool on = false;
    bool over_front = false;
    bool canvas_covers = false;
    CanvasNews news;
    std::shared_ptr<LayerImage> back, over;
    std::uint32_t w = 0, h = 0;
    std::vector<std::uint8_t> canvas[2];
    std::vector<Dirty> dirty;
    MenuCursor cursor;
    std::uint32_t view_w = 0, view_h = 0;
    std::function<void()> stop;
    std::uint64_t walks = 0, skips = 0, rasters = 0, raster_px = 0, upload_px = 0, holds = 0, shares = 0;
    bool verify_bad = false;

    void clear() {
        on = over_front = false;
        back.reset();
        over.reset();
        w = h = 0;
        for (auto& c : canvas) std::vector<std::uint8_t>().swap(c);
        dirty.clear();
    }
};

inline MenuLayers& menu_layers() {
    static MenuLayers l;
    return l;
}

struct LastPainted {
    std::vector<std::uint8_t> rgba;
    std::vector<std::uint8_t>& after(std::vector<std::uint8_t>& painted) {
        static const bool old = std::getenv("OMC_PICTURE_FILE_LAYER_OLD") != nullptr;
        if (old) return painted;
        const CanvasNews& news = menu_layers().news;
        if (!news.stays) rgba = news.picture ? *news.picture : painted;
        return rgba;
    }
};

inline bool room_under_window_old() {
    static const bool old = std::getenv("OMC_ROOM_UNDER_WINDOW_OLD") != nullptr;
    return old;
}

inline bool menu_gpu_layers_old() {
    static const bool old = std::getenv("OMC_MENU_GPU_LAYERS_OLD") != nullptr;
    return old;
}

void release_layer_images();
std::vector<std::uint8_t> compose_menu_layers(const MenuLayers& layers);

}
