#include "omc/campaign/unit_films.hpp"

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/formats/film_name.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace omc::video {

namespace {

constexpr double kTicksPerSecond = 16.0;

std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool trace_on() {
    static const bool on = std::getenv("OMC_UNIT_FILM_TRACE") != nullptr;
    return on;
}

}

std::string film_path(const std::string& path) {
    static const bool old = std::getenv("OMC_UNIT_FILM_PATH_OLD") != nullptr;
    if (old) return path;
    static const std::string root = ".sc2assets/";
    std::string rel = path;
    std::replace(rel.begin(), rel.end(), '\\', '/');
    const std::size_t at = lowered(rel).find(root);
    return at == std::string::npos ? rel : rel.substr(at + root.size());
}

void UnitFilms::trace_open(const campaign::UnitFilm& film, const std::string& path, std::int32_t item) {
    const FilmPlayer* player = path.empty() ? nullptr : films_.player(item);
    std::string line = "unit " + std::to_string(film.unit) + " slot '" + film.slot + "' film '" + path + "' ";
    if (path.empty()) line += "has no file: no texture chosen and no film in the model";
    else if (player) line += "opened " + std::to_string(player->info().width) + "x" + std::to_string(player->info().height) + (player->error().empty() ? "" : " error: " + player->error());
    else line += "not opened: " + films_.error(item);
    std::string& told = told_open_[{film.unit, film.slot}];
    if (told != line) std::fprintf(stderr, "[unitfilm] %s\n", line.c_str());
    told = std::move(line);
}

void UnitFilms::shown(const UnitPicture& picture, const std::string& layer) {
    if (!trace_on()) return;
    const std::string line = layer.empty() ? "no material of the model shows a film" : "material found, layer '" + layer + "'";
    std::string& told = told_layer_[{picture.unit, picture.slot}];
    if (told == line) return;
    told = line;
    std::fprintf(stderr, "[unitfilm] unit %lld slot '%s' %s\n", static_cast<long long>(picture.unit), picture.slot.c_str(), line.c_str());
    if (!layer.empty())
        std::fprintf(stderr, "[unitfilm] unit %lld slot '%s' first picture given to the renderer %ux%u\n", static_cast<long long>(picture.unit), picture.slot.c_str(), picture.image.w, picture.image.h);
}

std::string film_layer(const formats::Model& model, const std::string& slot) {
    std::string any;
    for (const formats::M3Material& m : model.materials)
        for (const formats::M3Layer& l : m.layers) {
            if (!formats::film_file(l.image_path)) continue;
            if (!slot.empty() && lowered(l.image_path).find(lowered(slot)) != std::string::npos) return l.image_path;
            if (any.empty()) any = l.image_path;
        }
    return any;
}

static bool loops(const campaign::UnitFilm& film) { return (film.flags & campaign::kFilmLoops) || campaign::native_switch("OMC_FILM_ONCE_OLD"); }

double UnitFilms::seconds_of(const campaign::UnitFilm& film) {
    const auto item = items_.find({film.unit, film.slot});
    return item == items_.end() ? 0.0 : films_.seconds_of(item->second);
}

bool UnitFilms::over(const campaign::UnitFilm& film, double tick) {
    if (film.flags & campaign::kFilmLoops) return false;
    const double seconds = seconds_of(film);
    return seconds > 0.0 && tick >= double(film.start_tick) + seconds * kTicksPerSecond;
}

const campaign::UnitFilm* UnitFilms::next_over(const std::vector<campaign::UnitFilm>& films, double tick, Told& told) {
    for (const campaign::UnitFilm& f : films) {
        const auto item = items_.find({f.unit, f.slot});
        const auto key = std::make_tuple(f.unit, f.start_tick, f.slot);
        const bool waits = item != items_.end() && runs_.count(item->second) && !films_.known(item->second);
        if (waits && !(f.flags & campaign::kFilmLoops) && !told.count(key)) return nullptr;
        if (over(f, tick) && told.insert(key).second) return &f;
    }
    return nullptr;
}

std::vector<FilmCall> UnitFilms::next_calls(const std::vector<campaign::UnitFilm>& films, double tick, const std::vector<std::string>& names, Told& told) {
    std::vector<FilmCall> out;
    if (names.empty()) return out;
    for (const campaign::UnitFilm& f : films) {
        const auto item = items_.find({f.unit, f.slot});
        if (item == items_.end() || !films_.known(item->second)) continue;
        const std::vector<FilmMark> marks = films_.marks(item->second);
        for (std::size_t i = 0; i < marks.size(); ++i) {
            if (tick < double(f.start_tick) + marks[i].seconds * kTicksPerSecond) continue;
            const std::string name = film_mark_name(marks[i], names);
            if (name.empty() || !told.insert({f.unit, f.start_tick, f.slot + "#" + std::to_string(i)}).second) continue;
            out.push_back({f.unit, std::int32_t(i) + 1, name});
        }
    }
    return out;
}

void UnitFilms::forget(std::map<Key, std::int32_t> kept) {
    items_ = std::move(kept);
    for (auto* told : {&told_open_, &told_layer_})
        for (auto it = told->begin(); it != told->end();) it = items_.count(it->first) ? std::next(it) : told->erase(it);
    films_.end_frame();
}

std::vector<UnitPicture> UnitFilms::frame(const std::vector<campaign::UnitFilm>& films, double tick) {
    if (DialogFilms::old()) return frame_now(films, tick);
    struct Group {
        std::int32_t item = 0, from = 0;
        const campaign::UnitFilm* first = nullptr;
        FilmLook look{0.0f, false, false};
    };
    std::map<Run, Group> groups;
    std::map<Key, Run> runs;
    std::map<Key, std::int32_t> kept;
    std::set<std::int32_t> taken;
    for (const campaign::UnitFilm& f : films) {
        const Key key{f.unit, f.slot};
        const auto had = items_.find(key);
        const std::string path = film_path(path_ ? path_(f) : std::string());
        if (path.empty()) {
            const std::int32_t item = kept[key] = had == items_.end() ? next_++ : had->second;
            if (trace_on()) trace_open(f, path, item);
            continue;
        }
        const Run run = runs[key] = {path, f.start_tick};
        Group& g = groups[run];
        if (!g.first) g.first = &f;
        if (f.sound) g.look.gain = 1.0f;
        g.look.seen = g.look.seen || !seen_ || seen_(f);
        g.look.timed = g.look.timed || !(f.flags & campaign::kFilmLoops);
        if (had == items_.end()) continue;
        const auto before = runs_.find(had->second);
        if (!g.item && before != runs_.end() && before->second == run) taken.insert(g.item = had->second);
        if (!g.from) g.from = had->second;
    }
    std::map<std::int32_t, Run> now;
    for (const campaign::UnitFilm& f : films) {
        const auto run = runs.find({f.unit, f.slot});
        if (run == runs.end()) continue;
        Group& g = groups[run->second];
        if (g.first != &f) continue;
        if (!g.item) {
            const bool free = g.from && taken.insert(g.from).second;
            g.item = free ? g.from : next_++;
            if (g.from && !free) films_.keep_picture(g.from, g.item);
        }
        now[g.item] = run->second;
        campaign::DialogFilm film;
        film.path = run->second.first;
        film.loop = loops(f);
        film.playing = true;
        film.start_tick = f.start_tick;
        films_.image(g.item, film, std::max(0.0, tick - double(f.start_tick)) / kTicksPerSecond, g.look);
    }
    std::vector<UnitPicture> out;
    for (const campaign::UnitFilm& f : films) {
        const auto run = runs.find({f.unit, f.slot});
        if (run == runs.end()) continue;
        const std::int32_t item = kept[run->first] = groups[run->second].item;
        if (trace_on() && films_.known(item)) trace_open(f, run->second.first, item);
        const FilmPicture* p = films_.picture(item);
        if (p && (p->rgba || p->page)) out.push_back({f.unit, f.slot, f.component, {p->w, p->h, p->rgba.get()}, p->serial, p->rgba, p->page});
    }
    runs_ = std::move(now);
    forget(std::move(kept));
    return out;
}

std::vector<UnitPicture> UnitFilms::frame_now(const std::vector<campaign::UnitFilm>& films, double tick) {
    std::vector<UnitPicture> out;
    std::map<std::pair<std::int64_t, std::string>, std::int32_t> kept;
    for (const campaign::UnitFilm& f : films) {
        const auto key = std::make_pair(f.unit, f.slot);
        const auto had = items_.find(key);
        const std::int32_t item = had == items_.end() ? next_++ : had->second;
        kept[key] = item;
        campaign::DialogFilm film;
        film.path = film_path(path_ ? path_(f) : std::string());
        if (film.path.empty()) {
            if (trace_on()) trace_open(f, film.path, item);
            continue;
        }
        film.loop = loops(f);
        film.playing = true;
        film.start_tick = f.start_tick;
        const ui::PaintImage image = films_.image(item, film, std::max(0.0, tick - double(f.start_tick)) / kTicksPerSecond, f.sound ? 1.0f : 0.0f);
        if (trace_on()) trace_open(f, film.path, item);
        if (image.w && image.h && image.rgba) out.push_back({f.unit, f.slot, f.component, image, 0, nullptr});
    }
    forget(std::move(kept));
    return out;
}

}
