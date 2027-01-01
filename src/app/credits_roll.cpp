#include "omc/app/credits_roll.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <functional>
#include <utility>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"

namespace omc::app {

namespace {

constexpr const char* kPanel = "CreditsPanel/CreditsPanelTemplate";
constexpr const char* kLayout = "CreditsPanel/";
constexpr const char* kDefaultLook = "CreditsEntryDefaultTemplate";
constexpr const char* kPlainStyle = "StandardExtendedTemplate";
constexpr float kTextWidth = 1200.0f;
constexpr std::uint8_t kShade = 77;

double number(const core::XmlNode& n, const char* name) {
    const std::string* v = n.attr(name);
    return v ? std::strtod(v->c_str(), nullptr) : 0.0;
}

}

std::vector<CreditEntry> read_credits(const std::vector<std::uint8_t>& xml) {
    std::vector<CreditEntry> out;
    if (xml.empty()) return out;
    core::XmlNode root;
    try {
        root = core::xml_parse(xml);
    } catch (const std::exception&) {
        return out;
    }
    if (root.name != "CreditEntryList") return out;
    for (const core::XmlNode* n : root.elements("CreditEntry")) {
        CreditEntry e;
        const std::string type = n->attr_or("type", "");
        e.kind = type == "Background" ? CreditEntry::Kind::Background : type == "FadingFrame" ? CreditEntry::Kind::Fading : CreditEntry::Kind::Text;
        e.look = n->attr_or("templatename", "");
        if (e.look.empty()) e.look = kDefaultLook;
        e.text = n->attr_or("text", "");
        e.texture = n->attr_or("texture", "");
        e.fade_ms = std::max(0, int(number(*n, "fadetime")));
        e.offset = number(*n, "offset");
        out.push_back(std::move(e));
    }
    return out;
}

void CreditsRoll::start(std::vector<CreditEntry> entries, std::vector<float> heights) {
    entries_ = std::move(entries);
    heights_ = std::move(heights);
    heights_.resize(entries_.size(), 0.0f);
    at_.clear();
    length_ = 0.0f;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].kind == CreditEntry::Kind::Background) heights_[i] = 0.0f;
        at_.push_back(length_);
        length_ += heights_[i];
    }
    position_ = 0.0;
    pace_ = 1.0f;
    paused_ = false;
}

void CreditsRoll::advance(float ms) {
    if (!paused_ && ms > 0.0f) position_ += double(ms) / 1000.0 * double(kUnitsPerSecond * pace_);
}

void CreditsRoll::faster() { pace_ = std::min(kFastest, pace_ * kSpeedStep); }
void CreditsRoll::slower() { pace_ = std::max(kSlowest, pace_ / kSpeedStep); }

bool CreditsRoll::finished() const { return entries_.empty() || position_ >= double(length_ + kPage - 2.0f * kBar); }

float CreditsRoll::top(std::size_t entry) const { return float(double(kPage - kBar + at_[entry]) - position_); }

float CreditsRoll::seen(std::size_t entry) const {
    const CreditEntry& e = entries_[entry];
    if (e.kind != CreditEntry::Kind::Fading || e.fade_ms <= 0) return 1.0f;
    const float risen = kPage - kBar - top(entry);
    return std::clamp(risen / kUnitsPerSecond * 1000.0f / float(e.fade_ms), 0.0f, 1.0f);
}

std::string CreditsRoll::backdrop() const {
    std::string out;
    for (std::size_t i = 0; i < entries_.size() && top(i) <= kPage - kBar; ++i)
        if (entries_[i].kind == CreditEntry::Kind::Background) out = entries_[i].texture;
    return out;
}

CreditsView::Look CreditsView::look_of(const RetailGlue& glue, const std::string& name) {
    Look out;
    ui::Frame frame;
    if (glue.instance(kLayout + name, frame)) {
        const auto value = [](const ui::Frame& f, const char* prop) {
            const core::XmlNode* n = f.prop(prop);
            return n ? n->attr_or("val", "") : std::string();
        };
        out.width = std::strtof(value(frame, "Width").c_str(), nullptr);
        out.height = std::strtof(value(frame, "Height").c_str(), nullptr);
        const std::function<void(const ui::Frame&)> walk = [&](const ui::Frame& f) {
            if (out.style.empty() && f.type == "Label") out.style = value(f, "Style");
            if (out.picture.empty() && f.type == "Image") out.picture = value(f, "Texture");
            for (const ui::Frame& c : f.children) walk(c);
        };
        walk(frame);
    }
    if (out.style.empty()) out.style = kPlainStyle;
    if (out.width <= 0.0f) out.width = kTextWidth;
    return out;
}

