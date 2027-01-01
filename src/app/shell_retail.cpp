#include "omc/app/shell_retail.hpp"

#include "omc/app/label_room.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/platform/screen_size.hpp"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <functional>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_layout_source.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/platform/memory_size.hpp"
#include "omc/ui/blur_sheet.hpp"
#include "omc/ui/paint_probe.hpp"

namespace omc::app {

namespace {

constexpr const char* kStyleMods[] = {"mods/core.sc2mod/base.sc2data/", "mods/liberty.sc2mod/base.sc2data/"};
constexpr const char* kFontMods[] = {"mods/core.sc2mod/base.sc2data/", "mods/liberty.sc2mod/base.sc2data/",
                                     "mods/core.sc2mod/enus.sc2data/LocalizedData/"};

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool markup_old() {
    static const bool old = std::getenv("OMC_GLUE_MARKUP_OLD") != nullptr;
    return old;
}

std::string plain_text(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '<') {
            out += s[i];
            continue;
        }
        const std::size_t e = s.find('>', i);
        if (e == std::string::npos) {
            out += s.substr(i);
            break;
        }
        const std::string tag = s.substr(i + 1, e - i - 1);
        if (tag == "n/" || tag == "br/") out += ' ';
        i = e;
    }
    return out;
}

std::size_t scene_bytes(const RetailGlue::Scene& s) {
    std::size_t n = s.frames.capacity() * sizeof(ui::SolvedFrame) + s.props.capacity() * sizeof(ui::PaintProps);
    for (const ui::SolvedFrame& f : s.frames) n += f.name.capacity() + f.parent.capacity() + f.type.capacity() + f.text.capacity();
    return n;
}

std::uint8_t mix(std::uint8_t a, std::uint8_t b, float t) {
    return std::uint8_t(std::lround(float(a) + (float(b) - float(a)) * std::clamp(t, 0.0f, 1.0f)));
}

}

RetailGlue::RetailGlue(casc::Storage& store) : store_(store), kept_limit_(kept_limit_for(platform::memory_bytes())) {}

std::function<std::unique_ptr<RetailGlue>()> RetailGlue::helper_maker() {
    if (window_whole_old() || !ready()) return {};
    return [store = &store_, tables = tables_] {
        auto g = std::make_unique<RetailGlue>(*store);
        g->tables_ = tables;
        g->tried_ = g->ok_ = g->helper_ = true;
        return g;
    };
}

bool RetailGlue::switched_off() {
    static const bool off = std::getenv("OMC_SHELL_RETAIL_LOOK_OLD") != nullptr;
    return off;
}

bool RetailGlue::ready() {
    if (switched_off()) return false;
    if (tried_) return ok_;
    tried_ = true;
    auto read = [this](const std::string& p) -> std::vector<std::uint8_t> {
        try {
            return store_.read_by_name(p);
        } catch (const std::exception&) {
            return {};
        }
    };
    for (const char* f : {"mods/core.sc2mod/base.sc2data/GameData/Assets.txt", "mods/liberty.sc2mod/base.sc2data/GameData/Assets.txt",
                          "mods/core.sc2mod/base.sc2data/GameData/AssetsProduct.txt"}) {
        const std::vector<std::uint8_t> b = read(f);
        if (!b.empty()) tables_->assets.load(b);
    }
    // The product strings come first: the shared strings after them win where both name a key.
    static const bool product_old = std::getenv("OMC_PRODUCT_STRINGS_OLD") != nullptr;
    if (!product_old) {
        const std::vector<std::uint8_t> b = read("mods/core.sc2mod/enus.sc2data/LocalizedData/GameStringsProduct.txt");
        if (!b.empty()) tables_->strings.load(b);
    }
    for (const char* f : {"mods/core.sc2mod/enus.sc2data/LocalizedData/GameStrings.txt",
                          "mods/liberty.sc2mod/enus.sc2data/LocalizedData/GameStrings.txt",
                          "mods/core.sc2mod/enus.sc2data/LocalizedData/GameHotkeys.txt"}) {
        const std::vector<std::uint8_t> b = read(f);
        if (!b.empty()) tables_->strings.load(b);
    }
    tables_->styles = std::make_unique<ui::StyleSet>();
    for (const char* mod : kStyleMods) {
        const std::vector<std::uint8_t> b = read(std::string(mod) + "UI/FontStyles.SC2Style");
        if (!b.empty()) tables_->styles->ingest(std::string(b.begin(), b.end()));
    }
    ok_ = !tables_->assets.empty() && !tables_->strings.empty() && tables_->styles->style_count() > 0 && layout_namespace(store_, kCoreLayoutRoot) != nullptr;
    return ok_;
}

std::string RetailGlue::text(const std::string& ref) const {
    if (ref.empty()) return ref;
    if (ref[0] != '@') return ref;
    const std::string r = tables_->strings.resolve(ref);
    if (r == ref) return std::string();
    return markup_old() ? r : plain_text(r);
}

int RetailGlue::hot_letter(const std::string& ref) const {
    if (ref.empty() || ref[0] != '@') return -1;
    const std::string r = tables_->strings.resolve(ref);
    const std::size_t at = r.find("<h/>");
    if (r == ref || at == std::string::npos) return -1;
    return int(plain_text(r.substr(0, at)).size());
}

const ui::FontStyle& RetailGlue::style(const std::string& name) {
    static const ui::FontStyle none;
    if (!tables_->styles) return none;
    const bool by_race = !skin_.empty() && name.rfind("@@", 0) == 0;
    const std::string raced_key = by_race ? name + '\x1f' + skin_ : std::string();
    const std::string& key = by_race ? raced_key : name;
    const auto known = style_cache_.find(key);
    if (known != style_cache_.end()) return known->second;
    ui::FontStyle& out = style_cache_[key];
    std::string n = name;
    const bool raced = n.rfind("@@", 0) == 0;
    while (!n.empty() && (n[0] == '@' || n[0] == '#')) n.erase(0, 1);
    if (raced && !skin_.empty()) {
        const ui::FontStyle st = tables_->styles->resolve(n + "_" + skin_);
        if (st.ok()) return out = st;
    }
    return out = tables_->styles->resolve(n);
}

std::unique_ptr<render::OverlayFont> RetailGlue::load_font(casc::Storage& store, const std::string& name) {
    auto f = std::make_unique<render::OverlayFont>();
    for (const char* mod : kFontMods) {
        try {
            if (f->load(store.read_by_name(std::string(mod) + name))) return f;
        } catch (const std::exception&) {
        }
    }
    return nullptr;
}

