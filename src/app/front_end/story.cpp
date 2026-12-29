#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

#include "omc/app/mission_overlay.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/app/shell_mission_archive.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/story_panels_view.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/console_panel.hpp"
#include "omc/render/cutscene_render.hpp"

namespace omc::app {

namespace {

bool story_client_old() {
    const char* e = std::getenv("OMC_STORY_CLIENT_OLD");
    return e && *e && *e != '0';
}

std::string folded(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

bool first_entry_old() {
    const char* e = std::getenv("OMC_STORY_FIRST_ENTRY_OLD");
    return e && *e && *e != '0';
}

bool story_pictures_old() {
    const char* e = std::getenv("OMC_STORY_PICTURES_OLD");
    return e && *e && *e != '0';
}

bool planet_screen_old() {
    const char* e = std::getenv("OMC_STORY_PLANETS_OLD");
    return e && *e && *e != '0';
}

}

struct PlanetScreen {
    struct Picture {
        std::vector<std::uint8_t> rgba;
        std::uint32_t w = 0, h = 0;
        double at_ms = -1.0e9;
    };
    PlanetWindow window;
    bool window_open = false;
    bool launched = false;
    bool talk_escape = false;
    std::map<std::string, Picture> pictures;

    StoryPanelsView view;
    campaign::StoryPanels model;
    std::map<std::int32_t, int> planet_of;
    std::size_t signature = 0;
    std::int32_t tick = 0;
    double clock_ms = 0.0;
    bool open = false;
    std::vector<std::uint8_t> rgba;

    void mirror(const campaign::MissionScript& script, campaign::StoryPanel panel) {
        const std::int64_t balance = script.conversation_value("Credits");
        const std::size_t now = (std::size_t(script.story_panels().revision()) * 131 + std::size_t(balance)) * 8 + std::size_t(panel) + 1;
        if (now == signature) return;
        signature = now;
        model = script.story_panels();
        planet_of.clear();
        for (int k = 0; k < int(campaign::StoryKind::Count); ++k)
            for (const std::int32_t id : all_of(campaign::StoryKind(k)))
                for (int t = 0; t < int(campaign::StoryText::Count); ++t) {
                    const campaign::StoryText field = campaign::StoryText(t);
                    const std::string raw = model.find(id)->text(field);
                    const bool unseen = field == campaign::StoryText::Film && campaign::StoryKind(k) != campaign::StoryKind::Report && !story_pictures_old();
                    if (!raw.empty()) model.set_text(id, field, unseen ? std::string() : strip_text_markup(raw));
                }
        model.set_balance(0, balance);
        model.set_panel_visible(panel, 1u, true);
        if (!model.selected(0, panel) && (panel == campaign::StoryPanel::Report || first_entry_old())) {
            const campaign::StoryKind kind = panel == campaign::StoryPanel::Store    ? campaign::StoryKind::Item
                                             : panel == campaign::StoryPanel::Troops ? campaign::StoryKind::Troop
                                             : panel == campaign::StoryPanel::Report ? campaign::StoryKind::Report
                                                                                     : campaign::StoryKind::Option;
            for (const std::int32_t id : all_of(kind))
                if (model.select(0, panel, id)) break;
        }
    }

    std::vector<std::int32_t> all_of(campaign::StoryKind kind) const {
        using campaign::StoryKind;
        const StoryKind above = kind == StoryKind::Item                                  ? StoryKind::Category
                                : kind == StoryKind::Level                               ? StoryKind::Track
                                : kind == StoryKind::Option                              ? StoryKind::Level
                                                                                         : StoryKind::Count;
        if (above == StoryKind::Count) return model.entries(kind);
        std::vector<std::int32_t> out;
        for (const std::int32_t parent : all_of(above))
            for (const std::int32_t id : model.entries(kind, parent)) out.push_back(id);
        return out;
    }

