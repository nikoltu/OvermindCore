#include "omc/app/glue_backdrop.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>

#include "omc/render/clip_clock.hpp"
#include "omc/render/console_panel.hpp"
#include "omc/app/melee_models.hpp"
#include "omc/casc/storage.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/render/menu_layers.hpp"
#include "omc/render/scene_kept.hpp"
#include "omc/core/xml.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/mat4.hpp"

namespace omc::app {

namespace {

constexpr float kVersusSampleMs = 6000.0f;

const char* const kCutsceneRoots[] = {
    "mods/liberty.sc2mod/base.sc2data/",
    "mods/swarm.sc2mod/base.sc2data/",
    "mods/void.sc2mod/base.sc2data/",
    "mods/core.sc2mod/base.sc2data/",
};

void floats(const core::XmlNode& n, const char* key, float* out) {
    if (const std::string* v = n.attr(key)) std::sscanf(v->c_str(), "%f,%f,%f", &out[0], &out[1], &out[2]);
}

float num(const core::XmlNode& n, const char* key, float fallback) {
    const std::string* v = n.attr(key);
    return v ? float(std::atof(v->c_str())) : fallback;
}

bool lifetime_old() {
    static const bool old = std::getenv("OMC_CUTSCENE_LIFETIME_OLD") != nullptr;
    return old;
}

bool camera_time_old() {
    static const bool old = std::getenv("OMC_CAMERA_CURVE_TIME_OLD") != nullptr;
    return old;
}

void object_window(const core::XmlNode& o, float& start, float& end) {
    start = float(std::atof(o.attr_or("start", "0").c_str()));
    if (const std::string* d = o.attr("duration")) end = start + float(std::atof(d->c_str()));
}

bool filters_old() {
    static const bool old = std::getenv("OMC_CUTSCENE_FILTERS_OLD") != nullptr;
    return old;
}

std::string lower(std::string v) {
    for (char& ch : v) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return v;
}

bool filter_passes(const std::string& f, const std::string& active) {
    if (filters_old()) return f == (active.empty() ? std::string("FilterArtanisOne") : active);
    static const bool kAndOld = std::getenv("OMC_CUTSCENE_FILTER_AND_OLD") != nullptr;
    if (!kAndOld)
        if (const std::size_t sep = lower(f).find(" and "); sep != std::string::npos)
            return filter_passes(f.substr(0, sep), active) && filter_passes(f.substr(sep + 5), active);
    const std::string want = lower(f);
    if (active.empty()) return want == "filterartanisone";
    std::size_t at = 0;
    while (at <= active.size()) {
        const std::size_t comma = std::min(active.find(',', at), active.size());
        if (lower(active.substr(at, comma - at)) == want) return true;
        at = comma + 1;
    }
    return false;
}

bool actor_hidden(const core::XmlNode& n, const std::string& active) {
    static const bool hub_old = std::getenv("OMC_CAMPAIGN_HUB_OLD") != nullptr;
    if (hub_old) return false;
    if (!active.empty()) {
        if (const std::string* g = n.attr("guide"))
            if (*g == "1") return true;
        if (const std::string* e = n.attr("enabled"))
            if (*e == "0") return true;
        if (const std::string* m = n.attr("modelLink"))
            if (m->size() > 6 && m->compare(m->size() - 6, 6, "_BG_03") == 0) return true;
    }
    if (const std::string* v = n.attr("visible"))
        if (*v == "0") return true;
    if (const std::string* o = n.attr("opacity"))
        if (std::atof(o->c_str()) <= 0.0f) return true;
    if (const std::string* f = n.attr("filter"))
        if (!filter_passes(*f, active)) return true;
    return false;
}

void walk(const core::XmlNode& n, GlueCutscene& c, std::map<std::string, GlueCutscene::TargetCamera>& cams, const std::string& active, bool in_actor) {
    if (n.name == "CCutsceneNodeFolder" && !active.empty())
        if (const std::string* f = n.attr("filter"))
            if (!filter_passes(*f, active)) return;
    if (!filters_old() && n.name == "CCutsceneNodeFolder")
        if (const std::string* e = n.attr("enabled"))
            if (*e == "0") return;
    if (!filters_old() && !active.empty() && n.name != "CCutsceneNodeActor" && n.name != "CCutsceneNodeFolder")
        if (const std::string* f = n.attr("filter"))
            if (!filter_passes(*f, active)) return;
    if (n.name == "CCutsceneNodeActor" && !(in_actor && !active.empty()) && !actor_hidden(n, active))
        if (const std::string* m = n.attr("modelLink")) {
            if (c.model.empty()) c.model = *m;
            GlueCutscene::Actor a;
            a.model = *m;
            static const bool yaw_old = std::getenv("OMC_CUTSCENE_YAW_OLD") != nullptr;
            if (!yaw_old) a.rot_deg[2] = -90.0f;
            floats(n, "position", a.pos);
            floats(n, "rotation", a.rot_deg);
            floats(n, "scale", a.scale);
            a.tint[0] = num(n, "tintColorRed", 1.0f);
            a.tint[1] = num(n, "tintColorGreen", 1.0f);
            a.tint[2] = num(n, "tintColorBlue", 1.0f);
            static const bool opacity_old = std::getenv("OMC_CUTSCENE_OPACITY_OLD") != nullptr;
            if (!opacity_old) a.opacity = std::min(1.0f, std::max(0.0f, num(n, "opacity", 1.0f)));
            if (!lifetime_old())
                for (const core::XmlNode& o : n.children)
                    if (o.name == "CCutsceneElementObject") {
                        object_window(o, a.life_start_ms, a.life_end_ms);
                        break;
                    }
            if (!active.empty() || !GlueBackdrop::timeline_old()) {
                static const bool anim_filter_old = std::getenv("OMC_CUTSCENE_ANIM_FILTER_OLD") != nullptr;
                const std::function<void(const core::XmlNode&)> grab = [&](const core::XmlNode& x) {
                    if (!anim_filter_old && x.name == "CCutsceneNodeAnimLayer") {
                        if (const std::string* e = x.attr("enabled"))
                            if (*e == "0") return;
                        if (const std::string* f = x.attr("filter"))
                            if (!filter_passes(*f, active)) return;
                    }
                    if (x.name == "CCutsceneElementAnim")
                        if (const std::string* an = x.attr("anim")) {
                            GlueCutscene::Actor::AnimElem e;
                            e.name = *an;
                            e.start_ms = num(x, "start", 0.0f);
                            e.duration_ms = num(x, "duration", 0.0f);
                            e.time_scale = num(x, "timeScale", 1.0f);
                            e.priority = int(num(x, "priority", 0.0f));
                            e.weight = num(x, "weight", 1.0f);
                            e.blend_out_ms = num(x, "blendOutTime", 0.0f);
                            e.looping = num(x, "looping", 0.0f) != 0.0f;
                            a.anim_elems.push_back(e);
                        }
                    for (const core::XmlNode& y : x.children) grab(y);
                };
                grab(n);
            }
            c.actors.push_back(a);
        }
    static const bool lights_old = std::getenv("OMC_CUTSCENE_LIGHTS_OLD") != nullptr;
    const std::string* light_filter = n.attr("filter");
    if (n.name == "CCutsceneNodeLight" && (!active.empty() || (!lights_old && (!light_filter || filter_passes(*light_filter, active)))) &&
        num(n, "enabled", 1.0f) != 0.0f) {
        GlueCutscene::Light l;
        floats(n, "position", l.pos);
        floats(n, "rotation", l.rot_deg);
        l.spot = num(n, "type", 0.0f) == 2.0f;
        l.color[0] = num(n, "colorR", 1.0f);
        l.color[1] = num(n, "colorG", 1.0f);
        l.color[2] = num(n, "colorB", 1.0f);
        l.multiplier = num(n, "colorMultiplier", 1.0f);
        l.spec_color[0] = num(n, "specularColorR", 1.0f);
        l.spec_color[1] = num(n, "specularColorG", 1.0f);
        l.spec_color[2] = num(n, "specularColorB", 1.0f);
        l.spec_multiplier = num(n, "specularColorMultiplier", 1.0f);
        l.specular = num(n, "specular", 1.0f) != 0.0f;
        l.att_start = num(n, "attenuationStart", 0.0f);
        l.att_end = num(n, "range", 0.0f);
        l.hotspot = num(n, "hotspot", 0.0f);
        l.falloff = num(n, "falloff", 0.0f);
        if (!lifetime_old())
            for (const core::XmlNode& o : n.children)
                if (o.name == "CCutsceneElementObject") {
                    object_window(o, l.life_start_ms, l.life_end_ms);
                    break;
                }
        c.lights.push_back(l);
    }
    if (n.name == "CCutsceneNodeTargetCamera")
        if (const std::string* g = n.attr("guid")) {
            GlueCutscene::TargetCamera t;
            t.found = true;
            t.eye[0] = num(n, "eyePositionX", 0.0f);
            t.eye[1] = num(n, "eyePositionY", 0.0f);
            t.eye[2] = num(n, "eyePositionZ", 0.0f);
            t.target[0] = num(n, "targetPositionX", 0.0f);
            t.target[1] = num(n, "targetPositionY", 0.0f);
            t.target[2] = num(n, "targetPositionZ", 0.0f);
            t.fov_deg = num(n, "fov", 0.0f);
            t.znear = num(n, "nearClip", 0.1f);
            t.zfar = num(n, "farClip", 1000.0f);
            t.roll_deg = num(n, "roll", 0.0f);
            t.vertical_fov = num(n, "verticalFOV", 0.0f) != 0.0f;
            static const bool curves_old = std::getenv("OMC_CAMERA_CURVES_OLD") != nullptr;
            if (!curves_old)
                for (const core::XmlNode& pv : n.children) {
                    const std::string* prop = pv.attr("propertyName");
                    if (pv.name != "CCutsceneNodePropertyValue" || !prop || num(pv, "enabled", 1.0f) == 0.0f) continue;
                    float* field = *prop == "eyePositionX"      ? &t.eye[0]
                                   : *prop == "eyePositionY"    ? &t.eye[1]
                                   : *prop == "eyePositionZ"    ? &t.eye[2]
                                   : *prop == "targetPositionX" ? &t.target[0]
                                   : *prop == "targetPositionY" ? &t.target[1]
                                   : *prop == "targetPositionZ" ? &t.target[2]
                                   : *prop == "fov"             ? &t.fov_deg
                                                                : nullptr;
                    if (!field) continue;
                    float last = -1.0f;
                    for (const core::XmlNode& k : pv.children)
                        if (k.name == "CCutsceneElementPropertyCurve" && k.attr("value")) {
                            const float kt = num(k, "time", num(k, "start", 0.0f));
                            GlueCutscene::TargetCamera::Key key;
                            key.field = field == &t.fov_deg ? 6 : field >= &t.target[0] && field <= &t.target[2] ? 3 + int(field - &t.target[0]) : int(field - &t.eye[0]);
                            key.t_ms = kt;
                            key.value = num(k, "value", *field);
                            t.keys.push_back(key);
                            if (kt >= last) {
                                last = kt;
                                *field = num(k, "value", *field);
                            }
                        }
                }
            cams[*g] = t;
        }
    if (n.name == "CCutsceneElementActiveCamera" && c.camera_guid.empty())
        if (const std::string* g = n.attr("objectGuid")) c.camera_guid = *g;
    if (n.name == "CCutsceneElementActiveLight" && c.light.empty())
        if (const std::string* l = n.attr("lightID")) c.light = *l;
    if (n.name == "CCutsceneElementActiveCamera" && c.camera_index < 0)
        if (const std::string* i = n.attr("cameraIndex")) c.camera_index = std::atoi(i->c_str());
    if (n.name == "CCutsceneElementAnim")
        if (const std::string* a = n.attr("anim")) c.anims.push_back(*a);
    if (n.name == "CCutsceneElementBookmark")
        if (const std::string* b = n.attr("bookmarkName")) {
            GlueCutscene::Bookmark bm;
            bm.name = *b;
            bm.start_ms = num(n, "start", 0.0f);
            if (const std::string* j = n.attr("jumpToBookmarkWhenHit")) bm.jump = *j;
            c.bookmarks.push_back(bm);
        }
    for (const core::XmlNode& ch : n.children) walk(ch, c, cams, active, in_actor || n.name == "CCutsceneNodeActor");
}

}

GlueCutscene read_glue_cutscene(casc::Storage& store, const std::string& cutscene_with_filter) {
    GlueCutscene c;
    std::string cutscene_path = cutscene_with_filter, active;
    if (const std::size_t hash = cutscene_path.find('#'); hash != std::string::npos) {
        active = cutscene_path.substr(hash + 1);
        cutscene_path.resize(hash);
    }
    for (const char* root : kCutsceneRoots) {
        const std::string full = std::string(root) + cutscene_path;
        if (!store.resolve_name_ci(full)) continue;
        try {
            const core::XmlNode doc = core::xml_parse(store.read_by_name(full));
            c.path = full;
            std::map<std::string, GlueCutscene::TargetCamera> cams;
            walk(doc, c, cams, active, false);
            if (auto it = cams.find(c.camera_guid); it != cams.end()) c.camera = it->second;
            static const bool birth_old = std::getenv("OMC_CUTSCENE_BIRTH_OLD") != nullptr;
            static const bool opening_old = std::getenv("OMC_SCENE_OPENING_OLD") != nullptr;
            for (const GlueCutscene::Bookmark& e : c.bookmarks)
                if (!birth_old && (e.name == "CharacterBirthStart" || (!opening_old && e.name == "BirthStart"))) c.birth_ms = e.start_ms;
            for (const GlueCutscene::Bookmark& e : c.bookmarks) {
                if (e.jump.empty() || GlueBackdrop::timeline_old()) continue;
                for (const GlueCutscene::Bookmark& t : c.bookmarks)
                    if (t.name == e.jump && t.start_ms < e.start_ms && (c.loop_end_ms < 0.0f || e.start_ms < c.loop_end_ms)) {
                        c.loop_start_ms = t.start_ms;
                        c.loop_end_ms = e.start_ms;
                    }
            }
            c.ok = !c.model.empty();
        } catch (const std::exception&) {
            c = GlueCutscene{};
        }
        if (c.ok) break;
    }
    return c;
}

float cutscene_timeline_ms(const GlueCutscene& c, double since_open_ms, CutsceneRewind* rewind) {
    const float loop_len = c.loop_end_ms - c.loop_start_ms;
    if (c.birth_ms < 0.0f) {
        if (loop_len <= 0.0f) return float(since_open_ms);
        const double since = std::max(since_open_ms, 0.0), in = render::clip_clock(since, double(loop_len)).at_ms;
        if (rewind) *rewind = {c.loop_start_ms, c.loop_end_ms, since - in};
        return c.loop_start_ms + float(in);
    }
    float pos = c.birth_ms;
    double left = std::max(since_open_ms, 0.0);
    for (int guard = 0; guard < 16; ++guard) {
        const GlueCutscene::Bookmark* hit = nullptr;
        for (const GlueCutscene::Bookmark& e : c.bookmarks)
            if (!e.jump.empty() && e.start_ms > pos && (!hit || e.start_ms < hit->start_ms)) hit = &e;
        if (!hit || pos + left < hit->start_ms) return pos + float(left);
        const GlueCutscene::Bookmark* to = nullptr;
        for (const GlueCutscene::Bookmark& t : c.bookmarks)
            if (t.name == hit->jump) to = &t;
        if (!to) return pos + float(left);
        left -= double(hit->start_ms - pos);
        if (to->start_ms < hit->start_ms) {
            const double len = double(hit->start_ms - to->start_ms);
            const double in = render::clip_clock(left, len).at_ms;
            if (rewind) *rewind = {to->start_ms, hit->start_ms, len + left - in};
            return to->start_ms + float(in);
        }
        pos = to->start_ms;
    }
    return pos;
}

GlueCutscene::TargetCamera cutscene_camera_at(const GlueCutscene::TargetCamera& t, float now) {
    GlueCutscene::TargetCamera out = t;
    if (camera_time_old() || t.keys.empty()) return out;
    float* const fields[7] = {&out.eye[0], &out.eye[1], &out.eye[2], &out.target[0], &out.target[1], &out.target[2], &out.fov_deg};
    for (int f = 0; f < 7; ++f) {
        const GlueCutscene::TargetCamera::Key* before = nullptr;
        const GlueCutscene::TargetCamera::Key* after = nullptr;
        for (const GlueCutscene::TargetCamera::Key& k : t.keys) {
            if (k.field != f) continue;
            if (k.t_ms <= now && (!before || k.t_ms >= before->t_ms)) before = &k;
            if (k.t_ms > now && (!after || k.t_ms < after->t_ms)) after = &k;
        }
        if (before && after) {
            const float u = (now - before->t_ms) / std::max(after->t_ms - before->t_ms, 1e-3f);
            *fields[f] = before->value + (after->value - before->value) * u;
        } else if (before)
            *fields[f] = before->value;
        else if (after)
            *fields[f] = after->value;
    }
    return out;
}

bool cutscene_alive(float life_start_ms, float life_end_ms, float now) {
    if (lifetime_old()) return true;
    return now >= life_start_ms && (life_end_ms < 0.0f || now < life_end_ms);
}

std::vector<CutsceneActorPose::Overlay> cutscene_anim_stack(const GlueCutscene::Actor& a, float now, const CutsceneRewind& rewind) {
    struct Live {
        const GlueCutscene::Actor::AnimElem* e;
        float weight;
        std::size_t order;
    };
    static const bool layers_old = std::getenv("OMC_CUTSCENE_LAYERS_OLD") != nullptr;
    if (layers_old) {
        const GlueCutscene::Actor::AnimElem* pick = nullptr;
        for (const GlueCutscene::Actor::AnimElem& e : a.anim_elems)
            if (now >= e.start_ms && now < e.start_ms + e.duration_ms && (!pick || e.priority > pick->priority)) pick = &e;
        if (!pick) return {};
        return {CutsceneActorPose::Overlay{pick->name, (now - pick->start_ms) * pick->time_scale, 1.0f}};
    }
    std::vector<Live> live;
    for (std::size_t i = 0; i < a.anim_elems.size(); ++i) {
        const GlueCutscene::Actor::AnimElem& e = a.anim_elems[i];
        const float end = e.start_ms + e.duration_ms;
        float w = 0.0f;
        if (now >= e.start_ms && now < end) w = e.weight;
        else if (now >= end && e.blend_out_ms > 0.0f && now < end + e.blend_out_ms) w = e.weight * (1.0f - (now - end) / e.blend_out_ms);
        if (w > 0.0f) live.push_back({&e, w, i});
    }
    std::stable_sort(live.begin(), live.end(), [](const Live& x, const Live& y) { return x.e->priority < y.e->priority; });
    std::vector<CutsceneActorPose::Overlay> out;
    for (std::size_t i = 0; i < live.size(); ++i) {
        const GlueCutscene::Actor::AnimElem& e = *live[i].e;
        CutsceneActorPose::Overlay o;
        o.anim = e.name;
        double local = std::min(now, e.start_ms + e.duration_ms) - e.start_ms;
        static const bool rewound_old = std::getenv("OMC_CUTSCENE_REWOUND_OLD") != nullptr;
        if (!rewound_old && e.looping && e.start_ms <= rewind.start_ms && e.start_ms + e.duration_ms >= rewind.end_ms) local += rewind.by_ms;
        o.time_ms = float(local * double(e.time_scale));
        o.weight = i == 0 ? 1.0f : live[i].weight;
        out.push_back(o);
    }
    return out;
}

std::string versus_backdrop_path(const std::string& race_name) {
    static const bool old = std::getenv("OMC_VERSUS_BACKDROP_OLD") != nullptr;
    return old ? std::string() : "Cutscenes/UI_Screens_Multiplayer_Background.SC2Cutscene#" + race_name + "|Cutscenes/UI_Screens_Multiplayer_ForeGround.SC2Cutscene#" + race_name;
}

std::string coop_backdrop_path(const std::string& commander, const std::string& mode) {
    if (commander.empty()) return {};
    const std::string bg = mode == "Mutator"         ? "Cutscenes/UI_Screens_AlliedCommander_Mutators_Background.SC2Cutscene"
                           : mode == "CustomMutator" ? "Cutscenes/UI_Screens_AlliedCommander_CustomMutators_Background.SC2Cutscene"
                                                     : "Cutscenes/UI_Screens_AlliedCommander_Background.SC2Cutscene";
    return bg + "|Cutscenes/UI_Screens_AlliedCommander_Foreground.SC2Cutscene#" + commander + "," + mode;
}

std::string campaign_backdrop_path(int view, int hover, int selected) {
    static const bool old = std::getenv("OMC_CAMPAIGN_BACKDROP_OLD") != nullptr;
    if (old || view < 0 || view > 1) return {};
    static const char* const kHover[4] = {"Liberty", "Swarm", "Void", "dlc"};
    static const char* const kSelect[4] = {"Liberty", "Swarm", "Void", "Nova,dlc"};
    std::string filters = "FilterArtanisOne,NovaNotPurchased";
    const std::string bg = "Cutscenes/UI_Screens_CampaignMode_Background.SC2Cutscene";
    if (view == 1) {
        if (selected < 0 || selected > 3) return bg;
        return bg + "|Cutscenes/UI_Screens_CampaignMode_Selected.SC2Cutscene#" + kSelect[selected] + "," + filters;
    }
    if (hover >= 0 && hover < 4) filters += std::string(",") + kHover[hover];
    return bg + "|Cutscenes/UI_Screens_CampaignMode_Foreground.SC2Cutscene#" + filters;
}

render::Mat4 cutscene_actor_world(const GlueCutscene::Actor& a) {
    const float k = 3.14159265358979f / 180.0f;
    const float cx = std::cos(a.rot_deg[0] * k), sx = std::sin(a.rot_deg[0] * k);
    const float cy = std::cos(a.rot_deg[1] * k), sy = std::sin(a.rot_deg[1] * k);
    render::Mat4 rx = render::Mat4::identity(), ry = render::Mat4::identity();
    rx.m[5] = cx;
    rx.m[6] = sx;
    rx.m[9] = -sx;
    rx.m[10] = cx;
    ry.m[0] = cy;
    ry.m[2] = -sy;
    ry.m[8] = sy;
    ry.m[10] = cy;
    return render::translation(a.pos[0], a.pos[1], a.pos[2]) * rx * ry * render::rotation_z(a.rot_deg[2] * k) * render::scaling(a.scale[0], a.scale[1], a.scale[2]);
}

render::Mat4 cutscene_model_world(const GlueCutscene::Actor& a) {
    static const bool old = std::getenv("OMC_CUTSCENE_YAW_OLD") != nullptr;
    const render::Mat4 w = cutscene_actor_world(a);
    return old ? w : w * render::rotation_z(1.5707963f);
}

float cutscene_fovy(const GlueCutscene::TargetCamera& t, float aspect) {
    const float f = (t.fov_deg > 1.0f ? t.fov_deg : 35.0f) * 3.14159265358979f / 180.0f;
    if (t.vertical_fov || aspect <= 0.0f) return f;
    static const bool fov_old = std::getenv("OMC_CUTSCENE_FOV_OLD") != nullptr;
    static const bool fov43_old = std::getenv("OMC_CUTSCENE_FOV43_OLD") != nullptr;
    if (!fov_old) return 2.0f * std::atan(std::tan(f * 0.5f) * (fov43_old ? 0.75f : 0.5625f));
    return 2.0f * std::atan(std::tan(f * 0.5f) * kCutsceneRefAspect / aspect);
}

float cutscene_wide_fovy(const std::string& path, float fovy, float aspect) {
    static const bool old = std::getenv("OMC_CUTSCENE_WIDE_OLD") != nullptr;
    constexpr float kMadeFor = 16.0f / 9.0f;
    const bool figures = path.find("CampaignMode") != std::string::npos || path.find("oreground") != std::string::npos || path.find("oreGround") != std::string::npos;
    if (old || figures || aspect <= kMadeFor * 1.01f) return fovy;
    return 2.0f * std::atan(std::tan(fovy * 0.5f) * kMadeFor / aspect);
}

render::Vec3 cutscene_camera_up(const GlueCutscene::TargetCamera& t) {
    static const bool roll_old = std::getenv("OMC_CUTSCENE_ROLL_OLD") != nullptr;
    const render::Vec3 up{0.0f, 0.0f, 1.0f};
    if (roll_old || t.roll_deg == 0.0f) return up;
    render::Vec3 f = render::sub({t.target[0], t.target[1], t.target[2]}, {t.eye[0], t.eye[1], t.eye[2]});
    const float fl = std::sqrt(render::dot(f, f));
    if (fl < 1e-6f) return up;
    f = {f.x / fl, f.y / fl, f.z / fl};
    const float th = -t.roll_deg * 3.14159265358979f / 180.0f;
    const float c = std::cos(th), s = std::sin(th);
    const render::Vec3 x = render::cross(f, up);
    const float k = render::dot(f, up) * (1.0f - c);
    return {up.x * c + x.x * s + f.x * k, up.y * c + x.y * s + f.y * k, up.z * c + x.z * s + f.z * k};
}

bool GlueBackdrop::timeline_old() {
    static const bool old = std::getenv("OMC_CUTSCENE_TIMELINE_OLD") != nullptr;
    return old;
}

bool GlueBackdrop::anim_old() {
    static const bool old = std::getenv("OMC_GLUE_ANIM_OLD") != nullptr;
    return old;
}

bool GlueBackdrop::actors_old() {
    static const bool old = std::getenv("OMC_GLUE_ACTORS_OLD") != nullptr;
    return old;
}

bool GlueBackdrop::over_step_old() {
    static const bool old = std::getenv("OMC_BACKDROP_OVER_STEP_OLD") != nullptr;
    return old;
}

const GlueBackdrop::Frame* GlueBackdrop::scene_frame(const std::string& cutscene_path, const GlueCutscene& c, std::uint32_t w, std::uint32_t h, double t_ms, bool overlay,
                                                     bool ahead) {
    std::vector<CutsceneActorPose> poses;
    const data::EnvLight* env = nullptr;
    float scene_now = float(t_ms);
    CutsceneRewind rewind;
    if (c.birth_ms >= 0.0f) {
        std::pair<double, double> seen;
        if (const auto it = opened_.find(cutscene_path); it != opened_.end()) seen = it->second;
        std::pair<double, double>& op = ahead ? seen : opened_[cutscene_path];
        if (op.second <= 0.0 || t_ms < op.second || t_ms - op.second > 1000.0) op.first = t_ms;
        op.second = std::max(t_ms, 1e-3);
        scene_now = cutscene_timeline_ms(c, t_ms - op.first, &rewind);
    } else if (c.loop_end_ms > c.loop_start_ms)
        scene_now = cutscene_timeline_ms(c, t_ms, &rewind);
    const bool timed = !timeline_old();
    bool unborn = false;
    for (const GlueCutscene::Actor& a : c.actors) {
        if (timed && !cutscene_alive(a.life_start_ms, a.life_end_ms, scene_now)) {
            unborn = true;
            continue;
        }
        const MeleeModels::Portrait* p = models_.cutscene_model(store_, a.model, c.light);
        if (!p) continue;
        if (!env && p->light.found) env = &p->light;
        CutsceneActorPose pose;
        pose.model = &p->model;
        pose.world = cutscene_model_world(a);
        if (p->model_scale[0] != 1.0f || p->model_scale[1] != 1.0f || p->model_scale[2] != 1.0f)
            pose.world = pose.world * render::scaling(p->model_scale[0], p->model_scale[1], p->model_scale[2]);
        pose.tint = {a.tint[0], a.tint[1], a.tint[2]};
        pose.opacity = a.opacity;
        static const bool holo_old = std::getenv("OMC_CAMPAIGN_DETAILS_OLD") != nullptr;
        static const bool holo_fit = std::getenv("OMC_ADD_DEPTH_FIRST_OLD") != nullptr;
        if (holo_fit && !holo_old && a.model.find("PrePurchase") != std::string::npos) pose.tint = {a.tint[0] * 0.9f, a.tint[1] * 0.35f, a.tint[2] * 0.42f};
        pose.time_ms = float(t_ms);
        pose.run_ms = double(t_ms);
        if (!a.anim_elems.empty()) {
            float now = float(t_ms) + kVersusSampleMs;
            if (timed) now = scene_now;
            if (timed) {
                std::vector<CutsceneActorPose::Overlay> stack = cutscene_anim_stack(a, now, rewind);
                if (!stack.empty()) {
                    pose.anim = stack.front().anim;
                    pose.time_ms = stack.front().time_ms;
                    stack.erase(stack.begin());
                    pose.overlays = std::move(stack);
                }
                poses.push_back(pose);
                continue;
            }
            const GlueCutscene::Actor::AnimElem* pick = nullptr;
            for (const GlueCutscene::Actor::AnimElem& e : a.anim_elems)
                if (now >= e.start_ms && now < e.start_ms + e.duration_ms && (!pick || e.priority > pick->priority)) pick = &e;
            if (pick) {
                pose.anim = pick->name;
                pose.time_ms = (now - pick->start_ms) * pick->time_scale;
            }
        }
        poses.push_back(pose);
    }
    if (poses.empty() && !unborn) return nullptr;
    if (poses.empty() && ahead) return nullptr;
    if (poses.empty()) {
        Frame& empty = frames_[overlay ? cutscene_path + "!over" : cutscene_path];
        empty.rgba.assign(render::layer_sink() ? 0 : std::size_t(w) * h * 4, 0);
        if (!overlay)
            for (std::size_t i = 3; i < empty.rgba.size(); i += 4) empty.rgba[i] = 255;
        empty.w = w;
        empty.h = h;
        empty.t_ms = t_ms;
        return &empty;
    }
    const GlueCutscene::TargetCamera tc = timed ? cutscene_camera_at(c.camera, scene_now) : c.camera;
    render::Camera cam;
    cam.eye = {tc.eye[0], tc.eye[1], tc.eye[2]};
    cam.center = {tc.target[0], tc.target[1], tc.target[2]};
    cam.up = cutscene_camera_up(tc);
    cam.transparent_clear = overlay;
    static const bool wash_old = std::getenv("OMC_CAMPAIGN_PAGE_ART_OLD") != nullptr;
    cam.clear_black = !wash_old && cutscene_path.find("UI_Screens_CampaignMode") != std::string::npos;
    cam.fovy = cutscene_wide_fovy(cutscene_path, cutscene_fovy(tc, float(w) / float(h)), float(w) / float(h));
    cam.znear = tc.znear > 0.0f ? tc.znear : 0.1f;
    cam.zfar = tc.zfar > cam.znear ? tc.zfar : 1000.0f;
    std::vector<render::ExtraLight>& extra = render::scene_extra_lights();
    extra.clear();
    for (const GlueCutscene::Light& l : c.lights) {
        if (timed && !cutscene_alive(l.life_start_ms, l.life_end_ms, scene_now)) continue;
        GlueCutscene::Actor la;
        for (int k = 0; k < 3; ++k) la.rot_deg[k] = l.rot_deg[k], la.pos[k] = l.pos[k];
        const render::Mat4 m = cutscene_actor_world(la);
        render::ExtraLight x;
        x.pos = {l.pos[0], l.pos[1], l.pos[2]};
        x.col = {l.color[0] * l.multiplier, l.color[1] * l.multiplier, l.color[2] * l.multiplier};
        static const bool spec_old = std::getenv("OMC_CUTSCENE_SPEC_OLD") != nullptr;
        if (!spec_old && l.specular && l.spec_multiplier > 0.0f) {
            x.spec = {l.spec_color[0], l.spec_color[1], l.spec_color[2]};
            x.spec_scale = l.spec_multiplier;
        }
        x.att_near = l.att_start;
        x.att_far = l.att_end;
        if (l.spot) {
            const float outer = l.falloff > l.hotspot ? l.falloff : l.hotspot + 0.4f;
            const float zl = std::sqrt(m.m[8] * m.m[8] + m.m[9] * m.m[9] + m.m[10] * m.m[10]);
            if (zl > 1e-6f) {
                x.spot_dir = {-m.m[8] / zl, -m.m[9] / zl, -m.m[10] / zl};
                x.cos_outer = std::cos(std::min(0.5f * outer, 1.5607f));
                const float ci = std::cos(std::min(0.5f * std::min(l.hotspot, outer), 1.5607f));
                x.cone_scale = 1.0f / std::max(ci - x.cos_outer, 1e-3f);
            }
        }
        if (x.att_far > 0.0f) extra.push_back(x);
    }
    std::vector<std::uint8_t> img;
    if (ahead) {
        OMC_PROF_SCOPE("bd.ahead");
        render::kept_scene_tag() = overlay ? cutscene_path + "!over" : cutscene_path;
        render::scene_ahead() = true;
        try {
            scene_renderer_(store_, poses, cam, w, h, env);
        } catch (...) {
        }
        render::scene_ahead() = false;
        render::kept_scene_tag().clear();
        extra.clear();
        return nullptr;
    }
    {
        OMC_PROF_SCOPE("bd.render");
        render::kept_scene_tag() = overlay ? cutscene_path + "!over" : cutscene_path;
        if (!render::layer_sink()) ++ui_repaint().scene_renders;
        img = scene_renderer_(store_, poses, cam, w, h, env);
        render::kept_scene_tag().clear();
    }
    extra.clear();
    if (const render::LayerSink* sink = render::layer_sink()) {
        if (!sink->got) return nullptr;
        img.clear();
    } else if (img.size() != std::size_t(w) * h * 4) {
        return nullptr;
    }
    if (!overlay)
        for (std::size_t i = 3; i < img.size(); i += 4) img[i] = 255;
    Frame& slot = frames_[overlay ? cutscene_path + "!over" : cutscene_path];
    slot.rgba = std::move(img);
    slot.w = w;
    slot.h = h;
    slot.t_ms = t_ms;
    return &slot;
}

bool GlueBackdrop::switched_off() {
    static const bool off = std::getenv("OMC_GLUE_BACKDROP_OLD") != nullptr;
    return off;
}

bool GlueBackdrop::uses_scene(const std::string& cutscene_path) {
    const GlueCutscene& c = cutscene(cutscene_path);
    return c.ok && c.camera.found && scene_renderer_ && !actors_old();
}

const GlueCutscene& GlueBackdrop::cutscene(const std::string& cutscene_path) {
    auto it = cutscenes_.find(cutscene_path);
    if (it == cutscenes_.end()) it = cutscenes_.emplace(cutscene_path, read_glue_cutscene(store_, cutscene_path)).first;
    return it->second;
}

const GlueBackdrop::Frame* GlueBackdrop::foreground_layer(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h) const {
    const std::size_t bar = cutscene_path.find('|');
    if (bar == std::string::npos) return nullptr;
    const auto it = frames_.find(cutscene_path.substr(bar + 1) + "!over");
    if (it == frames_.end() || it->second.w != w || it->second.h != h || it->second.rgba.size() != std::size_t(w) * h * 4) return nullptr;
    return &it->second;
}

const GlueBackdrop::Frame* GlueBackdrop::black(std::uint32_t w, std::uint32_t h) {
    if (!w || !h) return nullptr;
    if (black_.w != w || black_.h != h) {
        black_.rgba.assign(std::size_t(w) * h * 4, 0);
        for (std::size_t i = 3; i < black_.rgba.size(); i += 4) black_.rgba[i] = 255;
        black_.w = w;
        black_.h = h;
    }
    return &black_;
}

const GlueBackdrop::Frame* GlueBackdrop::frame(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_ms) {
    if (!w || !h || !renderer_ || failed_.count(cutscene_path)) return nullptr;
    const double step = anim_old() || t_ms <= 0.0 ? -1.0 : std::floor(t_ms / kFrameStepMs);
    const double t = step < 0.0 ? 0.0 : step * kFrameStepMs;
    if (depth_ == 0) {
        if (last_call_ms_ >= 0.0 && t_ms > last_call_ms_) call_gap_ms_ = t_ms - last_call_ms_;
        last_call_ms_ = t_ms;
    }
    Frame& slot = frames_[cutscene_path];
    if (slot.w == w && slot.h == h && !slot.rgba.empty() && slot.t_ms == t) return &slot;
    ++depth_;
    const Frame* f = nullptr;
    try {
        f = frame_now(cutscene_path, w, h, t_ms);
    } catch (...) {
        --depth_;
        throw;
    }
    --depth_;
    if (f && depth_ == 0 && step >= 0.0 && !render::scene_ahead_old()) {
        const double gap = std::min(call_gap_ms_, 4.0 * kFrameStepMs);
        const double next = std::max(step + 1.0, std::floor((t_ms + gap) / kFrameStepMs));
        ahead(cutscene_path, w, h, next * kFrameStepMs);
    }
    return f;
}

void GlueBackdrop::ahead(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_next) {
    OMC_PROF_SCOPE("bd.ahead_all");
    if (const std::size_t bar = cutscene_path.find('|'); bar != std::string::npos && scene_renderer_ && !actors_old()) {
        ahead(cutscene_path.substr(0, bar), w, h, t_next);
        if (over_step_old()) return;
        const std::string over_path = cutscene_path.substr(bar + 1);
        const GlueCutscene& oc = cutscene(over_path);
        if (oc.ok && oc.camera.found) scene_frame(over_path, oc, w, h, t_next, true, true);
        return;
    }
    const GlueCutscene& c = cutscene(cutscene_path);
    if (c.ok && c.camera.found && scene_renderer_ && !actors_old()) {
        scene_frame(cutscene_path, c, w, h, t_next, false, true);
        return;
    }
    const MeleeModels::Portrait* p = c.ok ? models_.camera_model(store_, c.model, c.light) : nullptr;
    if (!p) return;
    const float keep = portrait_time_ms();
    portrait_time_ms() = float(t_next);
    render::scene_ahead() = true;
    try {
        renderer_(store_, p->model, cutscene_wide_fovy(cutscene_path, p->fov_rad, float(w) / float(h)), p->cam_bone, p->znear, p->zfar, w, h, p->light.found ? &p->light : nullptr);
    } catch (...) {
    }
    render::scene_ahead() = false;
    portrait_time_ms() = keep;
}

const GlueBackdrop::Frame* GlueBackdrop::frame_now(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_ms) {
    const double t = anim_old() || t_ms <= 0.0 ? 0.0 : std::floor(t_ms / kFrameStepMs) * kFrameStepMs;
    Frame& slot = frames_[cutscene_path];
    if (const std::size_t bar = cutscene_path.find('|'); bar != std::string::npos && scene_renderer_ && !actors_old()) {
        const Frame* base = frame(cutscene_path.substr(0, bar), w, h, t_ms);
        const std::string over_path = cutscene_path.substr(bar + 1);
        const GlueCutscene& oc = cutscene(over_path);
        const double over_t = over_step_old() ? t_ms : t;
        const Frame* over = base && oc.ok && oc.camera.found ? scene_frame(over_path, oc, w, h, over_t, true) : nullptr;
        if (!base) {
            failed_.insert(cutscene_path);
            return nullptr;
        }
        Frame& out = frames_[cutscene_path];
        out.rgba = base->rgba;
        static const bool kStraightOld = std::getenv("OMC_COMPOSITE_STRAIGHT_OLD") != nullptr;
        if (over && over->rgba.size() == out.rgba.size())
            for (std::size_t i = 0; i + 3 < out.rgba.size(); i += 4) {
                const float a = over->rgba[i + 3] / 255.0f;
                const float fa = kStraightOld ? a : 1.0f;
                for (int k = 0; k < 3; ++k)
                    out.rgba[i + std::size_t(k)] = std::uint8_t(std::min(255.0f, out.rgba[i + std::size_t(k)] * (1.0f - a) + over->rgba[i + std::size_t(k)] * fa));
            }
        out.w = w;
        out.h = h;
        out.t_ms = t;
        return &out;
    }
    const GlueCutscene& c = cutscene(cutscene_path);
    if (c.ok && c.camera.found && scene_renderer_ && !actors_old()) {
        if (const Frame* f = scene_frame(cutscene_path, c, w, h, t)) return f;
        if (!slot.rgba.empty() && slot.w == w && slot.h == h) return &slot;
        failed_.insert(cutscene_path);
        return nullptr;
    }
    const MeleeModels::Portrait* p = c.ok ? models_.camera_model(store_, c.model, c.light) : nullptr;
    if (!p) {
        failed_.insert(cutscene_path);
        return nullptr;
    }
    const float keep = portrait_time_ms();
    portrait_time_ms() = float(t);
    std::vector<std::uint8_t> img = renderer_(store_, p->model, cutscene_wide_fovy(cutscene_path, p->fov_rad, float(w) / float(h)), p->cam_bone, p->znear, p->zfar, w, h, p->light.found ? &p->light : nullptr);
    portrait_time_ms() = keep;
    if (img.size() != std::size_t(w) * h * 4) {
        if (!slot.rgba.empty() && slot.w == w && slot.h == h) return &slot;
        failed_.insert(cutscene_path);
        return nullptr;
    }
    for (std::size_t i = 3; i < img.size(); i += 4) img[i] = 255;
    slot.rgba = std::move(img);
    slot.w = w;
    slot.h = h;
    slot.t_ms = t;
    return &slot;
}

bool GlueBackdrop::layers(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_ms, std::shared_ptr<render::LayerImage>& back,
                          std::shared_ptr<render::LayerImage>& over) {
    back.reset();
    over.reset();
    if (!w || !h || !renderer_ || failed_.count(cutscene_path)) return false;
    const double t = anim_old() || t_ms <= 0.0 ? 0.0 : std::floor(t_ms / kFrameStepMs) * kFrameStepMs;
    struct Sunk {
        render::LayerSink sink;
        Sunk(std::uint32_t sw, std::uint32_t sh, bool so) {
            sink.w = sw;
            sink.h = sh;
            sink.over = so;
            render::layer_sink() = &sink;
        }
        ~Sunk() { render::layer_sink() = nullptr; }
        Sunk(const Sunk&) = delete;
        Sunk& operator=(const Sunk&) = delete;
    };
    const auto one = [&](const std::string& path, bool overlay, std::shared_ptr<render::LayerImage>& to) {
        const GlueCutscene& c = cutscene(path);
        if (!c.ok) return false;
        Sunk s(w, h, overlay);
        if (c.camera.found && scene_renderer_ && !actors_old()) {
            const bool drawn = scene_frame(path, c, w, h, overlay && over_step_old() ? t_ms : t, overlay) != nullptr;
            to = s.sink.got;
            return drawn;
        }
        if (overlay) return false;
        const MeleeModels::Portrait* p = models_.camera_model(store_, c.model, c.light);
        if (!p) return false;
        const float keep = portrait_time_ms();
        portrait_time_ms() = float(t);
        renderer_(store_, p->model, cutscene_wide_fovy(cutscene_path, p->fov_rad, float(w) / float(h)), p->cam_bone, p->znear, p->zfar, w, h, p->light.found ? &p->light : nullptr);
        portrait_time_ms() = keep;
        to = s.sink.got;
        return to != nullptr;
    };
    const std::size_t bar = cutscene_path.find('|');
    if (!one(cutscene_path.substr(0, bar), false, back)) {
        failed_.insert(cutscene_path);
        return false;
    }
    if (bar != std::string::npos) one(cutscene_path.substr(bar + 1), true, over);
    return true;
}

std::uint32_t portrait_supersample(std::uint32_t w, std::uint32_t h, bool phone) {
    static const char* const set = std::getenv("OMC_PORTRAIT_SS");
    if (set) return std::uint32_t(std::clamp(std::atoi(set), 1, 4));
    return phone && std::uint64_t(w) * h > 640u * 360u ? 1u : 2u;
}

bool box_downsample_switched_old() {
    static const bool old = std::getenv("OMC_BOX_DOWNSAMPLE_OLD") != nullptr;
    return old;
}

std::vector<std::uint8_t> box_downsample_old(const std::vector<std::uint8_t>& big, std::uint32_t w, std::uint32_t h, std::uint32_t ss) {
    std::vector<std::uint8_t> out(std::size_t(w) * h * 4);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x)
            for (int c = 0; c < 4; ++c) {
                std::uint32_t acc = 0;
                for (std::uint32_t sy = 0; sy < ss; ++sy)
                    for (std::uint32_t sx = 0; sx < ss; ++sx) acc += big[(std::size_t(y * ss + sy) * w * ss + (x * ss + sx)) * 4 + std::size_t(c)];
                out[(std::size_t(y) * w + x) * 4 + std::size_t(c)] = std::uint8_t((acc + ss * ss / 2) / (ss * ss));
            }
    return out;
}