MenuAhead::Work RetailGlue::font_work(const std::string& name) {
    return [this, name](RetailGlue& g) -> MenuAhead::Adopt {
        auto got = std::make_shared<std::unique_ptr<render::OverlayFont>>(load_font(g.store_, name));
        return [this, name, got] { fonts_.emplace(name, std::move(*got)); };
    };
}

const render::OverlayFont* RetailGlue::font(const ui::FontStyle& st) {
    if (st.font.empty()) return nullptr;
    auto it = fonts_.find(st.font);
    if (it == fonts_.end() && ahead_ && ahead_->on && !window_whole_old()) {
        ahead_->ask("font|" + st.font, font_work(st.font));
        words_wait_ = true;
        return nullptr;
    }
    if (it == fonts_.end()) it = fonts_.emplace(st.font, load_font(store_, st.font)).first;
    return it->second && it->second->valid() ? it->second.get() : nullptr;
}

float RetailGlue::line_units(const ui::FontStyle& st) {
    constexpr int kSample = 1000;
    const float tall = float(st.height > 0 ? st.height : 16);
    const render::OverlayFont* f = font(st);
    return f ? tall * float(f->line_height_px(kSample)) / float(kSample) : tall;
}

ui::StyleHeight layout_line_heights(casc::Storage& store) {
    const ui::StyleSet* styles = ui::layout_line_old() ? nullptr : style_namespace(store);
    if (!styles) return {};
    return [styles, glue = std::make_shared<RetailGlue>(store)](const std::string& name) {
        const std::size_t at = name.find_first_not_of("@#");
        return at == std::string::npos ? 0 : glue->label_units(styles->resolve(name.substr(at)));
    };
}

int RetailGlue::label_units(const ui::FontStyle& st) {
    static const bool old = std::getenv("OMC_LABEL_LINE_OLD") != nullptr;
    return old || st.height <= 0 ? st.height : int(std::lround(line_units(st)));
}

float RetailGlue::text_width(const std::string& text, const std::string& style_name, float px_per_unit) {
    const ui::FontStyle& st = style(style_name);
    const int h = st.height > 0 ? st.height : 16;
    const std::string s = st.uppercase ? upper(text) : text;
    const render::OverlayFont* f = font(st);
    if (!f) return float(s.size()) * float(h) * 0.55f;
    if (px_per_unit > 0.0f) {
        const int em = std::max(1, int(std::lround(float(h) * px_per_unit)));
        int wp = 0;
        for (char c : s) wp += f->advance_px(c, em);
        return float(wp) / px_per_unit;
    }
    int w = 0;
    for (char c : s) w += f->advance_px(c, h);
    return float(w);
}

void RetailGlue::draw_label(std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h, int x0, int y0, int x1, int y1,
                            const std::string& raw, const std::string& style_name, float px_per_unit, const ui::FrameLook& look,
                            float alpha, int hot, const std::uint32_t* ink) {
    if (raw.empty() || alpha < 0.5f || rgba.size() < std::size_t(w) * h * 4) return;
    ui::PaintHash id;
    id.text(raw.data(), raw.size());
    const std::uint64_t label_op = id.h;
    int known = 0;
    if (ui::paint_probe().op_skip(label_op, ui::PaintRect{ui::paint_region().x0, ui::paint_region().y0, ui::paint_region().x1, ui::paint_region().y1}, known)) return;
    const ui::PaintOpScope op(label_op);
    OMC_PROF_SCOPE("ui.label");
    const ui::FontStyle& st = style(style_name);
    std::string s = st.uppercase ? upper(raw) : raw;
    int em = std::max(1, int(std::lround(float(st.height > 0 ? st.height : 16) * px_per_unit)));
    const render::OverlayFont* f = font(st);
    const render::OverlayFont* prev = draw::active_font();
    const bool prev_shadow = draw::text_shadow_off();
    if (f) draw::set_active_font(f);
    draw::text_shadow_off() = true;
    if (const int room = x1 - x0; !label_fit_old() && room >= em && s.find('\n') == std::string::npos && float(draw::text_w_em(s, em, 0.0f)) > float(room) * 1.02f + 2.0f) {
        const int least = std::max(1, int(std::ceil(float(em) * kLeastLabelFit)));
        while (em > least && draw::text_w_em(s, em, 0.0f) > room) --em;
        if (draw::text_w_em(s, em, 0.0f) > room) s = draw::text_ellipsis(s, em, 0.0f, room);
    }
    const int tw = draw::text_w_em(s, em, 0.0f);
    const int th = draw::text_h_em(em);
    int x = x0;
    if (st.hjustify == "Center") x = (x0 + x1 - tw) / 2;
    else if (st.hjustify == "Right") x = x1 - tw;
    ui::paint_span().note(x, x + tw, true);
    int y = y0;
    if (st.vjustify == "Middle") y = (y0 + y1 - th) / 2;
    else if (st.vjustify == "Bottom") y = y1 - th;
    std::uint8_t r = st.has_color ? st.r : 255, g = st.has_color ? st.g : 255, b = st.has_color ? st.b : 255;
    const float hi = std::max(look.hover, look.toggled);
    if (warn_tint_) {
        r = 255;
        g = 0;
        b = 0;
    } else if (look.disabled && st.has_disabled) {
        r = st.dr;
        g = st.dg;
        b = st.db;
    } else if (st.has_highlight && hi > 0.0f) {
        r = mix(r, st.hr, hi);
        g = mix(g, st.hg, hi);
        b = mix(b, st.hb, hi);
    }
    if (ink) {
        r = std::uint8_t(*ink >> 16);
        g = std::uint8_t(*ink >> 8);
        b = std::uint8_t(*ink);
    }
    if (st.glow) {
        std::uint8_t gr = st.gr, gg = st.gg, gb = st.gb;
        if (st.has_highlight_glow && hi > 0.0f && !look.disabled) {
            gr = mix(gr, st.hgr, hi);
            gg = mix(gg, st.hgg, hi);
            gb = mix(gb, st.hgb, hi);
        }
        const int d = std::max(1, int(std::lround(px_per_unit)));
        const int offs[8][2] = {{-d, 0}, {d, 0}, {0, -d}, {0, d}, {-d, -d}, {d, d}, {-d, d}, {d, -d}};
        for (const auto& o : offs) draw::text_em(rgba, w, h, x + o[0], y + o[1], s, em, 0.0f, gr, gg, gb);
    } else if (st.shadow) {
        const int d = std::max(1, int(std::lround(float(st.shadow_offset > 0 ? st.shadow_offset : 1) * px_per_unit)));
        draw::text_em(rgba, w, h, x + d, y + d, s, em, 0.0f, 0, 0, 0);
    }
    draw::text_em(rgba, w, h, x, y, s, em, 0.0f, r, g, b);
    if (hot >= 0 && std::size_t(hot) < s.size() && !look.disabled)
        draw::text_em(rgba, w, h, x + draw::text_w_em(s.substr(0, std::size_t(hot)), em, 0.0f), y, s.substr(std::size_t(hot), 1), em, 0.0f, 255, 255, 255);
    draw::text_shadow_off() = prev_shadow;
    draw::set_active_font(prev);
}

