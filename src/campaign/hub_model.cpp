#include "omc/campaign/hub_model.hpp"

namespace omc::campaign {

const HubRoom* HubModel::room() const { return d_.room(s_.room); }

const HubRoom* HubModel::enter() {
    if (!open()) return nullptr;
    const HubRoom* r = room();
    if (r && can(r->when)) return r;
    r = d_.room(d_.start);
    if (!r || !can(r->when)) {
        r = nullptr;
        for (const HubRoom& any : d_.rooms)
            if (can(any.when)) {
                r = &any;
                break;
            }
    }
    s_.room = r ? r->id : std::string();
    return r;
}

std::vector<const HubRoom*> HubModel::rooms() const {
    std::vector<const HubRoom*> out;
    if (!open()) return out;
    for (const HubRoom& r : d_.rooms)
        if (can(r.when)) out.push_back(&r);
    return out;
}

HubPick HubModel::move(const std::string& id) {
    const HubRoom* r = d_.room(id);
    if (!r) return HubPick::Unknown;
    if (!open()) return HubPick::NotOpen;
    if (!can(r->when)) return HubPick::Locked;
    s_.room = id;
    return HubPick::Ok;
}

bool HubModel::target_usable(const HubTarget& t) const {
    if (!can(t.when)) return false;
    switch (t.kind) {
        case HubTarget::Kind::Missions: return true;
        case HubTarget::Kind::Room: {
            const HubRoom* r = d_.room(t.id);
            return r && can(r->when);
        }
        case HubTarget::Kind::Shop: return !shop(t.id).empty();
        case HubTarget::Kind::Content: {
            const HubContent* c = d_.content(t.id);
            return c && can(c->when) && (c->repeat || !seen(c->id));
        }
    }
    return false;
}

bool HubModel::target_unseen(const HubTarget& t) const {
    if (!target_usable(t)) return false;
    switch (t.kind) {
        case HubTarget::Kind::Content: return !seen(t.id);
        case HubTarget::Kind::Shop:
            for (const HubItemView& i : shop(t.id))
                if (i.unseen) return true;
            return false;
        case HubTarget::Kind::Missions:
            for (const MissionId& m : f_.available_missions(s_.completed()))
                if (!s_.seen.count("mission/" + m)) return true;
            return false;
        case HubTarget::Kind::Room: return false;
    }
    return false;
}

const HubTarget* HubModel::pick(const HubSpot& s) const {
    const HubTarget *fresh = nullptr, *again = nullptr;
    for (const HubTarget& t : s.targets) {
        if (!target_usable(t)) continue;
        if (t.kind != HubTarget::Kind::Content || !seen(t.id)) {
            if (!fresh || s.newest_first) fresh = &t;
        } else {
            again = &t;
        }
    }
    return fresh ? fresh : again;
}

std::vector<HubSpotView> HubModel::spots_of(const HubRoom& r) const {
    std::vector<HubSpotView> out;
    for (const HubSpot& s : r.spots) {
        if (!can(s.when)) continue;
        HubSpotView v;
        v.spot = &s;
        v.target = pick(s);
        for (const HubTarget& t : s.targets) v.unseen = v.unseen || target_unseen(t);
        out.push_back(v);
    }
    return out;
}

std::vector<HubSpotView> HubModel::spots() const {
    const HubRoom* r = room();
    return r && open() && can(r->when) ? spots_of(*r) : std::vector<HubSpotView>{};
}

bool HubModel::room_unseen(const std::string& id) const {
    const HubRoom* r = d_.room(id);
    if (!r || !open() || !can(r->when)) return false;
    for (const HubSpotView& v : spots_of(*r))
        if (v.unseen) return true;
    return false;
}

HubPick HubModel::click(const std::string& id, HubTarget& opened) {
    for (const HubSpotView& v : spots()) {
        if (v.spot->id != id) continue;
        if (!v.target) return HubPick::Locked;
        opened = *v.target;
        if (opened.kind == HubTarget::Kind::Room) return move(opened.id);
        if (opened.kind == HubTarget::Kind::Shop) see_shop(opened.id);
        if (opened.kind == HubTarget::Kind::Missions) see_missions();
        return HubPick::Ok;
    }
    return HubPick::Unknown;
}

std::vector<const HubLine*> HubModel::lines(const std::string& id) const {
    std::vector<const HubLine*> out;
    if (const HubContent* c = d_.content(id))
        for (const HubLine& l : c->lines)
            if (can(l.when)) out.push_back(&l);
    return out;
}

std::vector<const HubOption*> HubModel::options(const std::string& id) const {
    std::vector<const HubOption*> out;
    if (s_.choices.count(id)) return out;
    if (const HubContent* c = d_.content(id))
        for (const HubOption& o : c->options)
            if (can(o.when)) out.push_back(&o);
    return out;
}

bool HubModel::grantable(const std::vector<const std::vector<HubEffect>*>& lists) const {
    HubState probe;
    probe.balance = s_.balance;
    probe.earned = s_.earned;
    for (const std::vector<HubEffect>* l : lists)
        for (const HubEffect& e : *l)
            if (e.kind == HubEffect::Kind::Grant && !probe.grant(e.id, e.amount)) return false;
    return true;
}

void HubModel::apply(const std::vector<HubEffect>& effects) {
    for (const HubEffect& e : effects) {
        if (e.kind == HubEffect::Kind::Set) s_.values[e.id] = e.amount;
        else s_.grant(e.id, e.amount);
    }
}

HubPick HubModel::finish(const std::string& id, const std::string& option) {
    const HubContent* c = d_.content(id);
    if (!c) return HubPick::Unknown;
    if (seen(id)) return HubPick::Ok;
    if (!can(c->when)) return HubPick::Locked;
    static const std::vector<HubEffect> none;
    const HubOption* chosen = nullptr;
    const std::vector<const HubOption*> open_options = options(id);
    for (const HubOption* o : open_options)
        if (o->id == option) chosen = o;
    if (!open_options.empty() && !chosen) return option.empty() ? HubPick::NeedsOption : HubPick::Unknown;
    if (!grantable({&c->effects, chosen ? &chosen->effects : &none})) return HubPick::Locked;
    if (chosen) s_.choices[id] = chosen->id;
    s_.seen.insert("content/" + id);
    apply(c->effects);
    if (chosen) apply(chosen->effects);
    return HubPick::Ok;
}

std::vector<HubItemView> HubModel::shop(const std::string& id) const {
    std::vector<HubItemView> out;
    for (const HubItem& i : d_.items) {
        if (i.shop != id) continue;
        const HubPick p = item_state(i.id);
        if (p == HubPick::Locked) continue;
        out.push_back({&i, p, p != HubPick::Owned && !s_.seen.count("item/" + i.id)});
    }
    return out;
}

HubPick HubModel::item_state(const std::string& id) const {
    const HubItem* i = d_.item(id);
    if (!i) return HubPick::Unknown;
    if (s_.owned.count(id)) return HubPick::Owned;
    if (!can(i->when)) return HubPick::Locked;
    if (!i->exclusive.empty())
        for (const HubItem& o : d_.items)
            if (o.exclusive == i->exclusive && s_.owned.count(o.id)) return HubPick::Excluded;
    return s_.amount(i->resource) < i->cost ? HubPick::TooDear : HubPick::Ok;
}

HubPick HubModel::buy(const std::string& id) {
    const HubPick p = item_state(id);
    if (p != HubPick::Ok) return p;
    const HubItem* i = d_.item(id);
    if (!s_.spend(i->resource, i->cost)) return HubPick::TooDear;
    s_.owned.insert(id);
    s_.seen.insert("item/" + id);
    return HubPick::Ok;
}

std::vector<std::string> HubModel::grants() const {
    std::vector<std::string> out;
    for (const HubItem& i : d_.items)
        if (!i.grants.empty() && s_.owned.count(i.id)) out.push_back(i.grants);
    return out;
}

void HubModel::see_shop(const std::string& id) {
    for (const HubItemView& i : shop(id)) s_.seen.insert("item/" + i.item->id);
}

void HubModel::see_missions() {
    for (const MissionId& m : f_.available_missions(s_.completed())) s_.seen.insert("mission/" + m);
}

}