std::vector<std::uint8_t> box_downsample(const std::vector<std::uint8_t>& big, std::uint32_t w, std::uint32_t h, std::uint32_t ss) {
    if (box_downsample_switched_old() || ss == 0) return box_downsample_old(big, w, h, ss);
    std::vector<std::uint8_t> out(std::size_t(w) * h * 4);
    const std::size_t src_row = std::size_t(w) * ss * 4;
    const std::uint32_t n = ss * ss, half = n / 2;
    const auto rows = [&](int ya, int yb) {
    std::vector<std::uint32_t> acc(std::size_t(w) * 4);
    for (std::uint32_t y = std::uint32_t(ya); y < std::uint32_t(yb); ++y) {
        std::fill(acc.begin(), acc.end(), 0u);
        for (std::uint32_t sy = 0; sy < ss; ++sy) {
            const std::uint8_t* s = big.data() + std::size_t(y * ss + sy) * src_row;
            std::uint32_t* a = acc.data();
            if (ss == 2) {
                for (std::uint32_t x = 0; x < w; ++x, s += 8, a += 4) {
                    a[0] += std::uint32_t(s[0]) + s[4];
                    a[1] += std::uint32_t(s[1]) + s[5];
                    a[2] += std::uint32_t(s[2]) + s[6];
                    a[3] += std::uint32_t(s[3]) + s[7];
                }
            } else {
                for (std::uint32_t x = 0; x < w; ++x, a += 4)
                    for (std::uint32_t sx = 0; sx < ss; ++sx, s += 4) {
                        a[0] += s[0];
                        a[1] += s[1];
                        a[2] += s[2];
                        a[3] += s[3];
                    }
            }
        }
        std::uint8_t* o = out.data() + std::size_t(y) * w * 4;
        if (ss == 2)
            for (std::size_t i = 0; i < acc.size(); ++i) o[i] = std::uint8_t((acc[i] + 2u) >> 2);
        else
            for (std::size_t i = 0; i < acc.size(); ++i) o[i] = std::uint8_t((acc[i] + half) / n);
    }
    };
    core::par_rows(0, int(h), (long long)w * h * n, rows);
    return out;
}

}