std::string RetailGlue::asset_path(const std::string& ref) const {
    if (ref.empty() || ref[0] != '@') return ref;
    const std::string path = tables_->assets.resolve(ref);
    return !path.empty() && path[0] != '@' ? path : std::string();
}

MenuAhead::Work RetailGlue::art_work(const std::string& path, bool wanted) {
    return [this, path, wanted](RetailGlue& g) -> MenuAhead::Adopt {
        auto got = std::make_shared<ArtMap>();
        got->emplace(path, load_art(g.store_, path, g.helper_));
        return [this, got, wanted] { adopt_art(std::move(*got), wanted); };
    };
}

ui::PaintImage RetailGlue::image(const std::string& ref) {
    ui::PaintImage out;
    if (ref.empty()) return out;
    std::string path = ref;
    if (ref[0] == '@') {
        path = skin_.empty() ? tables_->assets.resolve(ref) : tables_->assets.resolve(ref, skin_, std::string());
        if (path.empty() || path[0] == '@') {
            if (!missing_[ref]) {
                missing_[ref] = true;
                ++textures_missing_;
            }
            return out;
        }
    }
    auto at = art_.find(path);
    if (at == art_.end() && ahead_ && (ahead_->on || later_)) {
        ahead_->ask("art|" + path, art_work(path, true));
        return out;
    }
    if (at == art_.end()) at = art_.emplace(path, load_art(store_, path, helper_)).first;
    at->second.used = mapped_frame_;
    const IconAtlas::Icon& icon = at->second.icon;
    if (!icon.ok()) {
        if (!missing_[ref]) {
            missing_[ref] = true;
            ++textures_missing_;
        }
        return out;
    }
    out.w = icon.w;
    out.h = icon.h;
    out.rgba = &icon.rgba;
    return out;
}

std::pair<std::uint32_t, std::uint32_t> RetailGlue::natural_size(const std::string& ref) {
    if (!helper_) {
        const ui::PaintImage im = image(ref);
        return im.ok() ? std::pair{im.w, im.h} : std::pair{0u, 0u};
    }
    const auto [it, fresh] = natural_.try_emplace(skin_ + '|' + ref);
    if (!fresh) return it->second;
    if (!window_wait_old()) {
        const std::lock_guard<std::mutex> lk(tables_->sizes_lock);
        if (const auto known = tables_->sizes.find(it->first); known != tables_->sizes.end()) return it->second = known->second;
    }
    if (const ui::PaintImage im = image(ref); im.ok()) it->second = {im.w, im.h};
    const std::lock_guard<std::mutex> lk(tables_->sizes_lock);
    tables_->sizes[it->first] = it->second;
    return it->second;
}

RetailGlue::Backdrop RetailGlue::backdrop(const std::string& template_path) {
    Backdrop b;
    if (!ready()) return b;
    if (ahead_ && ahead_->on) {
        const auto known = backdrop_cache_.find(template_path);
        if (known != backdrop_cache_.end()) return known->second;
        ahead_->ask("back|" + template_path, [this, template_path](RetailGlue& g) -> MenuAhead::Adopt {
            const Backdrop found = g.backdrop(template_path);
            return [this, template_path, found] { backdrop_cache_[template_path] = found; };
        });
        throw MenuPending{};
    }
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    const ui::Frame* src = set ? set->find_template(template_path) : nullptr;
    if (!src) return b;
    b.found = true;
    if (const core::XmlNode* d = src->prop("DisplayBackgroundModel")) {
        std::string v = d->attr_or("val", "");
        for (char& c : v) c = char(std::tolower(static_cast<unsigned char>(c)));
        b.main_model = v != "false" && v != "0";
    }
    if (b.main_model) return b;
    const std::function<bool(const ui::Frame&)> walk = [&](const ui::Frame& f) {
        if (f.type == "CutsceneFrame")
            if (const core::XmlNode* file = f.prop("File")) {
                b.cutscene = file->attr_or("val", "");
                for (char& c : b.cutscene)
                    if (c == '\\') c = '/';
                if (!b.cutscene.empty()) return true;
            }
        for (const ui::Frame& c : f.children)
            if (walk(c)) return true;
        return false;
    };
    static const bool hub_old = std::getenv("OMC_CAMPAIGN_HUB_OLD") != nullptr;
    if (hub_old) {
        walk(*src);
        return b;
    }
    try {
        const ui::Frame inst = set->instantiate(*src);
        walk(inst);
    } catch (const std::exception&) {
        walk(*src);
    }
    return b;
}

RetailGlue::ListGeom RetailGlue::pulldown_list(const std::string& template_path) {
    const auto had = list_cache_.find(template_path);
    if (had != list_cache_.end()) return had->second;
    if (!ready()) return ListGeom{};
    if (ahead_ && ahead_->on) {
        ahead_->ask("list|" + template_path, [this, template_path](RetailGlue& helper) -> MenuAhead::Adopt {
            const ListGeom found = helper.pulldown_list(template_path);
            return [this, template_path, found] { list_cache_[template_path] = found; };
        });
        throw MenuPending{};
    }
    ListGeom& g = list_cache_[template_path];
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    const ui::Frame* src = set ? set->find_template(template_path) : nullptr;
    if (!src) return g;
    try {
        const ui::Frame inst = set->instantiate(*src);
        std::string menu = "PulldownMenu";
        if (const core::XmlNode* m = inst.prop("Menu")) menu = m->attr_or("val", menu);
        if (const core::XmlNode* st = inst.prop("Style")) g.value_style = st->attr_or("val", "");
        const ui::Frame* lb = nullptr;
        for (const ui::Frame& c : inst.children)
            if (c.name == menu) lb = &c;
        if (!lb) return g;
        const auto num = [](const core::XmlNode* n, const char* key, float& out) {
            if (!n) return;
            if (const std::string* v = n->attr(key)) out = float(std::atof(v->c_str()));
        };
        num(lb->prop("ItemHeight"), "val", g.item_h);
        num(lb->prop("ItemGap"), "val", g.gap);
        const core::XmlNode* in = lb->prop("Insets");
        num(in, "top", g.top);
        num(in, "left", g.left);
        num(in, "bottom", g.bottom);
        num(in, "right", g.right);
        if (const core::XmlNode* st = lb->prop("Style")) g.menu_style = st->attr_or("val", "");
        const auto art = [lb](const char* key) {
            const core::XmlNode* n = lb->prop(key);
            const std::string child = n ? n->attr_or("val", "") : std::string();
            for (const ui::Frame& c : lb->children)
                if (!child.empty() && c.name == child) return c.tmpl;
            return std::string();
        };
        g.background = art("BackgroundImage");
        g.selected = art("SelectedImage");
        g.hover = art("HoverImage");
        g.ok = g.item_h > 0.0f;
    } catch (const std::exception&) {
        g = ListGeom{};
    }
    return g;
}

