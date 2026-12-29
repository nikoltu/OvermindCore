#include "omc/campaign/unit_films.hpp"

#include "omc/formats/film_name.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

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

std::vector<UnitPicture> UnitFilms::frame(const std::vector<campaign::UnitFilm>& films, double tick) {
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
        film.loop = true;
        film.playing = true;
        film.start_tick = f.start_tick;
        const ui::PaintImage image = films_.image(item, film, std::max(0.0, tick - double(f.start_tick)) / kTicksPerSecond, f.sound ? 1.0f : 0.0f);
        if (trace_on()) trace_open(f, film.path, item);
        if (image.w && image.h && image.rgba) out.push_back({f.unit, f.slot, f.component, image});
    }
    items_ = std::move(kept);
    for (auto* told : {&told_open_, &told_layer_})
        for (auto it = told->begin(); it != told->end();) it = items_.count(it->first) ? std::next(it) : told->erase(it);
    films_.end_frame();
    return out;
}

}