    void fill(const campaign::MissionScript::PlanetPanel& panel) {
        model = campaign::StoryPanels{};
        planet_of.clear();
        std::int32_t first = 0;
        for (const campaign::MissionScript::Planet& p : panel.planets) {
            const auto text = [&](const char* key) {
                const auto it = p.text.find(key);
                return it == p.text.end() ? std::string() : strip_text_markup(it->second);
            };
            const auto either = [&](const char* a, const char* b) { return text(a).empty() ? text(b) : text(a); };
            const std::int32_t id = model.create(campaign::StoryKind::Mission);
            planet_of[id] = p.id;
            if (!first) first = id;
            model.set_text(id, campaign::StoryText::Name, either("MissionName", "MissionTitle"));
            model.set_text(id, campaign::StoryText::Place, text("PlanetName"));
            model.set_text(id, campaign::StoryText::Text, either("DescriptionText", "PlanetText"));
            model.set_text(id, campaign::StoryText::Contact, text("ContactName"));
            model.set_text(id, campaign::StoryText::ContactText, text("ContactTitle"));
            model.set_text(id, campaign::StoryText::Tech, text("TechnologyName"));
            model.set_text(id, campaign::StoryText::TechText, text("TechnologyText"));
            for (const char* key : {"PrimaryObjectiveText", "SecondaryObjectiveText"})
                if (!text(key).empty()) model.add_line(id, campaign::StoryList::Objectives, {text(key), {}, 0, false, false});
            for (const char* key : {"RewardText", "ResearchText", "BonusText"})
                if (!text(key).empty()) model.add_line(id, campaign::StoryList::Rewards, {text(key), {}, 0, false, false});
            model.set_number(id, campaign::StoryNumber::Unlocked, 1);
            model.set_number(id, campaign::StoryNumber::State, std::int32_t(campaign::StoryMissionState::Open));
            model.set_visible(id, 1u, true);
        }
        model.set_panel_visible(campaign::StoryPanel::Missions, 1u, true);
        if (first) model.select(0, campaign::StoryPanel::Missions, first);
    }
};

bool FrontEnd::question_over_panel() const {
    const char* old = std::getenv("OMC_PANEL_QUESTION_OLD");
    if ((old && *old && *old != '0') || !campaign_.mission_match || !campaign_.planets) return false;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    if (!script.planet_panel_shown() && script.story_panel_shown() == campaign::StoryPanel::Count) return false;
    return script.question_open() && (campaign_.planets->open || campaign_.planets->window_open);
}

void FrontEnd::story_planet_input(render::InputState& in, float dt_ms) {
    if (question_over_panel()) {
        campaign_.planets->clock_ms += double(dt_ms);
        campaign_.planets->launched = false;
        in.quit = false;
        in.key_tokens.clear();
        return;
    }
    if (campaign_.planets) campaign_.planets->open = false;
    if (campaign_.planets && campaign_.planets->window_open && (!campaign_.mission_match || !campaign_.mission_match->script().planet_panel_shown())) {
        campaign_.planets->window_open = false;
        campaign_.planets->window.close();
        campaign_.planets->pictures.clear();
    }
    if (!campaign_.story_match || !campaign_.mission_match || !skirmish_ || router_.top() != ScreenId::InGame || planet_screen_old()) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const campaign::MissionScript::PlanetPanel& panel = script.planet_panel();
    const campaign::StoryPanel store = script.planet_panel_shown() ? campaign::StoryPanel::Count : script.story_panel_shown();
    const campaign::StoryPanel showing = script.planet_panel_shown() ? campaign::StoryPanel::Missions : store;
    if (showing == campaign::StoryPanel::Count) {
        if (campaign_.planets && campaign_.planets->signature) campaign_.planets->pictures.clear();
        if (campaign_.planets) campaign_.planets->signature = 0;
        if (campaign_.planets) campaign_.planets->launched = false;
        return;
    }
    if (!campaign_.planets) {
        campaign_.planets = std::make_shared<PlanetScreen>();
        PlanetScreen* own = campaign_.planets.get();
        if (!story_pictures_old())
            own->view.set_pictures([this, own](StoryPicture kind, const std::string& name, int w, int h, double) -> ui::PaintImage {
                if (kind == StoryPicture::Film) return {};
                if (kind == StoryPicture::Model) return planet_window_picture(*own, name, int(PlanetPicture::Planet), w, h);
                if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
                return retail_->ready() ? retail_->image(name) : ui::PaintImage{};
            });
    }
    PlanetScreen& s = *campaign_.planets;
    if (!escape_hold_old()) {
        if (escape_quiet_ms_ >= kEscapeGapMs) s.talk_escape = false;
        if (in.quit && script.talking()) {
            skirmish_->mission_input({MissionInputKind::TransmissionSkip});
            s.talk_escape = true;
            in.quit = false;
        } else if (s.talk_escape || (s.launched && !s.window.menu_open())) {
            in.quit = false;
        }
    }
    if (store == campaign::StoryPanel::Count && planet_window_input(s, panel, in, dt_ms)) return;
    if (store == campaign::StoryPanel::Count) {
        std::size_t signature = panel.planets.size();
        for (const campaign::MissionScript::Planet& p : panel.planets) {
            signature = signature * 131 + std::size_t(p.id) * 8 + std::size_t(p.state);
            for (const auto& [k, v] : p.text) signature = signature * 131 + std::hash<std::string>{}(v);
        }
        if (s.signature != signature) {
            s.signature = signature;
            s.fill(panel);
        }
    } else {
        s.mirror(script, store);
    }
    s.open = true;
    s.clock_ms += double(dt_ms);
    s.view.resize(int(in.view_w), int(in.view_h), float(in.view_h) / 800.0f);
    StoryViewInput v;
    v.x = in.mouse_x;
    v.y = in.mouse_y;
    v.down = in.left_down;
    v.wheel = in.wheel;
    v.escape = in.quit;
    v.clock_ms = s.clock_ms;
    for (const std::string& t : in.key_tokens) {
        v.up = v.up || t == "Up";
        v.below = v.below || t == "Down";
        v.enter = v.enter || t == "Enter";
    }
    s.view.update(s.model, 0, showing, v);
    for (const campaign::StoryInput& out : s.view.take_inputs(++s.tick)) {
        if (store != campaign::StoryPanel::Count) {
            const int code = int(store) | int(out.action) << 4 | std::max(0, out.value) << 8;
            skirmish_->mission_input({MissionInputKind::StoryPanel, std::uint32_t(out.entry), code});
        } else if (out.action == campaign::StoryAction::Select) s.model.submit(out);
        else if (out.action == campaign::StoryAction::Close && panel.back_enabled)
            skirmish_->mission_input({MissionInputKind::PlanetCancel});
        else if (out.action == campaign::StoryAction::Launch && s.planet_of.count(out.entry))
            s.launched = skirmish_->mission_input({MissionInputKind::PlanetLaunch, std::uint32_t(s.planet_of.at(out.entry)), campaign_.camp_difficulty});
    }
    s.model.step(s.tick);
    in.left_down = in.left_pressed = in.left_released = false;
    in.right_down = in.right_pressed = in.right_released = false;
    in.wheel = 0.0f;
    in.quit = false;
    in.mouse_x = float(in.view_w) * 0.5f;
    in.mouse_y = float(in.view_h) * 0.5f;
}

bool FrontEnd::planet_window_input(PlanetScreen& s, const campaign::MissionScript::PlanetPanel& panel, render::InputState& in, float dt_ms) {
    if (PlanetWindow::old()) return false;
    if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
    if (!retail_->ready() || !in.view_w || !in.view_h) return false;
    if (!s.window_open) {
        s.window_open = true;
        s.window.set_difficulty(std::clamp(campaign_.camp_difficulty, 1, 4));
        skirmish_->mission_input({MissionInputKind::PlanetReady});
    }
    s.clock_ms += double(dt_ms);
    PlanetWindowInput v;
    v.x = in.mouse_x;
    v.y = in.mouse_y;
    v.down = in.left_down;
    v.escape = in.quit;
    v.keys = in.key_tokens;
    v.enter = std::find(in.key_tokens.begin(), in.key_tokens.end(), "Enter") != in.key_tokens.end();
    v.clock_ms = s.clock_ms;
    const RetailGlue::SkinScope skin(*retail_, "Terr");
    const PlanetWindowAct act = s.window.step(*retail_, panel, in.view_w, in.view_h, v);
    campaign_.camp_difficulty = s.window.difficulty();
    if (act.kind != PlanetWindowAct::Kind::None) s.launched = false;
    switch (act.kind) {
        case PlanetWindowAct::Kind::Select: skirmish_->mission_input({MissionInputKind::PlanetSelect, std::uint32_t(act.planet)}); break;
        case PlanetWindowAct::Kind::Contact: skirmish_->mission_input({MissionInputKind::PlanetContact}); break;
        case PlanetWindowAct::Kind::Close: skirmish_->mission_input({MissionInputKind::PlanetCancel}); break;
        case PlanetWindowAct::Kind::Launch:
            s.launched = skirmish_->mission_input({MissionInputKind::PlanetLaunch, std::uint32_t(act.planet), s.window.difficulty()});
            break;
        default: break;
    }
    in.left_down = in.left_pressed = in.left_released = false;
    in.right_down = in.right_pressed = in.right_released = false;
    in.wheel = 0.0f;
    in.quit = false;
    in.mouse_x = float(in.view_w) * 0.5f;
    in.mouse_y = float(in.view_h) * 0.5f;
    return true;
}

ui::PaintImage FrontEnd::planet_window_picture(PlanetScreen& s, const std::string& link, int kind, int w, int h) {
    if (w <= 0 || h <= 0) return {};
    PlanetScreen::Picture& pic = s.pictures[std::to_string(kind) + "|" + link];
    const auto shown = [&pic]() -> ui::PaintImage {
        if (pic.rgba.size() != std::size_t(pic.w) * pic.h * 4 || pic.rgba.empty()) return {};
        return {pic.w, pic.h, &pic.rgba};
    };
    constexpr double kStepMs = 1000.0 / 20.0;
    const bool sized = pic.w == std::uint32_t(w) && pic.h == std::uint32_t(h);
    if (sized && s.clock_ms - pic.at_ms < kStepMs) return shown();
    pic.at_ms = s.clock_ms;
    std::vector<std::uint8_t> img;
    const PlanetPicture what = PlanetPicture(kind);
    try {
        if (what == PlanetPicture::Contact) {
            MissionCaption speaker;
            for (const MissionCaption& c : campaign_.mission_match->text().captions)
                if (c.has_portrait()) speaker = c;
            if (!speaker.has_portrait()) speaker.model = link;
            img = std::move(skirmish_->mission_portrait_image(speaker, w, h).rgba);
        } else if (what == PlanetPicture::Unit) {
            img = planet_window_unit(link, w, h, float(s.clock_ms));
        } else if (backdrop_.renderer) {
            if (const MeleeModels::Portrait* p = models_.camera_model(store_, link, link)) {
                const float keep = portrait_time_ms();
                portrait_time_ms() = std::max(1.0f, float(s.clock_ms) * p->anim_speed);
                const float fovy = 2.0f * std::atan(std::tan(p->fov_rad * 0.5f) * float(h) / float(w));
                img = backdrop_.renderer(store_, p->model, fovy, p->cam_bone, p->znear, p->zfar, std::uint32_t(w), std::uint32_t(h),
                                         p->light.found ? &p->light : nullptr);
                portrait_time_ms() = keep;
            }
        }
    } catch (const std::exception&) {
        img.clear();
    }
    if (img.size() == std::size_t(w) * std::size_t(h) * 4) {
        pic.rgba = std::move(img);
        pic.w = std::uint32_t(w);
        pic.h = std::uint32_t(h);
    }
    return shown();
}

std::vector<std::uint8_t> FrontEnd::planet_window_unit(const std::string& unit, int w, int h, float time_ms) {
    if (!backdrop_.scene_renderer) return {};
    if (!models_.model_for(unit)) models_.ensure_all(store_, {unit}, MeleeModels::memory_limit());
    const formats::Model* model = models_.model_for(unit);
    if (!model) return {};
    constexpr float kPitch = 0.6f, kTurn = 0.35f, kViewHeight = 2.2f, kFov = 0.4854f;
    CutsceneActorPose pose;
    pose.model = model;
    pose.time_ms = time_ms;
    pose.team = team_colour_for(&cat_, 1, false);
    const float mid = 0.45f, far = 0.5f * kViewHeight / std::tan(kFov * 0.5f);
    render::Camera cam;
    cam.fovy = kFov;
    cam.center = {0.0f, 0.0f, mid};
    cam.eye = {far * std::cos(kPitch) * std::sin(kTurn), -far * std::cos(kPitch) * std::cos(kTurn), mid + far * std::sin(kPitch)};
    cam.up = {0.0f, 0.0f, 1.0f};
    cam.znear = 0.1f;
    cam.zfar = 100.0f;
    cam.transparent_clear = true;
    data::EnvLight light = data::resolve_environment_light(cat_, "default");
    light.params["ExposureAsAuthored"] = 1.0;
    return backdrop_.scene_renderer(store_, {pose}, cam, std::uint32_t(w), std::uint32_t(h), &light);
}

bool FrontEnd::planet_window_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    PlanetScreen& s = *campaign_.planets;
    if (!campaign_.mission_match || !skirmish_ || !retail_) return false;
    const RetailGlue::SkinScope skin(*retail_, "Terr");
    const PlanetPictures pictures = [&](PlanetPicture kind, const std::string& link, int w, int h) { return planet_window_picture(s, link, int(kind), w, h); };
    if (!s.window.paint(*retail_, campaign_.mission_match->script().planet_panel(), pictures, out, view_w, view_h)) return false;
    for (const MissionCaption& c : campaign_.mission_match->text().captions)
        if (!c.text.empty() && !s.window.menu_open()) s.window.subtitle(*retail_, strip_text_markup(c.speaker), strip_text_markup(c.text), out, view_w, view_h);
    return true;
}

void FrontEnd::story_planet_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (campaign_.planets && campaign_.planets->window_open && view_w && view_h && planet_window_paint(view_w, view_h, out)) return;
    if (!campaign_.planets || !campaign_.planets->open || !view_w || !view_h) return;
    PlanetScreen& s = *campaign_.planets;
    s.view.paint(s.model, s.rgba);
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (s.rgba.size() != bytes) return;
    if (out.size() != bytes) out.assign(bytes, 0);
    for (std::size_t i = 0; i < bytes; i += 4) {
        const int a = s.rgba[i + 3];
        if (!a) continue;
        const int under = out[i + 3] * (255 - a) / 255, all = a + under;
        for (std::size_t c = 0; c < 3; ++c) out[i + c] = std::uint8_t((s.rgba[i + c] * a + out[i + c] * under) / all);
        out[i + 3] = std::uint8_t(all);
    }
}