float RetailGlue::tall(std::uint32_t view_w, std::uint32_t view_h) {
    static const bool old = std::getenv("OMC_WINDOW_CANVAS_OLD") != nullptr;
    return old || !view_w ? float(view_h) : std::min(float(view_h), float(view_w) * kRefH / kLeastW);
}

namespace {

platform::ScreenCover window_cover() {
    static const bool old = std::getenv("OMC_WINDOW_COVER_OLD") != nullptr;
    return old ? platform::ScreenCover{} : platform::screen_cover();
}

std::string cover_tag(const platform::ScreenCover& c) {
    if (c.left + c.top + c.right + c.bottom <= 0.0f) return {};
    return "|cover" + std::to_string(c.left) + "," + std::to_string(c.top) + "," + std::to_string(c.right) + "," + std::to_string(c.bottom);
}

void spread(float& at, float& size, float seen_at, float seen_size, float whole) {
    if (at > seen_at + 1.0f || at + size < seen_at + seen_size - 1.0f) return;
    const float mid = at + size * 0.5f, half = std::max(mid, whole - mid);
    if (std::fabs(size - seen_size) <= 1.0f) {
        at = 0.0f;
        size = whole;
    } else if (size < 2.0f * half) {
        at = mid - half;
        size = 2.0f * half;
    }
}

}

std::string RetailGlue::size_tag(std::uint32_t view_w, std::uint32_t view_h) {
    return std::to_string(view_w) + "x" + std::to_string(view_h) + cover_tag(window_cover());
}

bool RetailGlue::native_size_old() {
    static const bool old = std::getenv("OMC_LAYOUT_NATIVE_OLD") != nullptr;
    return old;
}

const RetailGlue::Scene* RetailGlue::scene(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h,
                                           const std::string& edit_tag, const Edit& edit) {
    return build_scene(template_path, view_w, view_h, {}, edit_tag, edit ? WindowEdit([edit](RetailGlue&, Scene&, ui::Frame& root) { edit(root); }) : WindowEdit{});
}

const RetailGlue::Scene* RetailGlue::window_scene(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h, const std::string& edit_tag,
                                                  const std::function<WindowEdit()>& edit) {
    const platform::ScreenCover cover = window_cover();
    const std::string tag = edit_tag + cover_tag(cover);
    const std::string key = scene_key(template_path, view_w, view_h, {}, tag);
    const bool made = scenes_.count(key) != 0;
    if (!made && ahead_ && ahead_->on && ahead_->asked("scene|" + key)) {
        ahead_->ask("scene|" + key, MenuAhead::Work{});
        throw MenuPending{};
    }
    if (made || tag == edit_tag) return build_scene(template_path, view_w, view_h, {}, tag, made ? WindowEdit{} : edit());
    return build_scene(template_path, view_w, view_h, {}, tag, [cover, own = edit()](RetailGlue& glue, Scene& s, ui::Frame& root) {
        s.seen = {cover.left * s.canvas_w, cover.top * s.canvas_h, (1.0f - cover.left - cover.right) * s.canvas_w, (1.0f - cover.top - cover.bottom) * s.canvas_h};
        if (own) own(glue, s, root);
    });
}

void RetailGlue::need(const Scene& s) {
    if (!ahead_ || !ahead_->on) return;
    int hidden_from = -1;
    for (std::size_t k = 0; k < s.frames.size() && k < s.props.size(); ++k) {
        const ui::SolvedFrame& f = s.frames[k];
        const ui::PaintProps& p = s.props[k];
        if (hidden_from >= 0 && f.depth > hidden_from) continue;
        hidden_from = -1;
        if (p.hidden || f.type == "BlurFrame") {
            hidden_from = f.depth;
            continue;
        }
        for (const ui::PaintLayer& l : p.layer) image(l.texture);
        if (p.has_text) need_font(p.style);
    }
}

void RetailGlue::need_font(const std::string& style_name) {
    if (ahead_ && ahead_->on) font(style(style_name));
}

void RetailGlue::need_model(int kind, const std::string& link) const {
    if (ahead_ && ahead_->on && model_ready_ && !link.empty() && !model_ready_(kind, link)) ahead_->waiting = true;
}

void RetailGlue::hold(bool opening) {
    const bool words = std::exchange(words_wait_, false);
    if (!ahead_ || !ahead_->on || !ahead_->waiting) return;
    if (!opening || words || window_wait_old()) throw MenuPending{};
    ahead_->waiting = false;
}

RetailGlue::AtOnce::AtOnce(RetailGlue& g, bool pictures_later) : ahead(g.ahead_), glue(g), on(ahead && ahead->on), later(g.later_), waited(ahead && ahead->waiting) {
    if (ahead) ahead->on = false;
    if (pictures_later && on && !window_wait_old()) glue.later_ = true;
}

RetailGlue::AtOnce::~AtOnce() {
    if (ahead) ahead->on = on;
    if (ahead && glue.later_ && !later) ahead->waiting = waited;
    glue.later_ = later;
}

bool window_wait_old() {
    static const bool old = window_whole_old() || std::getenv("OMC_WINDOW_WAIT_OLD") != nullptr;
    return old;
}

void RetailGlue::foresee(const std::vector<std::string>& refs) {
    if (!ahead_ || !ready()) return;
    for (const std::string& ref : refs) {
        const std::string path = skin_.empty() || ref.empty() || ref[0] != '@' ? asset_path(ref) : tables_->assets.resolve(ref, skin_, std::string());
        if (!path.empty() && path[0] != '@' && !art_.count(path))
            ahead_->ask_next("art|" + path, [this, ref, race = skin_](RetailGlue& g) -> MenuAhead::Adopt {
                g.skin_ = race;
                g.natural_.erase(race + '|' + ref);
                g.natural_size(ref);
                g.image(ref);
                g.skin_.clear();
                auto got = std::make_shared<ArtMap>();
                got->swap(g.art_);
                return [this, got] { adopt_art(std::move(*got), false); };
            });
    }
}

const RetailGlue::Scene* RetailGlue::scene(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h,
                                           const std::vector<std::string>& show) {
    return build_scene(template_path, view_w, view_h, show, std::string(), WindowEdit{});
}

