#include "match_internal.hpp"

#include "omc/rules/command_gate.hpp"

namespace omc::app {

const data::CommandCardSlot* MeleeGame::card_slot_source(int slot, const CommandButton& btn) {
    if (!cat_ || slot < 0 || btn.state == ButtonState::Empty || btn.is_cancel) return nullptr;
    std::uint32_t lead = selection_.empty() ? sim::kNoTarget : selection_.front();
    if (armed_.groups.active < armed_.groups.subgroups.size() && !armed_.groups.subgroups[armed_.groups.active].units.empty())
        lead = armed_.groups.subgroups[armed_.groups.active].units.front();
    if (lead >= world_.units().size()) return nullptr;
    const std::string id = card_unit_id(world_.units()[lead]);
    if (id != card_source_.unit) {
        card_source_.unit = id;
        card_source_.cards = cat_->unit_command_cards(id);
    }
    const data::CommandCardSlot* alone = nullptr;
    int found = 0;
    for (const data::CommandCardLayout& page : card_source_.cards) {
        if (page.index != armed_.card_page) continue;
        for (const data::CommandCardSlot& s : page.slots) {
            if (s.row * CommandCard::kCols + s.col != slot || s.face.empty()) continue;
            alone = &s;
            ++found;
            const auto name = cat_->button_display_name(s.face);
            if (name && *name == btn.name) return &s;
        }
    }
    return found == 1 ? alone : nullptr;
}

void MeleeGame::tell_mission_of_button(int slot, const CommandButton& btn) {
    if (!mission_view_.hooks.wants_button || btn.state == ButtonState::Disabled) return;
    const data::CommandCardSlot* s = card_slot_source(slot, btn);
    if (s && mission_view_.hooks.wants_button(s->face)) mission_input({MissionInputKind::CardButton, 0, 0, s->face});
}

bool MeleeGame::card_button_lit(int slot, const CommandButton& btn) {
    if (!mission_view_.hooks.button_lit) return false;
    const data::CommandCardSlot* s = card_slot_source(slot, btn);
    return s && mission_view_.hooks.button_lit(s->face, s->ability, rules::command_index(s->command));
}

}