std::string FrontEnd::story_next_path() const {
    if (campaign_.last_transition.next_map.empty()) return {};
    return next_mission_path(load_.match_map_path, campaign_.last_transition.next_map);
}

bool FrontEnd::story_go(const std::string& path, const char* via) {
    if (!mission_map_present(path) || !router_.edge_for(via)) return false;
    const bool script_page = path == story_next_path() && !campaign_.last_loading.empty() && !campaign::native_switch("OMC_LOADING_LAYOUT_OLD");
    read_campaign_flows();
    campaign_.camp_pick.clear();
    const std::string want = folded(path);
    for (std::size_t i = 0; i < campaign_.camp_flows.size(); ++i)
        for (const campaign::MissionInfo& m : campaign_.camp_flows[i].missions)
            if (campaign_.camp_pick.empty() && folded(m.map_path) == want) {
                campaign_.camp_sel = int(i);
                campaign_.camp_pick = m.id;
            }
    campaign_.mission_map_path = path;
    campaign_.camp_active = true;
    campaign_.room_page.reset();
    if (is_story_map(store_, path) && !campaign::native_switch("OMC_ROOM_LOADING_OLD")) campaign_.room_page = room_loading_page(store_, path);
    if (script_page) {
        campaign::MissionInfo page = campaign_.room_page ? *campaign_.room_page : campaign_.picked() ? *campaign_.picked() : campaign::MissionInfo{};
        page.map_path = path;
        campaign_.room_page = next_loading_page(std::move(page), campaign_.last_transition, campaign_.last_loading);
    }
    campaign_.restarting = false;
    load_.api_map_bytes.clear();
    recordings_.replay_pending = false;
    load_.match_seed = new_match_seed();
    load_.match_error.clear();
    host_.last_outcome = MatchResult::Outcome::Ongoing;
    lobby_.setup_screen = ScreenId::Campaign;
    load_.restart();
    if (!shell::mission_archive_old() && is_story_map(store_, path)) save_campaign_room(path);
    return router_.follow(via);
}