std::string RetailGlue::scene_key(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h, const std::vector<std::string>& show,
                                  const std::string& edit_tag) const {
    std::string key = template_path + "|" + std::to_string(view_w) + "x" + std::to_string(view_h) + "|" + skin_;
    for (const std::string& n : show) key += "|" + n;
    if (!edit_tag.empty()) key += "|#" + edit_tag;
    return key;
}

const RetailGlue::Scene* RetailGlue::build_scene(const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h,
                                                 const std::vector<std::string>& show, const std::string& edit_tag, const WindowEdit& edit) {
    if (!view_w || !view_h || !ready()) return nullptr;
    OMC_PROF_SCOPE("ui.glue_scene");
    const std::string key = scene_key(template_path, view_w, view_h, show, edit_tag);
    auto it = scenes_.find(key);
    if (it != scenes_.end()) {
        it->second.used = mapped_frame_;
        return it->second.frames.empty() ? nullptr : &it->second;
    }
    if (ahead_ && ahead_->on) {
        ask_scene(key, template_path, view_w, view_h, show, edit_tag, edit, true);
        throw MenuPending{};
    }
    Scene& s = scene_slot(key);
    s.root = template_path;
    s.view_w = view_w;
    s.view_h = view_h;
    s.canvas_h = kRefH * float(view_h) / tall(view_w, view_h);
    s.canvas_w = s.canvas_h * float(view_w) / float(view_h);
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    if (!set) return nullptr;
    const ui::Frame* src = set->find_template(template_path);
    if (!src) return nullptr;
    std::vector<bool> other_race;
    try {
        ui::Frame inst = set->instantiate(*src);
        if (edit) edit(*this, s, inst);
        if (!skin_.empty()) {
            const std::function<void(ui::Frame&)> walk = [&](ui::Frame& f) {
                bool other = false;
                if (const core::XmlNode* d = f.prop("RequiredDefines")) {
                    const std::string v = "|" + d->attr_or("val", "") + "|";
                    other = v != "||" && v.find("|" + skin_ + "|") == std::string::npos;
                }
                other_race.push_back(other);
                const core::XmlNode* tex = f.prop("Texture");
                const core::XmlNode* tt = f.prop("TextureType");
                const std::string ttv = tt ? tt->attr_or("val", "") : std::string();
                if (f.type == "Image" && tex && (ttv.empty() || ttv == "Normal") && (!f.prop("Width") || !f.prop("Height"))) {
                    const auto [w, h] = natural_size(tex->attr_or("val", ""));
                    if (w && h) {
                        if (!f.prop("Width")) f.props.push_back(core::XmlNode{"Width", {{"val", std::to_string(w)}}, {}, {}});
                        if (!f.prop("Height")) f.props.push_back(core::XmlNode{"Height", {{"val", std::to_string(h)}}, {}, {}});
                    }
                }
                for (ui::Frame& c : f.children) walk(c);
            };
            walk(inst);
        } else if (!native_size_old()) {
            const std::function<void(ui::Frame&)> walk = [&](ui::Frame& f) {
                const core::XmlNode* tex = f.prop("Texture");
                const core::XmlNode* tt = f.prop("TextureType");
                const std::string ttv = tt ? tt->attr_or("val", "") : std::string();
                if (f.type == "Image" && tex && (ttv.empty() || ttv == "Normal") && (!f.prop("Width") || !f.prop("Height"))) {
                    bool l = false, r = false, t = false, b = false;
                    for (const core::XmlNode& p : f.props) {
                        if (p.name != "Anchor") continue;
                        const std::string side = p.attr_or("side", "");
                        if (side.empty()) l = r = t = b = true;
                        else if (side == "Left") l = true;
                        else if (side == "Right") r = true;
                        else if (side == "Top") t = true;
                        else if (side == "Bottom") b = true;
                    }
                    const bool need_w = !f.prop("Width") && !(l && r), need_h = !f.prop("Height") && !(t && b);
                    if (need_w || need_h) {
                        const auto [w, h] = natural_size(tex->attr_or("val", ""));
                        if (w && h) {
                            if (need_w) f.props.push_back(core::XmlNode{"Width", {{"val", std::to_string(w)}}, {}, {}});
                            if (need_h) f.props.push_back(core::XmlNode{"Height", {{"val", std::to_string(h)}}, {}, {}});
                        }
                    }
                }
                for (ui::Frame& c : f.children) walk(c);
            };
            walk(inst);
        }
        ui::SolveOptions o;
        o.text = [this](const std::string& ref) { return text(ref); };
        o.data = [](const std::string& target, const std::string& property) {
            (void)target;
            if (property == "IsOnline" || property == "IsLoggedIn" || property == "IsBattlenetAvailable") return std::string("false");
            return std::string();
        };
        o.style_height = [this](const std::string& name) { return label_units(style(name)); };
        const float px_per_unit = s.scale();
        o.text_width = [this, px_per_unit](const std::string& t, const std::string& st) { return text_width(t, st, px_per_unit); };
        const bool inset = s.seen.w > 0.0f && s.seen.h > 0.0f;
        s.frames = ui::solve_layout(inst, inset ? s.seen : ui::Rect{0.0f, 0.0f, s.canvas_w, s.canvas_h}, o, &s.props);
        static const bool listed = std::getenv("OMC_LINE_HEIGHT_LIST") != nullptr;
        if (listed) list_moved_labels(template_path, inst, s, o);
        for (ui::SolvedFrame& f : s.frames) {
            if (!inset || f.type != "Image" || f.rect.w < s.seen.w - 1.0f || f.rect.h < s.seen.h - 1.0f) continue;
            spread(f.rect.x, f.rect.w, s.seen.x, s.seen.w, s.canvas_w);
            spread(f.rect.y, f.rect.h, s.seen.y, s.seen.h, s.canvas_h);
        }
    } catch (const std::exception&) {
        s.frames.clear();
        s.props.clear();
        return nullptr;
    }
    if (other_race.size() == s.props.size())
        for (std::size_t i = 0; i < s.props.size(); ++i)
            if (other_race[i]) s.props[i].hidden = true;
    for (std::size_t i = 0; i < s.frames.size() && i < s.props.size(); ++i)
        if (std::find(show.begin(), show.end(), s.frames[i].name) != show.end()) s.props[i].hidden = false;
    label_rooms(s.frames, s.props, s.canvas_w, s.canvas_h);
    s.bytes = scene_bytes(s);
    for (const ui::PaintProps& p : s.props)
        for (const ui::PaintLayer& l : p.layer)
            if (!l.texture.empty() && ui::slice_kind(l.type) == ui::SliceKind::Border) {
                ++border_frames_;
                break;
            }
    return s.frames.empty() ? nullptr : &s;
}