void CreditsView::open(RetailGlue& glue) {
    std::vector<std::uint8_t> file;
    for (const char* root : {"mods/core.sc2mod/base.sc2data/", "mods/core.sc2mod/enus.sc2data/", "mods/core.sc2mod/base.sc2assets/"}) {
        try {
            file = glue.storage().read_by_name(std::string(root) + "UI/Credits.xml");
        } catch (const std::exception&) {
            file.clear();
        }
        if (!file.empty()) break;
    }
    std::vector<CreditEntry> entries = read_credits(file);
    std::vector<float> heights;
    looks_.clear();
    lines_.clear();
    for (const CreditEntry& e : entries) {
        Look look = look_of(glue, e.look);
        std::vector<std::string> lines;
        const std::string text = panel_text(e.text.empty() || e.text[0] != '@' ? e.text : glue.text(e.text));
        if (!text.empty()) lines = panel_lines(glue, text, look.style, 1.0f, look.width);
        heights.push_back(std::max(look.height, float(lines.size()) * panel_line_units(glue, look.style)));
        looks_.push_back(std::move(look));
        lines_.push_back(std::move(lines));
    }
    roll_.start(std::move(entries), std::move(heights));
    under_name_.clear();
    under_w_ = under_h_ = 0;
}

bool CreditsView::press(RetailGlue& glue, std::uint32_t w, std::uint32_t h, float x, float y) {
    const RetailGlue::Scene* scene = glue.scene(kPanel, w, h);
    if (!scene) return false;
    const auto on = [&](const char* name) {
        const ui::Rect r = glue.hit_rect(*scene, glue.find(*scene, name));
        return r.w > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
    };
    if (on("IncreaseSpeedButton")) roll_.faster();
    else if (on("DecreaseSpeedButton")) roll_.slower();
    else if (roll_.paused() && on("PlayButton")) roll_.play();
    else if (!roll_.paused() && on("PauseButton")) roll_.pause();
    else return false;
    return true;
}

void CreditsView::paint_backdrop(RetailGlue& glue, std::uint32_t w, std::uint32_t h) {
    const std::string name = roll_.backdrop();
    if (under_w_ == w && under_h_ == h && under_name_ == name) return;
    under_name_ = name;
    under_w_ = w;
    under_h_ = h;
    under_.assign(std::size_t(w) * h * 4, 0);
    draw::fill_a(under_, w, h, 0, 0, int(w), int(h), 0, 0, 0, 255);
    if (const ui::PaintImage picture = glue.image(name); picture.ok()) {
        const float k = std::max(float(w) / float(picture.w), float(h) / float(picture.h));
        const int wide = int(std::lround(float(picture.w) * k)), tall = int(std::lround(float(picture.h) * k));
        const int x = (int(w) - wide) / 2, y = (int(h) - tall) / 2;
        ui::PaintTarget target;
        target.rgba = &under_;
        target.w = w;
        target.h = h;
        ui::blit_frame(target, x, y, x + wide, y + tall, picture, ui::SliceKind::Stretch, false, k, 255, 255, 255, 1.0f, false);
    }
    draw::fill_a(under_, w, h, 0, 0, int(w), int(h), 0, 0, 0, kShade);
}

void CreditsView::paint(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    paint_backdrop(glue, w, h);
    out = under_;
    const float k = float(h) / CreditsRoll::kPage;
    const std::vector<CreditEntry>& entries = roll_.entries();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const float top = roll_.top(i), tall = roll_.height(i);
        if (top >= CreditsRoll::kPage || top + tall <= 0.0f || entries[i].kind == CreditEntry::Kind::Background) continue;
        const Look& look = looks_[i];
        const float left = (float(w) - look.width * k) * 0.5f, alpha = roll_.seen(i);
        const int x0 = int(std::lround(left)), x1 = int(std::lround(left + look.width * k));
        const std::string& picture = entries[i].texture.empty() ? look.picture : entries[i].texture;
        if (const ui::PaintImage image = glue.image(picture); image.ok()) {
            ui::PaintTarget target;
            target.rgba = &out;
            target.w = w;
            target.h = h;
            ui::blit_frame(target, x0, int(std::lround(top * k)), x1, int(std::lround((top + tall) * k)), image, ui::SliceKind::Stretch, false, k, 255, 255, 255, alpha, false);
        }
        const float line = panel_line_units(glue, look.style) * k;
        for (std::size_t n = 0; n < lines_[i].size(); ++n) {
            const float y = top * k + line * float(n);
            glue.draw_label(out, w, h, x0, int(std::lround(y)), x1, int(std::lround(y + line)), lines_[i][n], look.style, k, ui::FrameLook{}, alpha);
        }
    }
    const int bar = int(std::lround(CreditsRoll::kBar * k));
    draw::fill_a(out, w, h, 0, 0, int(w), bar, 0, 0, 0, 255);
    draw::fill_a(out, w, h, 0, int(h) - bar, int(w), int(h), 0, 0, 0, 255);
    const RetailGlue::Scene* scene = glue.scene(kPanel, w, h);
    if (!scene) return;
    const char* hidden = roll_.paused() ? "PauseButton" : "PlayButton";
    for (const char* name : {"PlayButton", "PauseButton", "IncreaseSpeedButton", "DecreaseSpeedButton"})
        if (const int at = glue.find(*scene, name); at >= 0 && std::string(name) != hidden)
            glue.paint(*scene, out, w, h, [](const std::string&) { return ui::FrameLook{}; }, [](const ui::SolvedFrame&) { return false; }, at);
}

}
