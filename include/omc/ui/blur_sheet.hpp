#pragma once

#include <memory>
#include <string>
#include <vector>

#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::ui {

inline constexpr float kBlurFullPx = 24.0f;
inline constexpr float kBlurViewHeight = 1080.0f;

bool layout_blur_on();
bool& layout_blur_low();

struct BlurArea {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    float amount = 0.0f;
};

float blur_radius_px(float amount, float view_h);

class BlurSheet {
public:
    void tick(double ms) { now_ = ms; }
    void open(int target_w, int target_h, const Rect& window);
    void note(int target_w, int target_h, float x0, float y0, float x1, float y1, const PaintProps& props, float alpha);
    std::vector<BlurArea> areas() const;
    bool empty() const { return shown_.empty(); }

private:
    struct Entry {
        BlurArea area;
        std::shared_ptr<const std::vector<AnimClip>> clips;
        const AnimTrack* curve = nullptr;
        double since = 0.0;
        bool same_place(const Entry& o) const {
            return area.x0 == o.area.x0 && area.y0 == o.area.y0 && area.x1 == o.area.x1 && area.y1 == o.area.y1;
        }
    };
    std::vector<Entry> shown_, before_;
    Rect window_{};
    int w_ = 0, h_ = 0;
    double now_ = 0.0;
};

BlurSheet& blur_sheet();
void note_blur_frames(int target_w, int target_h, const std::vector<SolvedFrame>& frames, const std::vector<PaintProps>& props, const PaintEnv& env,
                      std::size_t from = 0);

}