std::string RetailGlue::race_constant(const std::string& name) const {
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    const std::string* v = set ? set->constant(name + "_" + skin_) : nullptr;
    return v ? *v : std::string();
}

std::string RetailGlue::constant(const std::string& name) const {
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    const std::string* v = set ? set->constant(name) : nullptr;
    return v ? *v : std::string();
}

bool RetailGlue::has_template(const std::string& template_path) const {
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    return set && set->find_template(template_path);
}

void RetailGlue::list_moved_labels(const std::string& template_path, const ui::Frame& root, const Scene& s, ui::SolveOptions options) {
    options.style_height = [this](const std::string& name) { return style(name).height; };
    std::vector<ui::PaintProps> props;
    const std::vector<ui::SolvedFrame> before = ui::solve_layout(root, s.seen.w > 0.0f && s.seen.h > 0.0f ? s.seen : ui::Rect{0.0f, 0.0f, s.canvas_w, s.canvas_h}, options, &props);
    std::string moved;
    for (std::size_t i = 0; i < before.size() && before.size() == s.frames.size(); ++i) {
        const ui::Rect &a = before[i].rect, &b = s.frames[i].rect;
        if (std::max(std::fabs(a.y - b.y), std::fabs(a.h - b.h)) * s.scale() < 0.5f) continue;
        moved += " " + before[i].name + "(y" + std::to_string(int(std::lround((b.y - a.y) * s.scale()))) + ",h" + std::to_string(int(std::lround((b.h - a.h) * s.scale()))) + ")";
    }
    std::fprintf(stderr, "[line heights] %s:%s\n", template_path.c_str(), moved.empty() ? " nothing moves" : moved.c_str());
}

