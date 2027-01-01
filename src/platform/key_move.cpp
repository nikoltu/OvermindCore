#include "omc/platform/key_move.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "omc/platform/app_window.hpp"

namespace omc::platform {

void take_key(WindowInput& in, KeyPress key) {
    static const bool old = std::getenv("OMC_KEY_AGAIN_OLD") != nullptr;
    if (key.down && (!key.again || old)) {
        if (key.escape) in.esc = true;
        if (key.letter) in.key_char = key.letter;
    }
    if (key.again) {
        if (!key.down || old) return;
        if (key.letter) in.key_again.emplace_back(1, key.letter);
        else if (!key.token.empty()) in.key_again.push_back(std::move(key.token));
        return;
    }
    if (key.down && !key.token.empty()) in.key_tokens.push_back(std::move(key.token));
    if (!key.name.empty()) in.key_moves.push_back({std::move(key.name), key.down});
}

void HeldKeys::follow(std::vector<KeyMove>& moves, bool front) {
    for (const KeyMove& m : moves) {
        held_.erase(std::remove(held_.begin(), held_.end(), m.key), held_.end());
        if (m.down) held_.push_back(m.key);
    }
    if (front) return;
    for (const std::string& key : held_) moves.push_back({key, false});
    held_.clear();
}

}