void FrontEnd::leave_victory(bool again) {
    if (!campaign_.mission_match || !campaign_.camp_active || host_.last_outcome != MatchResult::Outcome::Victory) return;
    campaign::MissionScript& script = campaign_.mission_match->script();
    if (!script.leave_victory_panel(again, campaign_.camp_difficulty)) return;
    campaign_.last_transition = script.transition();
    campaign_.keep_script_pages(script);
    if (script.next_difficulty() > 0) campaign_.camp_difficulty = script.next_difficulty();
}

bool FrontEnd::story_continue() {
    if (story_client_old() || !campaign_.camp_active || host_.last_outcome != MatchResult::Outcome::Victory) return false;
    const std::string path = story_next_path();
    return !path.empty() && is_story_map(store_, path) && story_go(path, "Continue to story");
}

void FrontEnd::story_begin() {
    campaign_.story_match = !story_client_old() && campaign_.mission_match && is_story_map(store_, load_.match_map_path);
    if (campaign_.story_match) campaign_.camp_active = true;
}

void FrontEnd::story_finish() {
    host_.last_outcome = skirmish_->outcome();
    campaign_.last_transition = campaign_.mission_match->script().transition();
    campaign_.keep_script_pages(campaign_.mission_match->script());
    const int difficulty = campaign_.mission_match->script().next_difficulty();
    const std::string path = story_next_path();
    if (!path.empty()) campaign_.story_match = false;
    release_match();
    leave_mission();
    if (difficulty > 0) campaign_.camp_difficulty = difficulty;
    if (path.empty() || !story_go(path, "story map leads on")) router_.follow("story map closed");
}