bool RetailGlue::instance(const std::string& template_path, ui::Frame& out) const {
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    const ui::Frame* src = set ? set->find_template(template_path) : nullptr;
    if (!src) return false;
    try {
        out = set->instantiate(*src);
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

float RetailGlue::template_value(const std::string& template_path, const std::string& frame, const std::string& prop, float fallback) const {
    const ui::LayoutSet* set = layout_namespace(store_, kCoreLayoutRoot);
    const ui::Frame* src = set ? set->find_template(template_path) : nullptr;
    if (!src) return fallback;
    try {
        const ui::Frame inst = set->instantiate(*src);
        if (const ui::Frame* f = inst.name == frame ? &inst : inst.find(frame))
            if (const core::XmlNode* p = f->prop(prop)) return std::stof(p->attr_or("val", ""));
    } catch (const std::exception&) {
    }
    return fallback;
}

int RetailGlue::find(const Scene& s, const std::string& name, const std::string& parent) const {
    for (std::size_t i = 0; i < s.frames.size(); ++i)
        if (s.frames[i].name == name && (parent.empty() || s.frames[i].parent == parent)) return int(i);
    return -1;
}

ui::Rect RetailGlue::px_rect(const Scene& s, int i) const {
    if (i < 0 || std::size_t(i) >= s.frames.size()) return ui::Rect{};
    const float k = s.scale();
    const ui::Rect& r = s.frames[std::size_t(i)].rect;
    return ui::Rect{r.x * k, r.y * k, r.w * k, r.h * k};
}

ui::Rect RetailGlue::hit_rect(const Scene& s, int i) const {
    if (i < 0 || std::size_t(i) >= s.frames.size()) return ui::Rect{};
    const int d = s.frames[std::size_t(i)].depth;
    for (std::size_t j = std::size_t(i) + 1; j < s.frames.size() && s.frames[j].depth > d; ++j)
        if (s.frames[j].depth == d + 1 && s.frames[j].name == "HitTestFrame") return px_rect(s, int(j));
    return px_rect(s, i);
}

namespace {
constexpr std::uint64_t kPinned = 120;
constexpr std::size_t kMappedCap = 256;
constexpr std::uint64_t kMappedAge = 120;
bool age_old() {
    static const bool v = std::getenv("OMC_TMPL_CACHE_AGE_OLD") != nullptr;
    return v;
}
}

RetailGlue::Art RetailGlue::load_art(casc::Storage& store, const std::string& path, bool own) {
    IconAtlas one = own ? IconAtlas(IconAtlas::Own{}) : IconAtlas();
    return Art{one.get(store, path), 0};
}

void RetailGlue::adopt_art(ArtMap&& from, bool wanted) {
    render::frame_prof_note("pictures.ready", double(from.size()));
    for (auto& kv : from) {
        kv.second.used = wanted ? mapped_frame_ : rested();
        art_.emplace(kv.first, std::move(kv.second));
    }
    trim_kept();
}

std::uint64_t RetailGlue::rested() const { return window_whole_old() ? mapped_frame_ : mapped_frame_ - std::min(mapped_frame_, kPinned); }

std::size_t RetailGlue::kept_limit_for(std::uint64_t memory) {
    constexpr std::uint64_t kSmall = 8000000000ull;
    return std::size_t(memory && memory < kSmall ? 48 : 96) << 20;
}

std::size_t RetailGlue::kept_bytes() const {
    std::size_t n = art_bytes();
    for (const auto& kv : scenes_) n += kv.second.bytes;
    return n;
}

void RetailGlue::trim_kept() {
    if (window_whole_old()) return;
    std::size_t n = kept_bytes();
    if (n <= kept_limit_) return;
    struct Old {
        std::uint64_t used;
        std::size_t bytes;
        ArtMap::iterator art;
        std::map<std::string, Scene>::iterator scene;
    };
    std::vector<Old> old;
    const auto rests = [this](std::uint64_t used) { return used + kPinned <= mapped_frame_; };
    for (auto it = art_.begin(); it != art_.end(); ++it)
        if (!it->second.icon.rgba.empty() && rests(it->second.used)) old.push_back({it->second.used, it->second.icon.rgba.size(), it, scenes_.end()});
    for (auto it = scenes_.begin(); it != scenes_.end(); ++it)
        if (it->second.bytes && rests(it->second.used)) old.push_back({it->second.used, it->second.bytes, art_.end(), it});
    std::stable_sort(old.begin(), old.end(), [](const Old& a, const Old& b) { return a.used < b.used; });
    for (const Old& o : old) {
        if (n <= kept_limit_) return;
        n -= o.bytes;
        if (o.art != art_.end()) art_.erase(o.art);
        else scenes_.erase(o.scene);
    }
}

std::size_t RetailGlue::art_bytes() const {
    std::size_t n = 0;
    for (const auto& kv : art_) n += kv.second.icon.rgba.size();
    return n;
}

void RetailGlue::trim_art() {
    if (!window_whole_old()) {
        trim_kept();
        render::frame_prof_count("ui.art_mb", double(art_bytes()) / 1048576.0);
        return;
    }
    constexpr std::size_t kMost = std::size_t(96) << 20;
    constexpr std::uint64_t kIdle = 600;
    std::size_t n = art_bytes();
    render::frame_prof_count("ui.art_mb", double(n) / 1048576.0);
    while (n > kMost) {
        auto oldest = art_.end();
        for (auto it = art_.begin(); it != art_.end(); ++it)
            if (!it->second.icon.rgba.empty() && it->second.used + kIdle < mapped_frame_ && (oldest == art_.end() || it->second.used < oldest->second.used)) oldest = it;
        if (oldest == art_.end()) return;
        n -= oldest->second.icon.rgba.size();
        art_.erase(oldest);
    }
}

void RetailGlue::reset_pass() {
    skin_.clear();
    warn_tint_ = false;
}

RetailGlue::Scene& RetailGlue::scene_slot(const std::string& key) {
    constexpr std::size_t kScenes = 48;
    while (scenes_.size() > kScenes) {
        auto oldest = scenes_.begin();
        for (auto e = scenes_.begin(); e != scenes_.end(); ++e)
            if (e->second.used < oldest->second.used) oldest = e;
        if (oldest->second.used + 1 >= mapped_frame_) break;
        scenes_.erase(oldest);
    }
    Scene& s = scenes_[key];
    s.used = mapped_frame_;
    return s;
}

void RetailGlue::ask_scene(const std::string& key, const std::string& template_path, std::uint32_t view_w, std::uint32_t view_h,
                           const std::vector<std::string>& show, const std::string& edit_tag, const WindowEdit& edit, bool wanted, bool pictures) {
    const std::string race = skin_;
    const std::uint64_t round = ahead_->next_round();
    MenuAhead::Work work = [this, key, template_path, view_w, view_h, show, edit_tag, edit, race, pictures, round](RetailGlue& g) -> MenuAhead::Adopt {
        g.skin_ = race;
        g.build_scene(template_path, view_w, view_h, show, edit_tag, edit);
        g.skin_.clear();
        auto made = std::make_shared<Scene>();
        const auto at = g.scenes_.find(key);
        if (at != g.scenes_.end()) *made = std::move(at->second);
        g.scenes_.clear();
        auto art = std::make_shared<ArtMap>();
        art->swap(g.art_);
        return [this, key, made, art, pictures, round, race] {
            adopt_art(std::move(*art), !pictures);
            Scene& s = scene_slot(key);
            s = std::move(*made);
            s.used = pictures ? rested() : mapped_frame_;
            if (pictures && ahead_->next_round() == round) {
                const SkinScope skin(*this, race);
                ask_pictures(s);
            }
            trim_kept();
        };
    };
    if (pictures) ahead_->ask_next("scene|" + key, std::move(work));
    else ahead_->ask("scene|" + key, std::move(work), wanted);
}

void RetailGlue::ask_pictures(const Scene& s) {
    static const bool fonts_late = std::getenv("OMC_WINDOW_FONTS_AHEAD_OLD") != nullptr;
    int hidden_from = -1;
    for (std::size_t k = 0; k < s.frames.size() && k < s.props.size(); ++k) {
        const ui::SolvedFrame& f = s.frames[k];
        if (hidden_from >= 0 && f.depth > hidden_from) continue;
        hidden_from = -1;
        if (s.props[k].hidden || f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage") {
            hidden_from = f.depth;
            continue;
        }
        if (const std::string& name = !fonts_late && !s.props[k].style.empty() ? style(s.props[k].style).font : std::string(); !name.empty() && !fonts_.count(name))
            ahead_->ask_next("font|" + name, font_work(name));
        const std::string& ref = s.props[k].layer[0].texture;
        const std::string path = skin_.empty() || ref.empty() || ref[0] != '@' ? asset_path(ref) : tables_->assets.resolve(ref, skin_, std::string());
        if (!path.empty() && path[0] != '@' && !art_.count(path)) ahead_->ask_next("art|" + path, art_work(path, false));
    }
}

void RetailGlue::warm(std::uint32_t view_w, std::uint32_t view_h, const std::vector<AheadScene>& scenes) {
    if (!ahead_ || !ready()) return;
    for (const AheadScene& a : scenes) {
        const std::string key = scene_key(a.path, view_w, view_h, a.show, std::string());
        const auto had = scenes_.find(key);
        if (had == scenes_.end()) ask_scene(key, a.path, view_w, view_h, a.show, std::string(), WindowEdit{}, false, true);
        else ask_pictures(had->second);
    }
}

void RetailGlue::warm(std::uint32_t view_w, std::uint32_t view_h) {
    if (!ahead_ || !ready()) return;
    for (const AheadScene& a : ahead_scenes()) {
        std::string key = a.path + "|" + std::to_string(view_w) + "x" + std::to_string(view_h) + "|";
        for (const std::string& n : a.show) key += "|" + n;
        if (!scenes_.count(key)) ask_scene(key, a.path, view_w, view_h, a.show, std::string(), WindowEdit{}, false);
    }
}

void RetailGlue::end_frame() {
    ++mapped_frame_;
    if (mapped_frame_ % 60 == 0) trim_art();
    if (age_old() || mapped_frame_ <= kMappedAge) return;
    const std::uint64_t cut = mapped_frame_ - kMappedAge;
    for (auto e = mapped_.begin(); e != mapped_.end();) {
        if (e->second.used < cut) e = mapped_.erase(e);
        else ++e;
    }
}

void RetailGlue::release_mapped() {
    std::map<std::string, Mapped>().swap(mapped_);
}

int RetailGlue::paint_template_at(const std::string& template_path, const ui::Rect& px, std::vector<std::uint8_t>& rgba, std::uint32_t w,
                                  std::uint32_t h, const std::string& label, const ui::FrameLook& look) {
    std::vector<std::pair<std::string, std::string>> texts;
    if (!label.empty()) texts.emplace_back("Label", label);
    return paint_template_at(template_path, px, rgba, w, h, texts, look);
}

int RetailGlue::paint_template_at(const std::string& template_path, const ui::Rect& px, std::vector<std::uint8_t>& rgba, std::uint32_t w,
                                  std::uint32_t h, const std::vector<std::pair<std::string, std::string>>& texts, const ui::FrameLook& look,
                                  const Skip& extra_skip, const std::vector<std::string>& show) {
    OMC_PROF_SCOPE("ui.tmpl");
    const Scene* base = scene(template_path, w, h, show);
    if (!base || base->frames.empty() || px.w <= 0.0f || px.h <= 0.0f) return 0;
    const auto skip_fn = [&extra_skip](const ui::SolvedFrame& f) {
        return f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage" || (extra_skip && extra_skip(f));
    };
    const auto look_fn = [look](const std::string&) { return look; };
    static const bool cache_old = std::getenv("OMC_TMPL_SCENE_CACHE_OLD") != nullptr;
    Scene* cached = nullptr;
    if (!cache_old) {
        std::string& key = mapped_key_;
        key.assign(template_path);
        key += '\x1f';
        key += std::to_string(w);
        key += 'x';
        key += std::to_string(h);
        key += '\x1f';
        key += skin_;
        for (const std::string& n : show) {
            key += '\x1e';
            key += n;
        }
        const float rect[4] = {px.x, px.y, px.w, px.h};
        key.append(reinterpret_cast<const char*>(rect), sizeof rect);
        for (const auto& kv : texts) {
            key += '\x1d';
            key += kv.first;
            key += '\x1c';
            key += kv.second;
        }
        auto it = mapped_.find(key);
        if (it != mapped_.end()) {
            it->second.used = mapped_frame_;
            return paint(it->second.scene, rgba, w, h, look_fn, skip_fn);
        }
        if (age_old()) {
            if (mapped_.size() > kMappedCap) mapped_.clear();
        } else if (mapped_.size() >= kMappedCap) {
            auto oldest = mapped_.begin();
            for (auto e = mapped_.begin(); e != mapped_.end(); ++e)
                if (e->second.used < oldest->second.used) oldest = e;
            mapped_.erase(oldest);
        }
        Mapped& m = mapped_[key];
        m.used = mapped_frame_;
        cached = &m.scene;
    }
    Scene local;
    Scene& s = cached ? *cached : local;
    {
        OMC_PROF_SCOPE("ui.tmpl_map");
        s = *base;
        const float k = s.scale();
        const ui::Rect root = s.frames[0].rect;
        const ui::Rect t{px.x / k, px.y / k, px.w / k, px.h / k};
        auto map = [](float v, float r0, float rw, float t0, float tw) {
            const float lo = v - r0, hi = r0 + rw - v;
            return lo <= hi ? t0 + lo : t0 + tw - hi;
        };
        std::vector<bool> used(texts.size(), false);
        for (std::size_t j = 0; j < s.frames.size(); ++j) {
            ui::Rect& r = s.frames[j].rect;
            if (j == 0) {
                r = t;
            } else {
                const float x0 = map(r.x, root.x, root.w, t.x, t.w), x1 = map(r.x + r.w, root.x, root.w, t.x, t.w);
                const float y0 = map(r.y, root.y, root.h, t.y, t.h), y1 = map(r.y + r.h, root.y, root.h, t.y, t.h);
                r = ui::Rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
            }
            std::fill(std::begin(s.frames[j].room), std::end(s.frames[j].room), 0.0f);
            for (std::size_t q = 0; q < texts.size(); ++q)
                if (!used[q] && s.frames[j].name == texts[q].first) {
                    s.frames[j].text = texts[q].second;
                    s.props[j].has_text = !texts[q].second.empty();
                    used[q] = true;
                    break;
                }
        }
    }
    return paint(s, rgba, w, h, look_fn, skip_fn);
}

int RetailGlue::paint(const Scene& s, std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h, const Look& look,
                      const Skip& skip, int only_subtree) {
    if (rgba.size() < std::size_t(w) * h * 4) return 0;
    const float k = s.scale();
    ui::PaintEnv env;
    env.sx = env.sy = k;
    env.tex_scale = k;
    env.skip = skip;
    ui::note_blur_frames(int(w), int(h), s.frames, s.props, env, std::size_t(std::max(0, only_subtree)));
    ui::PaintHash id;
    id.add(s.frames.size(), only_subtree);
    int known = 0;
    if (ui::paint_probe().op_skip(id.h, ui::PaintRect{ui::paint_region().x0, ui::paint_region().y0, ui::paint_region().x1, ui::paint_region().y1}, known)) return known;
    ui::PaintOpScope op(id.h);
    const std::vector<ui::SolvedFrame>* frames = &s.frames;
    const std::vector<ui::PaintProps>* props = &s.props;
    std::vector<ui::SolvedFrame> sub_f;
    std::vector<ui::PaintProps> sub_p;
    if (only_subtree >= 0 && std::size_t(only_subtree) < s.frames.size()) {
        const int d = s.frames[std::size_t(only_subtree)].depth;
        for (std::size_t j = std::size_t(only_subtree); j < s.frames.size(); ++j) {
            if (j > std::size_t(only_subtree) && s.frames[j].depth <= d) break;
            sub_f.push_back(s.frames[j]);
            sub_p.push_back(s.props[j]);
        }
        frames = &sub_f;
        props = &sub_p;
    }
    env.image = [this](const std::string& ref) { return image(ref); };
    env.look = look;
    env.label = [this, &rgba, w, h, k](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1,
                                       const ui::FrameLook& lk, float alpha) {
        OMC_PROF_SCOPE("ui.glue_label");
        const ui::FontStyle& st = style(p.style);
        if (!label_fit_old() && f.text.find(' ') != std::string::npos) {
            int a = x0, b = x1;
            if (float(y1 - y0) < 2.0f * line_units(st) * k) label_span(f, st, k, a, b);
            if (text_width(f.text, p.style, k) * k > float(b - a) * 1.02f + 2.0f && label_height(f, st, k, float(y1 - y0)) >= 2.0f * line_units(st) * k) {
                panel_label(*this, {rgba, w, h, k}, f, p, {float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, lk, 1.0f, -1);
                return;
            }
        }
        if (!label_fit_old()) label_span(f, st, k, x0, x1);
        draw_label(rgba, w, h, x0, y0, x1, y1, f.text, p.style, k, lk, alpha);
    };
    ui::PaintTarget t;
    t.rgba = &rgba;
    t.w = w;
    t.h = h;
    OMC_PROF_SCOPE("ui.glue_paint");
    ui::PaintStats& ps = ui::paint_stats();
    const long long ser0 = ps.px_serial.load(), par0 = ps.px_par.load(), cs0 = ps.calls_serial.load(), cp0 = ps.calls_par.load();
    const int drawn = ui::paint_layout(t, *frames, *props, env);
    render::frame_prof_count("ui.px_serial", double(ps.px_serial.load() - ser0));
    render::frame_prof_count("ui.px_par", double(ps.px_par.load() - par0));
    render::frame_prof_count("ui.calls_serial", double(ps.calls_serial.load() - cs0));
    render::frame_prof_count("ui.calls_par", double(ps.calls_par.load() - cp0));
    op.result = drawn;
    return drawn;
}

}
