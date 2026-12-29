#pragma once

#include <cstddef>
#include <cstdint>

namespace omc::app {

enum class UiFrame : std::uint8_t {
    MenuBar,
    Alliance,
    Minimap,
    CommandCard,
    Info,
    ControlGroups,
    Alerts,
    Errors,
    Clock,
    IdleWorkers,
    ArmySelect,
    WarpIn,
    Heroes,
    Objectives,
    Tips,
    Count,
};

struct UiFrameName {
    UiFrame frame;
    const char* constant;
};

inline constexpr UiFrameName kUiFrameNames[] = {
    {UiFrame::MenuBar, "c_syncFrameTypeMenuBar"},
    {UiFrame::Alliance, "c_syncFrameTypeAllianceButton"},
    {UiFrame::Minimap, "c_syncFrameTypeMinimapPanel"},
    {UiFrame::CommandCard, "c_syncFrameTypeCommandPanel"},
    {UiFrame::Info, "c_syncFrameTypeInfoPanel"},
    {UiFrame::ControlGroups, "c_syncFrameTypeControlGroupPanel"},
    {UiFrame::Alerts, "c_syncFrameTypeAlertPanel"},
    {UiFrame::Errors, "c_syncFrameTypeErrorDisplayPanel"},
    {UiFrame::Clock, "c_syncFrameTypeMissionTimePanel"},
    {UiFrame::IdleWorkers, "c_syncFrameTypeIdleWorkerButton"},
    {UiFrame::ArmySelect, "c_syncFrameTypeArmyButton"},
    {UiFrame::WarpIn, "c_syncFrameTypePylonButton"},
    {UiFrame::Heroes, "c_syncFrameTypeHeroPanel"},
    {UiFrame::Objectives, "c_syncFrameTypeObjectivePanel"},
    {UiFrame::Tips, "c_syncFrameTypeTipAlertPanel"},
};

static_assert(sizeof(kUiFrameNames) / sizeof(kUiFrameNames[0]) == std::size_t(UiFrame::Count));

inline constexpr std::uint32_t ui_frame_bit(UiFrame f) { return std::uint32_t(1) << unsigned(f); }

template <typename Shown>
std::uint32_t hidden_ui_frames(Shown&& shown) {
    std::uint32_t mask = 0;
    for (const UiFrameName& n : kUiFrameNames)
        if (!shown(n.constant)) mask |= ui_frame_bit(n.frame);
    return mask;
}

}