void FrontEnd::story_view_camera(render::Camera& cam) {
    if (!skirmish_ || !skirmish_->story_view()) return;
    const std::uint32_t id = skirmish_->story_model_unit();
    const auto& poses = skirmish_->pick_poses();
    if (id < poses.size() && id < skirmish_->world().units().size() && poses[id].model) {
        const MeleeModels::Portrait* p = models_.camera_model(store_, skirmish_->world().units()[id].catalog_id, std::string(), skirmish_->story_model_name());
        if (p && p->cam_bone >= 0) {
            const std::vector<render::Mat4> bones =
                render::pose_world(p->model, poses[id].seq >= 0 ? std::uint32_t(poses[id].seq) : 0u, poses[id].time_ms);
            if (std::size_t(p->cam_bone) < bones.size()) {
                const render::Mat4 m = poses[id].world * bones[std::size_t(p->cam_bone)];
                render::Camera c = cam;
                c.eye = {m.m[12], m.m[13], m.m[14]};
                c.center = {c.eye.x - m.m[8], c.eye.y - m.m[9], c.eye.z - m.m[10]};
                const float ul = std::sqrt(m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6]);
                if (ul > 1e-6f) c.up = {m.m[4] / ul, m.m[5] / ul, m.m[6] / ul};
                if (const float f = MeleeModels::story_fovy(*p, poses[id].seq >= 0 ? std::uint32_t(poses[id].seq) : 0u, poses[id].time_ms); f > 0.01f) c.fovy = f;
                if (p->znear > 0.0f) c.znear = p->znear;
                if (p->zfar > c.znear) c.zfar = p->zfar;
                skirmish_->set_story_model_camera(c);
            }
        }
    }
    if (const render::Camera* c = skirmish_->story_model_camera()) cam = *c;
}

