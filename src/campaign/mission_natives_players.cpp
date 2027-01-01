#include "omc/campaign/mission_script.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

void MissionScript::bind_more_player_natives() {
    bind_room("PlayerGroupAlliance", [this](NativeCall& c) {
        const std::int64_t type = c.i(0), player = c.i(1);
        if (type != 1) {
            note_unsupported("PlayerGroupAlliance type " + std::to_string(type));
            return Value{};
        }
        auto g = std::make_unique<script::PlayerGroupObj>();
        for (int p = 1; player >= 0 && player < 16 && p < 16; ++p)
            if (p != player && !world_.are_allied(world_player(p), world_player(int(player)))) g->players.push_back(p);
        return Value::of_handle(rt_.vm().add_object(std::move(g)));
    });
    if (!native_switch("OMC_GAME_USER_OLD")) {
        bind_room("GameUserName", [this](NativeCall& c) {
            const std::int64_t user = c.i(0);
            return Value::of_string(user >= 0 && user < 16 && player_name_ ? player_name_(world_player(int(user))) : std::string());
        });
        bind_room("GameUserDisplayMessage", [this](NativeCall& c) {
            rt_.log("message", std::to_string(c.i(1)) + " " + c.s(2));
            if (c.i(0) >= 0 && c.i(0) < 16 && c.i(1) != kAreaDebug && c.i(1) != kAreaCheat) show_message(player_bit(int(c.i(0))), c.i(1), c.s(2));
            return Value{};
        });
    }
    bind_room("PlayerName", [this](NativeCall& c) {
        const std::int64_t player = c.i(0);
        std::string name;
        if (player >= 0 && player < 16 && player_name_) name = player_name_(world_player(int(player)));
        if (player >= 0 && player < 16 && name.empty()) note_unsupported("PlayerName of player " + std::to_string(player));
        return Value::of_string(name);
    });
}

}
