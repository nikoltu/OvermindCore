#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/ui_icons.hpp"
#include "omc/data/strings.hpp"
#include "omc/render/font_ttf.hpp"
#include "omc/ui/layout.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app {

class MenuAhead;

class RetailGlue {
public:
    explicit RetailGlue(casc::Storage& store);

    static bool switched_off();
    casc::Storage& storage() const { return store_; }
    static bool native_size_old();
    struct Backdrop {
        bool main_model = true;
        std::string cutscene;
        bool found = false;
    };
    Backdrop backdrop(const std::string& template_path);
    struct ListGeom {
        float item_h = 0.0f, gap = 0.0f, top = 0.0f, left = 0.0f, bottom = 0.0f, right = 0.0f;
        std::string value_style, menu_style, background, selected, hover;
        bool ok = false;
    };
    ListGeom pulldown_list(const std::string& template_path);
    bool ready();
    using Tick = std::function<bool(float part)>;
    void prepare(std::uint32_t view_w, std::uint32_t view_h, const Tick& tick);

    static constexpr float kRefH = 1200.0f;

    struct Scene {
        std::string root;
        std::vector<ui::SolvedFrame> frames;
        std::vector<ui::PaintProps> props;
        float canvas_w = 0.0f, canvas_h = kRefH;
        std::uint32_t view_w = 0, view_h = 0;
        std::uint64_t used = 0;
        float scale() const { return canvas_h > 0.0f ? float(view_h) / canvas_h : 1.0f; }
    };

    const Scene* scene(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h,
                       const std::vector<std::string>& show = {});
    using Edit = std::function<void(ui::Frame& root)>;
    const Scene* scene(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h, const std::string& edit_tag,
                       const Edit& edit);

    int find(const Scene& s, const std::string& name, const std::string& parent = std::string()) const;
    ui::Rect px_rect(const Scene& s, int index) const;
    ui::Rect hit_rect(const Scene& s, int index) const;

    using Look = std::function<ui::FrameLook(const std::string& owner)>;
    using Skip = std::function<bool(const ui::SolvedFrame& f)>;
    int paint(const Scene& s, std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h, const Look& look,
              const Skip& skip, int only_subtree = -1);

    std::string text(const std::string& ref) const;
    int hot_letter(const std::string& ref) const;
    const ui::FontStyle& style(const std::string& name);
    const render::OverlayFont* font(const ui::FontStyle& st);
    float text_width(const std::string& text, const std::string& style_name, float px_per_unit = 0.0f);
    void draw_label(std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h, int x0, int y0, int x1, int y1,
                    const std::string& text, const std::string& style_name, float px_per_unit, const ui::FrameLook& look,
                    float alpha, int hot = -1);

    ui::PaintImage image(const std::string& ref);
    const ui::StyleSet* styles() const { return styles_.get(); }
    std::string asset_path(const std::string& ref) const;
    int paint_template_at(const std::string& template_path, const ui::Rect& px, std::vector<std::uint8_t>& rgba, std::uint32_t w,
                          std::uint32_t h, const std::string& label, const ui::FrameLook& look);
    int paint_template_at(const std::string& template_path, const ui::Rect& px, std::vector<std::uint8_t>& rgba, std::uint32_t w,
                          std::uint32_t h, const std::vector<std::pair<std::string, std::string>>& texts, const ui::FrameLook& look,
                          const Skip& extra_skip = Skip{}, const std::vector<std::string>& show = {});
    void set_skin(const std::string& race_suffix) { skin_ = race_suffix; }
    const std::string& skin() const { return skin_; }
    std::string race_constant(const std::string& name) const;
    std::string constant(const std::string& name) const;
    float template_value(const std::string& template_path, const std::string& frame, const std::string& prop, float fallback) const;
    struct SkinScope {
        RetailGlue& glue;
        std::string prev;
        SkinScope(RetailGlue& g, const std::string& race_suffix) : glue(g), prev(g.skin()) { g.set_skin(race_suffix); }
        ~SkinScope() { glue.set_skin(prev); }
        SkinScope(const SkinScope&) = delete;
        SkinScope& operator=(const SkinScope&) = delete;
    };
    void set_ahead(MenuAhead* ahead) { ahead_ = ahead; }
    void warm(std::uint32_t view_w, std::uint32_t view_h);
    void reset_pass();
    std::size_t art_bytes() const;
    void set_warn_tint(bool on) { warn_tint_ = on; }
    int textures_missing() const { return textures_missing_; }
    int border_frames() const { return border_frames_; }
    void end_frame();
    void release_mapped();
    std::size_t mapped_count() const { return mapped_.size(); }

private:
    struct Mapped {
        Scene scene;
        std::uint64_t used = 0;
    };
    const Scene* build_scene(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h, const std::vector<std::string>& show,
                             const std::string& edit_tag, const Edit& edit);
    void ask_scene(const std::string& key, const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h,
                   const std::vector<std::string>& show, const std::string& edit_tag, const Edit& edit, bool wanted);
    Scene& scene_slot(const std::string& key);
    casc::Storage& store_;
    MenuAhead* ahead_ = nullptr;
    std::map<std::string, ui::FontStyle> style_cache_;
    std::map<std::string, ListGeom> list_cache_;
    std::map<std::string, Backdrop> backdrop_cache_;
    bool tried_ = false, ok_ = false;
    data::StringTable assets_;
    data::StringTable strings_;
    std::unique_ptr<ui::StyleSet> styles_;
    struct Art {
        IconAtlas::Icon icon;
        std::uint64_t used = 0;
    };
    using ArtMap = std::map<std::string, Art>;
    static Art load_art(casc::Storage& store, const std::string& path);
    void adopt_art(ArtMap&& from);
    void trim_art();
    ArtMap art_;
    std::map<std::string, std::unique_ptr<render::OverlayFont>> fonts_;
    std::map<std::string, Scene> scenes_;
    std::map<std::string, Mapped> mapped_;
    std::string mapped_key_;
    std::uint64_t mapped_frame_ = 0;
    std::map<std::string, bool> missing_;
    int textures_missing_ = 0;
    std::string skin_;
    bool warn_tint_ = false;
    int border_frames_ = 0;
};

}