void FrontEnd::story_light() {
    if (!campaign_.mission_match || !skirmish_) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    RoomLight& light = campaign_.room_light;
    if (!light.follows(campaign_.mission_match)) light.begin(campaign_.mission_match, load_.current_env);
    const std::string& id = script.story_lighting();
    if (skirmish_->story_view() && !id.empty() && id != light.base().light_id) {
        data::EnvLight env = data::resolve_environment_light(cat_, id);
        if (env.found && env.light_id == id) {
            env.params["EngineZOffset"] = load_.current_env.param("EngineZOffset", 0.0);
            light.set_light(std::move(env));
        }
    }
    light.show(cat_, script.hub_view().fog, script.room_state(), skirmish_->mission_hooks().room_now(), load_.current_env);
}

void FrontEnd::story_leave() {
    if (campaign_.story_match && campaign_.mission_match) campaign_.mission_match->script().leave_story();
    campaign_.story_match = false;
}

void FrontEnd::story_camera(bool stays, render::Camera& cam) {
    const std::optional<render::Camera> before = campaign_.story_cam;
    campaign_.story_cam.reset();
    if (!stays || !skirmish_) return;
    story_view_camera(cam);
    if (!campaign_.mission_match) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const campaign::RoomState& room = script.room_state();
    const std::int32_t player = script.script_player(std::max(0, skirmish_->human_player()));
    const double tick = skirmish_->mission_hooks().room_now();
    if (skirmish_->story_view()) {
        const auto request = room.cameras.find(player);
        campaign_.room_blend.show(request == room.cameras.end() ? nullptr : &request->second, tick, before, cam);
    }
    campaign_.story_cam = cam;
    if (campaign::native_switch("OMC_CAMERA_SHAKE_OLD")) return;
    const auto& shakes = script.hub_view().shakes;
    if (const auto shake = shakes.find(player); shake != shakes.end()) shake_camera(shake->second, tick, *campaign_.story_cam);
    cam = *campaign_.story_cam;
}

