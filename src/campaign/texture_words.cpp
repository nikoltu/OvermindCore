#include "omc/campaign/texture_words.hpp"

#include <algorithm>
#include <cctype>

namespace omc::campaign {

namespace {

using Words = std::vector<std::string>;

std::string stem_of(const std::string& picture) {
    const std::size_t slash = picture.find_last_of("/\\");
    std::string base = slash == std::string::npos ? picture : picture.substr(slash + 1);
    base = base.substr(0, base.find_last_of('.'));
    for (char& c : base) c = char(std::tolower(static_cast<unsigned char>(c)));
    return base;
}

Words split(const std::string& text, const char* marks) {
    Words out;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find_first_of(marks, at), text.size());
        if (end > at) out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

bool has(const Words& words, const std::string& word) { return std::find(words.begin(), words.end(), word) != words.end(); }

bool is_number(const std::string& word) { return !word.empty() && std::all_of(word.begin(), word.end(), [](unsigned char c) { return std::isdigit(c) != 0; }); }

bool is_kind(const std::string& word) {
    static const Words kinds = {"diffuse", "normal", "specular", "emissive"};
    return has(kinds, word);
}

Words groups_of(const Words& words) {
    Words out;
    for (const std::string& w : words)
        if (!is_kind(w) && !is_number(w)) out.push_back(w);
    std::sort(out.begin(), out.end());
    return out;
}

std::string number_of(const Words& words) {
    const auto it = std::find_if(words.begin(), words.end(), is_number);
    return it == words.end() ? std::string() : *it;
}

std::string kind_of(const Words& words) {
    const auto it = std::find_if(words.begin(), words.end(), is_kind);
    return it == words.end() ? std::string() : *it;
}

}

bool TextureWish::fits(const Words& words) const {
    const auto in = [&](const std::string& w) { return has(words, w); };
    return std::all_of(all.begin(), all.end(), in) && (any.empty() || std::any_of(any.begin(), any.end(), in)) && std::none_of(none.begin(), none.end(), in);
}

TextureWish texture_wish(const std::string& expression) {
    std::string text = expression;
    for (char& c : text) c = c == '{' || c == '}' ? ' ' : char(std::tolower(static_cast<unsigned char>(c)));
    TextureWish wish;
    for (const std::string& term : split(text, ";")) {
        const Words parts = split(term, " ,\t");
        if (parts.empty()) continue;
        Words& to = parts[0] == "requireany" ? wish.any : parts[0] == "excludehasany" ? wish.none : wish.all;
        const bool named = parts[0] == "requireany" || parts[0] == "excludehasany" || parts[0] == "requireall";
        to.insert(to.end(), parts.begin() + (named ? 1 : 0), parts.end());
    }
    return wish;
}

std::string TextureDeclare::slot_of(const std::string& picture) const {
    const std::string stem = stem_of(picture), head = stem_of(prefix + ".");
    const std::string own = head.empty() || head.back() != '_' ? head : head.substr(0, head.size() - 1);
    if (own.empty() || stem.compare(0, own.size(), own) != 0) return {};
    if (stem.size() > own.size() && stem[own.size()] != '_') return {};
    if (slots.empty()) return "main";
    std::string found;
    std::size_t length = 0;
    for (const auto& [trigger, slot] : slots) {
        if (stem.find(trigger) == std::string::npos || (!found.empty() && trigger.size() <= length)) continue;
        found = slot;
        length = trigger.size();
    }
    return found;
}

Words texture_words(const std::string& picture) { return split(stem_of(picture), "_"); }

namespace {

bool in_main(const std::vector<TextureDeclare>& declares, const std::string& picture) {
    return std::any_of(declares.begin(), declares.end(), [&](const TextureDeclare& d) {
        const std::string slot = d.slot_of(picture);
        return slot == "main" || slot.compare(0, 5, "main.") == 0;
    });
}

}

Words declared_pictures(const Words& shipped, const std::vector<TextureDeclare>& declares) {
    Words out;
    for (const std::string& p : shipped)
        if (in_main(declares, p)) out.push_back(p);
    return out;
}

std::string choose_picture(const Words& declared, const std::vector<TextureDeclare>& declares, const TextureWish& wish, std::uint32_t pick) {
    Words fitting;
    for (const std::string& p : declared) {
        const Words words = texture_words(p);
        const bool main = std::any_of(declares.begin(), declares.end(), [&](const TextureDeclare& d) { return d.slot_of(p) == "main"; });
        if (main && kind_of(words) == "diffuse" && wish.fits(words)) fitting.push_back(p);
    }
    std::sort(fitting.begin(), fitting.end());
    return fitting.empty() ? std::string() : fitting[pick % fitting.size()];
}

bool dress_model(formats::Model& model, const Words& declared, const std::vector<TextureDeclare>& declares, const std::string& chosen) {
    const Words chosen_words = texture_words(chosen), groups = groups_of(chosen_words);
    const std::string number = number_of(chosen_words);
    const auto partner = [&](const std::string& kind) {
        std::string plain;
        for (const std::string& p : declared) {
            const Words words = texture_words(p);
            if (kind_of(words) != kind || groups_of(words) != groups) continue;
            const std::string its = number_of(words);
            if (its == number) return p;
            if (its.empty()) plain = p;
        }
        return plain;
    };
    bool changed = false;
    for (formats::M3Material& mat : model.materials)
        for (formats::M3Layer& layer : mat.layers) {
            const std::string kind = kind_of(texture_words(layer.image_path));
            if (kind.empty() || !in_main(declares, layer.image_path)) continue;
            const std::string to = kind == "diffuse" ? chosen : partner(kind);
            if (to.empty() || stem_of(to) == stem_of(layer.image_path)) continue;
            layer.image_path = to;
            changed = true;
        }
    return changed;
}

}
