#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

namespace {

using script::StateReader;
using script::StateWriter;

void save_shape(const formats::RegionShape& s, StateWriter& w) {
    w.u8(std::uint8_t(s.kind));
    w.flag(s.negative);
    for (float v : {s.cx, s.cy, s.radius, s.x0, s.y0, s.x1, s.y1}) w.bits(v);
}

void load_shape(formats::RegionShape& s, StateReader& r) {
    const std::uint8_t kind = r.u8();
    if (kind > std::uint8_t(formats::RegionShape::Kind::Diamond)) r.reject();
    s.kind = formats::RegionShape::Kind(kind);
    s.negative = r.flag();
    for (float* v : {&s.cx, &s.cy, &s.radius, &s.x0, &s.y0, &s.x1, &s.y1}) *v = float(r.bits());
}

void save_region(const RegionObj& o, StateWriter& w) {
    w.i32(o.region.id);
    w.text(o.region.name);
    w.count(o.region.shapes.size());
    for (const formats::RegionShape& s : o.region.shapes) save_shape(s, w);
    w.flag(o.entire_map);
}

bool load_region(RegionObj& o, StateReader& r) {
    o.region.id = r.i32();
    o.region.name = r.text();
    o.region.shapes.resize(r.count(58));
    for (formats::RegionShape& s : o.region.shapes) load_shape(s, r);
    o.entire_map = r.flag();
    return r.ok();
}

void save_camera(const CameraInfoObj& o, StateWriter& w) {
    const formats::PlacedCamera& c = o.camera;
    w.i32(c.id);
    w.text(c.name);
    for (float v : {c.x, c.y, c.z, c.target_x, c.target_y, c.rotation}) w.bits(v);
    w.count(c.values.size());
    for (const auto& [name, v] : c.values) {
        w.text(name);
        w.bits(v);
    }
}

bool load_camera(CameraInfoObj& o, StateReader& r) {
    formats::PlacedCamera& c = o.camera;
    c.id = r.i32();
    c.name = r.text();
    for (float* v : {&c.x, &c.y, &c.z, &c.target_x, &c.target_y, &c.rotation}) *v = float(r.bits());
    c.values.resize(r.count(12));
    for (auto& [name, v] : c.values) {
        name = r.text();
        v = float(r.bits());
    }
    return r.ok();
}

void save_doodad(const DoodadObj& o, StateWriter& w) {
    w.i32(o.placed_id);
    w.text(o.type);
}

bool load_doodad(DoodadObj& o, StateReader& r) {
    o.placed_id = r.i32();
    o.type = r.text();
    return r.ok();
}

void save_sound(const SoundLinkObj& o, StateWriter& w) {
    w.text(o.sound);
    w.i32(o.index);
}

bool load_sound(SoundLinkObj& o, StateReader& r) {
    o.sound = r.text();
    o.index = r.i32();
    return r.ok();
}

void save_bank(const BankObj& o, StateWriter& w) { w.text(o.key); }

bool load_bank(BankObj& o, StateReader& r) {
    o.key = r.text();
    return r.ok();
}

constexpr int kGroupTarget = 4;

void save_order(const OrderObj& o, StateWriter& w) {
    w.text(o.ability);
    w.i32(o.cmd);
    w.i32(o.targets.empty() ? o.kind : kGroupTarget);
    w.bits(o.x);
    w.bits(o.y);
    w.i64(o.target);
    w.i32(o.autocast);
    if (o.targets.empty()) return;
    w.count(o.targets.size());
    for (std::int64_t h : o.targets) w.i64(h);
}

bool load_order(OrderObj& o, StateReader& r) {
    o.ability = r.text();
    o.cmd = r.i32();
    o.kind = r.i32();
    o.x = r.bits();
    o.y = r.bits();
    o.target = r.i64();
    o.autocast = r.i32();
    if (o.kind == kGroupTarget) {
        o.kind = 2;
        o.targets.resize(r.count(8));
        for (std::int64_t& h : o.targets) h = r.i64();
    }
    return r.ok();
}

void save_actor(const ActorObj& o, StateWriter& w) {
    w.text(o.name);
    w.i64(o.unit);
    w.flag(o.main);
    w.flag(o.scope);
    w.i64(o.created);
    w.u64(o.point);
    w.i32(o.doodad);
    w.i64(o.region);
}

bool load_actor(ActorObj& o, StateReader& r) {
    o.name = r.text();
    o.unit = r.i64();
    o.main = r.flag();
    o.scope = r.flag();
    o.created = r.i64();
    o.point = r.u64();
    o.doodad = r.i32();
    o.region = r.i64();
    return r.ok();
}

void save_speaker(const SpeakerSourceObj& o, StateWriter& w) {
    w.text(o.speaker.unit);
    w.text(o.speaker.model);
    w.text(o.speaker.animation);
}

bool load_speaker(SpeakerSourceObj& o, StateReader& r) {
    o.speaker.unit = r.text();
    o.speaker.model = r.text();
    o.speaker.animation = r.text();
    return r.ok();
}

void save_filter(const UnitFilterObj& o, StateWriter& w) {
    for (std::uint32_t v : {o.req[0], o.req[1], o.exc[0], o.exc[1]}) w.u32(v);
}

bool load_filter(UnitFilterObj& o, StateReader& r) {
    for (std::uint32_t* v : {&o.req[0], &o.req[1], &o.exc[0], &o.exc[1]}) *v = r.u32();
    return r.ok();
}

}

void register_mission_objects(script::ObjectTypes& types) {
    types.add<RegionObj>("region", save_region, load_region);
    types.add<CameraInfoObj>("camera_info", save_camera, load_camera);
    types.add<DoodadObj>("doodad", save_doodad, load_doodad);
    types.add<SoundLinkObj>("sound_link", save_sound, load_sound);
    types.add<BankObj>("bank", save_bank, load_bank);
    types.add<OrderObj>("order", save_order, load_order);
    types.add<ActorObj>("actor", save_actor, load_actor);
    types.add<SpeakerSourceObj>("speaker_source", save_speaker, load_speaker);
    types.add<UnitFilterObj>("unit_filter", save_filter, load_filter);
}

}