void FrontEnd::story_paint(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    story_dialog_paint(view_w, view_h, out);
    story_overlay_paint(view_w, view_h, out);
    story_planet_paint(view_w, view_h, out);
    if (question_over_panel()) story_dialog_paint(view_w, view_h, out);
}

void FrontEnd::record_mission_win() {
    if (campaign_.camp_active && campaign_.mission_match)
        for (const std::string& id : shell::mission_award_old() ? campaign_.mission_match->script().victory_panel().achievements
                                                                : campaign_.mission_match->script().victory_panel().awarded)
            settings_.earn_achievement(id, static_cast<long long>(wall_time()));
    if (!campaign_.camp_active || host_.last_outcome != MatchResult::Outcome::Victory || campaign_.camp_pick.empty()) return;
    if (shell::mission_archive_old()) return;
    add_campaign_record(campaign_.camp_pick, campaign_.camp_difficulty, int(skirmish_->world().tick() / sim::World::kTicksPerSecond));
}

namespace shell {

std::string ShellCtx::campaign_room() {
    const std::string room = load_campaign_room();
    const std::vector<campaign::CampaignFlow>& flows = campaign_flows();
    if (room.empty() || fe.campaign_.camp_sel < 0 || std::size_t(fe.campaign_.camp_sel) >= flows.size()) return {};
    const auto folder = [](std::string s) {
        for (char& c : s) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
        return s.substr(0, s.rfind('/') + 1);
    };
    for (const campaign::MissionInfo& m : flows[std::size_t(fe.campaign_.camp_sel)].missions)
        if (!m.map_path.empty() && folder(m.map_path) == folder(room)) return fe.mission_map_present(room) ? room : std::string();
    return {};
}

bool ShellCtx::begin_campaign(int difficulty) {
    const std::vector<campaign::CampaignFlow>& flows = campaign_flows();
    if (fe.campaign_.camp_sel < 0 || std::size_t(fe.campaign_.camp_sel) >= flows.size()) return false;
    const campaign::CampaignFlow flow = flows[std::size_t(fe.campaign_.camp_sel)];
    std::string room;
    for (const campaign::MissionInfo& m : flow.missions) {
        if (m.mission || m.map_path.empty() || !is_story_map(fe.store_, m.map_path) || !fe.mission_map_present(m.map_path)) continue;
        if (room.empty() || m.map_path < room) room = m.map_path;
    }
    if (room.empty()) return false;
    for (const campaign::MissionInfo& m : flow.missions) fe.campaign_.camp_done.erase(m.id);
    save_campaign_progress(fe.campaign_.camp_done);
    set_campaign_banks_aside();
    if (fe.campaign_.camp_shown.erase(flow.name)) save_campaign_shown(fe.campaign_.camp_shown);
    set_campaign_difficulty(difficulty);
    return fe.story_go(room, "Continue to story");
}

bool ShellCtx::continue_to_room() {
    const std::string room = campaign_room();
    return !room.empty() && fe.story_go(room, "Continue to story");
}

}

}
