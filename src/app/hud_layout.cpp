#include "omc/app/hud_layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/ui_layout_source.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/xml.hpp"
#include "omc/ui/layout.hpp"

namespace omc::app {

namespace {

HudAuthoredRects::R find_rect(const std::vector<ui::SolvedFrame>& solved, const std::string& name,
                              float cw, float ch, const char* parent = nullptr) {
    for (const ui::SolvedFrame& f : solved) {
        if (f.name != name) continue;
        if (parent && f.parent != parent) continue;
        if (f.rect.w <= 0 || f.rect.h <= 0) continue;
        if (f.rect.w > cw || f.rect.h > ch) continue;
        return {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
    }
    return {};
}

constexpr float kAspectSteps = 4096.0f;

}

const HudPauseRects* hud_pause_rects(casc::Storage& store, float aspect, bool replay, bool end_page, const EndPageItems& items) {
    if (!(aspect > 0.1f) || aspect > 10.0f) return nullptr;
    const int akey = int(std::lround(aspect * kAspectSteps));
    static std::map<std::pair<const casc::Storage*, int>, std::unique_ptr<HudPauseRects>> cache;
    auto key = std::make_pair(static_cast<const casc::Storage*>(&store), (akey + ui_scale_key() * 1000000) * 24 + (end_page ? 2 + 3 * items.key() : replay ? 1 : 0));
    auto it = cache.find(key);
    if (it != cache.end()) return it->second && it->second->ok ? it->second.get() : nullptr;
    if (cache.size() >= 32) cache.clear();
    auto& slot = cache[key];
    const ui::LayoutSet* set = layout_namespace(store);
    if (!set) return nullptr;
    const ui::Frame* dlg = set->find_template("GameMenuDialog/GameMenuDialogTemplate");
    if (!dlg) return nullptr;
    try {
        const float ch = pause_menu_ref_height();
        const float cw = ch * (float(akey) / kAspectSteps);
        ui::Frame inst = set->instantiate(*dlg);
        const bool old = pause_menu_old();
        if (!old) pause_menu_edit(inst, PauseMenuState{false, end_page ? PauseQuitText::EndGamePage : replay ? PauseQuitText::QuitReplay : PauseQuitText::Surrender, items, 0});
        const std::vector<ui::SolvedFrame> solved = ui::solve_layout(inst, ui::Rect{0, 0, cw, ch}, ui::TextResolver{}, ui::FrameCollapsed{}, ui::DataResolver{}, layout_line_heights(store));
        auto r = std::make_unique<HudPauseRects>();
        r->canvas_w = cw;
        std::size_t i0 = solved.size();
        for (std::size_t i = 0; i < solved.size(); ++i)
            if (solved[i].name == "MainPanel") { i0 = i; break; }
        if (i0 < solved.size()) {
            const int d0 = solved[i0].depth;
            const ui::SolvedFrame& mp = solved[i0];
            r->panel = {mp.rect.x, mp.rect.y, mp.rect.x + mp.rect.w, mp.rect.y + mp.rect.h};
            for (std::size_t i = i0 + 1; i < solved.size() && solved[i].depth > d0; ++i) {
                const ui::SolvedFrame& f = solved[i];
                if (!old) {
                    const HudPauseRects::R b{f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
                    if (f.name == "ReturnControl") r->resume = b;
                    else if (f.name == "QuitControl") r->quit = b;
                    else if (f.name == "SaveControl") r->save = b;
                    else if (f.name == "LoadControl") r->load = b;
                    else if (f.name == "OptionsControl") r->settings = b;
                    else if (f.name == "PauseControl") r->pause = b;
                    else if (f.name == "AchievementsControl") r->achievements = b;
                    else if (f.name == "MessageLogControl") r->messages = b;
                    else if (f.name == "RestartMenuControl") r->restart = b;
                    else if (f.name == "QuitCampaignControl") r->quit_campaign = b;
                    else if (f.name == kLevelsControl) r->levels = b;
                    continue;
                }
                if (f.name != "Button" || f.rect.w <= 0 || f.rect.h <= 0) continue;
                if (f.parent == "ReturnButton" && !r->resume.ok()) r->resume = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
                else if (f.parent == "QuitButton" && !r->quit.ok()) r->quit = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
                else if (f.parent == "SaveButton" && !r->save.ok()) r->save = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
                else if (f.parent == "LoadButton" && !r->load.ok()) r->load = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
            }
        }
        if (old && r->panel.ok() && r->resume.ok() && r->quit.ok() && std::fabs(r->resume.y0 - r->quit.y0) < 1.0f) {
            const float row = 70.0f, top = r->panel.y0 + 86.0f;
            auto place = [&](HudPauseRects::R& b, int index) {
                const float h = b.y1 - b.y0;
                b.y0 = top + row * float(index) + 8.0f;
                b.y1 = b.y0 + h;
            };
            int index = 0;
            if (r->load.ok() || r->save.ok()) {
                if (r->load.ok()) place(r->load, index);
                if (r->save.ok()) place(r->save, index);
                ++index;
            }
            r->settings = r->quit;
            place(r->settings, index++);
            place(r->quit, index++);
            place(r->resume, index++);
            r->panel.y1 = std::max(r->panel.y1, r->resume.y1 + 30.0f);
        }
        r->ok = r->panel.ok() && r->resume.ok() && (r->quit.ok() || (end_page && !items.abort));
        slot = std::move(r);
    } catch (const std::exception&) {
        slot.reset();
    }
    return slot && slot->ok ? slot.get() : nullptr;
}

static ui::StyleHeight hud_lines(casc::Storage& store) {
    static const bool old = std::getenv("OMC_HUD_LINE_OLD") != nullptr;
    return old ? ui::StyleHeight{} : layout_line_heights(store);
}

const MeleeGameUiSolve* melee_gameui_solve(casc::Storage& store, float aspect) {
    if (!(aspect > 0.1f) || aspect > 10.0f) return nullptr;
    const int akey = int(std::lround(aspect * kAspectSteps));
    static std::mutex lock;
    const std::lock_guard<std::mutex> held(lock);
    static std::map<std::pair<const casc::Storage*, int>, std::unique_ptr<MeleeGameUiSolve>> cache;
    auto key = std::make_pair(static_cast<const casc::Storage*>(&store), akey + ui_scale_key() * 1000000);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second.get();
    if (cache.size() >= 8) cache.clear();
    auto& slot = cache[key];
    const ui::LayoutSet* set = layout_namespace(store);
    if (!set) return nullptr;
    const ui::Frame* gui = set->find_template("GameUI/GameUI");
    if (!gui) return nullptr;
    try {
        const float ch = ref_height();
        const float cw = ch * (float(akey) / kAspectSteps);
        auto s = std::make_unique<MeleeGameUiSolve>();
        s->root = set->instantiate(*gui);
        s->canvas_w = cw;
        s->canvas_h = ch;
        static const char* const kMeleeCollapsed[] = {
            "CashPanel",         "TeamResourceButton",     "ResourceLabel2",
            "ResourceLabel3",    "ResourceIconBackground2", "ResourceIconBackground3",
            "ResourceIcon2",     "ResourceIcon3",          "UpkeepLabel"};
        auto melee_collapsed = [](const ui::Frame& f) {
            for (const char* n : kMeleeCollapsed)
                if (f.name == n) return true;
            return false;
        };
        const ui::StyleSet* styles = style_namespace(store);
        ui::StyleHeight style_height = hud_lines(store);
        if (styles && !style_height)
            style_height = [styles](const std::string& name) {
                return styles->resolve(name).height;
            };
        s->frames = ui::solve_layout(s->root, ui::Rect{0, 0, cw, ch}, ui::TextResolver{},
                                     melee_collapsed, ui::DataResolver{}, style_height);
        slot = std::move(s);
    } catch (const std::exception&) {
        slot.reset();
    }
    return slot.get();
}

namespace {

struct GameUi {
    const ui::Frame& inst;
    const std::vector<ui::SolvedFrame>& solved;
    float cw, ch;
};

void read_timing(const ui::Frame& inst, const char* frame_name, HudMessageTiming& out) {
    const ui::Frame* f = inst.find(frame_name);
    if (!f) return;
    auto num = [f](const char* tag) -> float {
        const core::XmlNode* n = f->prop(tag);
        if (!n) return 0.0f;
        const std::string v = n->attr_or("val", "");
        return v.empty() ? 0.0f : float(std::atof(v.c_str()));
    };
    out.duration_ms = num("MessageDuration");
    out.fade_ms = num("FadeDuration");
    out.max_messages = int(num("MaxMessages"));
}

void read_style(const ui::Frame& inst, const char* frame_name, std::string& out) {
    const ui::Frame* f = inst.find(frame_name);
    if (!f) return;
    if (const core::XmlNode* n = f->prop("Style")) out = n->attr_or("val", "");
}

int slot_number(const std::string& name, const char* prefix, std::size_t length, int most) {
    if (name.compare(0, length, prefix) != 0) return -1;
    const std::string digits = name.substr(length);
    if (digits.empty() || digits.size() > 2) return -1;
    int idx = 0;
    for (char ch : digits) {
        if (ch < '0' || ch > '9') return -1;
        idx = idx * 10 + (ch - '0');
    }
    return idx < most ? idx : -1;
}

int numbered_slots(const std::vector<ui::SolvedFrame>& solved, const char* prefix, std::size_t length, const char* parent, HudAuthoredRects::R* slots, int most) {
    int found = 0;
    for (const ui::SolvedFrame& f : solved) {
        if (parent && f.parent != parent) continue;
        const int idx = slot_number(f.name, prefix, length, most);
        if (idx < 0 || f.rect.w <= 0 || f.rect.h <= 0) continue;
        if (!slots[idx].ok()) ++found;
        slots[idx] = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
    }
    return found;
}

void map_rects(const GameUi& s, HudAuthoredRects& r) {
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    const float cw = s.cw, ch = s.ch;
    r.minimap = find_rect(solved, "Minimap", cw, ch);
    r.minimap_panel = find_rect(solved, "MinimapPanel", cw, ch);
    if (!r.minimap.ok()) r.minimap = r.minimap_panel;
    r.control_group = find_rect(solved, "ControlGroupPanel", cw, ch);
    r.alert = find_rect(solved, "AlertPanel", cw, ch);
    r.idle_button = find_rect(solved, "IdleButton", cw, ch);
    r.army_button = find_rect(solved, "ArmyButton", cw, ch);
    r.warp_button = find_rect(solved, "PylonButton", cw, ch);
    r.equipment = find_rect(solved, "EquipmentPanel", cw, ch);
}

void message_rects(const GameUi& s, HudAuthoredRects& r) {
    const ui::Frame& inst = s.inst;
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    const float cw = s.cw, ch = s.ch;
    r.error_display = find_rect(solved, "ErrorDisplay", cw, ch);
    r.warning_display = find_rect(solved, "WarningDisplay", cw, ch);
    read_timing(inst, "ErrorDisplay", r.error_timing);
    read_timing(inst, "WarningDisplay", r.warning_timing);
    r.chat_display = find_rect(solved, "ChatDisplay", cw, ch);
    read_timing(inst, "ChatDisplay", r.chat_timing);
    r.chat_bar = find_rect(solved, "ChatBar", cw, ch);
    r.chat_bar_bg = find_rect(solved, "BackgroundImage", cw, ch, "ChatBar");
    r.chat_recipient_image = find_rect(solved, "RecipientImage", cw, ch, "ChatBar");
    r.chat_recipient_label = find_rect(solved, "RecipientLabel", cw, ch, "ChatBar");
    r.chat_edit = find_rect(solved, "ChatEditBox", cw, ch, "ChatBar");
    auto find_spot = [&](const char* name, HudAuthoredRects::R& out) {
        if (out.ok()) return;
        for (const ui::SolvedFrame& f : solved)
            if (f.name == name && f.parent == "ChatBar" && f.rect.x >= 0 && f.rect.y >= 0) {
                out = {f.rect.x, f.rect.y, f.rect.x + std::max(1.0f, f.rect.w), f.rect.y + std::max(1.0f, f.rect.h)};
                return;
            }
    };
    r.chat_help = find_rect(solved, "HelpLabel", cw, ch, "ChatBar");
    find_spot("HelpLabel", r.chat_help);
    find_spot("RecipientLabel", r.chat_recipient_label);
}

void label_styles(const GameUi& s, HudAuthoredRects& r) {
    const ui::Frame& inst = s.inst;
    auto pane_style_of = [&](const char* frame_name, std::string& out) {
        if (const ui::Frame* pane = inst.find("InfoPaneUnit"))
            if (const ui::Frame* f = pane->find(frame_name))
                if (const core::XmlNode* n = f->prop("Style")) {
                    out = n->attr_or("val", "");
                    return;
                }
        read_style(inst, frame_name, out);
    };
    pane_style_of("NameLabel", r.style_unit_name);
    pane_style_of("TypeLabel", r.style_unit_type);
    pane_style_of("InfoLabel", r.style_unit_info);
    read_style(inst, "CountLabel", r.style_group_count);
    read_style(inst, "ChatDisplay", r.style_chat_display);
    if (const ui::Frame* bar = inst.find("ChatBar")) {
        auto bar_style = [bar](const char* frame_name, std::string& out) {
            if (const ui::Frame* f = bar->find(frame_name))
                if (const core::XmlNode* n = f->prop("Style")) out = n->attr_or("val", "");
        };
        if (const ui::Frame* edit = bar->find("ChatEditBox"))
            if (const ui::Frame* f = edit->find("Label"))
                if (const core::XmlNode* n = f->prop("Style")) r.style_chat_bar = n->attr_or("val", "");
        bar_style("RecipientLabel", r.style_chat_recipient);
        bar_style("HelpLabel", r.style_chat_help);
    }
    read_style(inst, "IndexLabel", r.style_group_index);
}

void vital_rects(const GameUi& s, HudAuthoredRects& r) {
    const ui::Frame& inst = s.inst;
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    const float cw = s.cw, ch = s.ch;
    const HudAuthoredRects::R b0 = find_rect(solved, "ControlGroupButton0", cw, ch);
    const HudAuthoredRects::R cl = find_rect(solved, "CountLabel", cw, ch, "ControlGroupButton0");
    if (b0.ok() && cl.ok()) r.group_count_box = {cl.x0 - b0.x0, cl.y0 - b0.y0, cl.x1 - b0.x0, cl.y1 - b0.y0};
    r.vital_shield = find_rect(solved, "ShieldLabel", cw, ch);
    r.vital_life = find_rect(solved, "LifeLabel", cw, ch);
    r.vital_energy = find_rect(solved, "EnergyLabel", cw, ch);
    read_style(inst, "LifeLabel", r.style_vital);
    if (r.style_vital.empty()) read_style(inst, "ShieldLabel", r.style_vital);
}

void pane_rects(const GameUi& s, HudAuthoredRects& r) {
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    const float cw = s.cw, ch = s.ch;
    r.command = find_rect(solved, "CommandPanel", cw, ch);
    r.command_tooltip = find_rect(solved, "CommandTooltip", cw, ch, "CommandPanel");
    r.info = find_rect(solved, "InfoPanel", cw, ch);
    r.unit_pane = find_rect(solved, "InfoPaneUnit", cw, ch);
    r.wireframe = find_rect(solved, "UnitWireframe", cw, ch);
    r.progress_bar = find_rect(solved, "ProgressBar", cw, ch, "ProgressContainer");
    r.progress_button = find_rect(solved, "ProgressButton", cw, ch, "ProgressContainer");
    r.progress_ok = r.progress_bar.ok() && r.progress_button.ok();
    r.portrait = find_rect(solved, "PortraitPanel", cw, ch);
    r.resource = find_rect(solved, "ResourcePanel", cw, ch);
}

void behavior_rects(const GameUi& s, HudAuthoredRects& r) {
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    int found = 0;
    for (const ui::SolvedFrame& f : solved) {
        if (f.name.size() != 13 || f.name.compare(0, 12, "BehaviorIcon") != 0) continue;
        const int idx = f.name[12] - '0';
        if (idx < 0 || idx >= 6 || f.rect.w <= 0 || f.rect.h <= 0) continue;
        if (!r.behavior_slots[idx].ok()) ++found;
        r.behavior_slots[idx] = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
    }
    if (found == 0 && r.wireframe.ok()) {
        const auto unit = (r.wireframe.x1 - r.wireframe.x0) / 140;
        const auto bx1 = r.wireframe.x0 + unit * 10, bx0 = bx1 - unit * 32;
        for (int i = 0; i < 6; ++i) {
            const auto by0 = r.wireframe.y0 + unit * 32 * i;
            r.behavior_slots[i] = {bx0, by0, bx1, by0 + unit * 32};
        }
        found = 6;
    }
    r.behavior_slots_ok = found > 0;
}

void command_rects(const GameUi& s, HudAuthoredRects& r) {
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    int found = 0;
    for (const ui::SolvedFrame& f : solved) {
        if (f.name.size() != 15 || f.name.compare(0, 13, "CommandButton") != 0) continue;
        const char a = f.name[13], b = f.name[14];
        if (a < '0' || a > '9' || b < '0' || b > '9') continue;
        const int idx = (a - '0') * 10 + (b - '0');
        if (idx >= 15 || f.rect.w <= 0 || f.rect.h <= 0) continue;
        if (f.parent != "CommandPanel") continue;
        const float cx = f.rect.x + f.rect.w * 0.5f, cy = f.rect.y + f.rect.h * 0.5f;
        if (cx < r.command.x0 || cx > r.command.x1 || cy < r.command.y0 ||
            cy > r.command.y1)
            continue;
        if (!r.buttons[idx].ok()) ++found;
        r.buttons[idx] = {f.rect.x, f.rect.y, f.rect.x + f.rect.w,
                           f.rect.y + f.rect.h};
    }
    r.buttons_ok = found == 15;
}

void page_rects(const GameUi& s, HudAuthoredRects& r) {
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    std::string pane_parent;
    for (const ui::SolvedFrame& f : solved)
        if (f.name == "PageFrame0") { pane_parent = f.parent; break; }
    int found = 0;
    for (const ui::SolvedFrame& f : solved) {
        if (f.parent != pane_parent) continue;
        if (f.name.size() != 11 || f.name.compare(0, 10, "PageButton") != 0) continue;
        const char d = f.name[10];
        if (d < '0' || d > '5' || f.rect.w <= 0 || f.rect.h <= 0) continue;
        const int idx = d - '0';
        if (!r.page_buttons[idx].ok()) ++found;
        r.page_buttons[idx] = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
    }
    r.page_buttons_ok = found == 6;
}

void resource_rects(const GameUi& s, HudAuthoredRects& r) {
    const std::vector<ui::SolvedFrame>& solved = s.solved;
    int found = 0;
    for (const ui::SolvedFrame& f : solved) {
        if (f.parent != "ResourceFrame") continue;
        if (f.rect.w <= 0 || f.rect.h <= 0) continue;
        HudAuthoredRects::R* dst = nullptr;
        if (f.name == "ResourceIcon0") dst = &r.resource_icon[0];
        else if (f.name == "ResourceIcon1") dst = &r.resource_icon[1];
        else if (f.name == "SupplyIcon") dst = &r.supply_icon;
        else if (f.name == "ResourceLabel0") dst = &r.resource_label[0];
        else if (f.name == "ResourceLabel1") dst = &r.resource_label[1];
        else if (f.name == "SupplyLabel") dst = &r.supply_label;
        if (!dst) continue;
        if (!dst->ok()) ++found;
        *dst = {f.rect.x, f.rect.y, f.rect.x + f.rect.w, f.rect.y + f.rect.h};
    }
    r.resource_icons_ok = found == 6;
}

}

const HudAuthoredRects* hud_authored_rects(casc::Storage& store, float aspect) {
    if (!(aspect > 0.1f) || aspect > 10.0f) return nullptr;
    const int akey = int(std::lround(aspect * kAspectSteps));
    static std::mutex lock;
    const std::lock_guard<std::mutex> held(lock);
    static std::map<std::pair<const casc::Storage*, int>, std::unique_ptr<HudAuthoredRects>> cache;
    auto key = std::make_pair(static_cast<const casc::Storage*>(&store), akey + ui_scale_key() * 1000000);
    auto it = cache.find(key);
    if (it != cache.end()) return it->second && it->second->ok ? it->second.get() : nullptr;
    if (cache.size() >= 32) cache.clear();

    auto& slot = cache[key];
    const MeleeGameUiSolve* sol = melee_gameui_solve(store, aspect);
    if (!sol) return nullptr;
    try {
        auto r = std::make_unique<HudAuthoredRects>();
        r->canvas_w = sol->canvas_w;
        const GameUi s{sol->root, sol->frames, sol->canvas_w, sol->canvas_h};
        map_rects(s, *r);
        message_rects(s, *r);
        label_styles(s, *r);
        vital_rects(s, *r);
        r->queue_slots_ok = numbered_slots(s.solved, "QueueButton", 11, nullptr, r->queue_slots, 8) > 0;
        r->cargo_slots_ok = numbered_slots(s.solved, "CargoButton", 11, nullptr, r->cargo_slots, 8) > 0;
        pane_rects(s, *r);
        behavior_rects(s, *r);
        if (r->command.ok()) command_rects(s, *r);
        r->group_slots_ok = numbered_slots(s.solved, "GroupUnitButton", 15, "PageFrame0", r->group_slots, 24) == 24;
        page_rects(s, *r);
        resource_rects(s, *r);
        r->ok = r->minimap.ok() && r->command.ok() && r->info.ok();
        slot = std::move(r);
    } catch (const std::exception&) {
        return nullptr;
    }
    return slot && slot->ok ? slot.get() : nullptr;
}

static bool parse_console_color(const std::string& v, int rgb[3]) {
    if (v.empty() || v[0] == '#' || v[0] == '@') return false;
    if (v.find(',') != std::string::npos) {
        int c[3] = {0, 0, 0};
        std::size_t at = 0;
        for (int i = 0; i < 3; ++i) {
            if (at >= v.size()) return false;
            std::size_t end = v.find(',', at);
            const std::string part = v.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (part.empty()) return false;
            for (char ch : part)
                if (ch < '0' || ch > '9') return false;
            const long n = std::strtol(part.c_str(), nullptr, 10);
            if (n < 0 || n > 255) return false;
            c[i] = int(n);
            if (end == std::string::npos) {
                if (i != 2) return false;
                at = v.size();
            } else {
                at = end + 1;
            }
        }
        rgb[0] = c[0];
        rgb[1] = c[1];
        rgb[2] = c[2];
        return true;
    }
    if (v.size() != 6) return false;
    for (char ch : v)
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')))
            return false;
    const long n = std::strtol(v.c_str(), nullptr, 16);
    rgb[0] = int((n >> 16) & 0xFF);
    rgb[1] = int((n >> 8) & 0xFF);
    rgb[2] = int(n & 0xFF);
    return true;
}

bool hud_console_color(casc::Storage& store, int race, const std::string& name, int rgb[3]) {
    if (name.empty()) return false;
    const char* suffix = ui::layout_race_suffix(race);
    if (!suffix || !suffix[0]) return false;
    ui::ConstScope scope;
    scope.race = suffix;
    scope.skin = suffix;
    const ui::LayoutSet* set = layout_namespace(store, kCoreLayoutRoot, scope);
    if (!set) return false;
    return parse_console_color(set->resolve("###" + name), rgb);
}

const CommandTooltipBox::Item* CommandTooltipBox::find(const std::string& name) const {
    for (const Item& i : items)
        if (i.name == name) return &i;
    return nullptr;
}

namespace {

const ui::Frame* command_tooltip_template(casc::Storage& store) {
    static std::map<const casc::Storage*, std::unique_ptr<ui::Frame>> cache;
    auto it = cache.find(&store);
    if (it != cache.end()) return it->second.get();
    auto& slot = cache[&store];
    const ui::LayoutSet* set = layout_namespace(store);
    if (!set) return nullptr;
    const ui::Frame* t = set->find_template("CommandButton/CommandTooltipTemplate");
    if (!t) return nullptr;
    try {
        slot = std::make_unique<ui::Frame>(set->instantiate(*t));
    } catch (const std::exception&) {
        slot.reset();
    }
    return slot.get();
}

float frame_num(const ui::Frame& f, const char* tag, float fallback) {
    const core::XmlNode* n = f.prop(tag);
    if (!n) return fallback;
    const std::string v = n->attr_or("val", "");
    return v.empty() ? fallback : float(std::atof(v.c_str()));
}

}

std::string command_tooltip_style(casc::Storage& store, const std::string& frame) {
    const ui::Frame* t = command_tooltip_template(store);
    if (!t) return {};
    const ui::Frame* f = t->find(frame);
    if (!f) return {};
    const core::XmlNode* n = f->prop("Style");
    return n ? n->attr_or("val", "") : std::string();
}

CommandTooltipBox command_tooltip_box(casc::Storage& store, const std::vector<CommandTooltipFrameSize>& shown) {
    CommandTooltipBox out;
    const ui::Frame* t = command_tooltip_template(store);
    if (!t) return out;
    ui::Frame root = *t;
    auto sized = [&](const std::string& name) -> const CommandTooltipFrameSize* {
        for (const CommandTooltipFrameSize& s : shown)
            if (s.name == name) return &s;
        return nullptr;
    };
    for (ui::Frame& c : root.children)
        if (const CommandTooltipFrameSize* s = sized(c.name)) {
            if (s->w > 0) c.props.push_back(core::XmlNode{"Width", {{"val", std::to_string(s->w)}}, {}, {}});
            if (s->h > 0) c.props.push_back(core::XmlNode{"Height", {{"val", std::to_string(s->h)}}, {}, {}});
        }
    const float w0 = frame_num(root, "Width", 0.0f), h0 = frame_num(root, "Height", 0.0f);
    const float wmin = frame_num(root, "MinWidth", w0), wmax = frame_num(root, "MaxWidth", w0);
    if (!(w0 > 0) || !(h0 > 0)) return out;
    const ui::FrameCollapsed collapsed = [&](const ui::Frame& f) { return sized(f.name) == nullptr; };
    std::vector<ui::SolvedFrame> solved;
    try {
        solved = ui::solve_layout(root, ui::Rect{0, 0, w0, h0}, ui::TextResolver{}, collapsed, ui::DataResolver{}, hud_lines(store));
    } catch (const std::exception&) {
        return out;
    }
    for (const ui::SolvedFrame& sf : solved) {
        if (sf.depth != 1 || !sized(sf.name)) continue;
        CommandTooltipBox::Item it;
        it.name = sf.name;
        it.rect = {sf.rect.x, sf.rect.y, sf.rect.x + sf.rect.w, sf.rect.y + sf.rect.h};
        it.texture = sf.texture;
        if (const ui::Frame* f = root.find(sf.name))
            if (const core::XmlNode* n = f->prop("Style")) it.style = n->attr_or("val", "");
        out.items.push_back(std::move(it));
    }
    const CommandTooltipBox::Item* anchor = out.find("AnchorFrame");
    if (!anchor) return out;
    out.w = std::min(std::max(anchor->rect.x1, wmin), std::max(wmin, wmax));
    out.h = anchor->rect.y1;
    out.ok = out.h > 0;
    return out;
}

}
