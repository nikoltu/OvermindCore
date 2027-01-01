#pragma once

#include <cstdint>

namespace omc::sim {

using std::uint16_t;

enum class CmdError : uint16_t {
    None = 0,
    NotEnoughMinerals,
    NotEnoughVespene,
    NotEnoughFood,
    TechRequirementsNotMet,
    CantBuildLocationBlocked,
    CantBuildTooCloseToResources,
    CantBuildTooFarFromCreepSource,
    CantBuildTooFarFromBuildPowerSource,
    CantBuildOnThat,
    MustBuildRefineryFirst,
    CantBuildTooCloseToCreepSource,
    TargetIsTooClose,
    NotEnoughEnergy,
    Cooldown,
    NotEnoughLife,
    CantTargetThatUnit,
    MustTargetUnit,
    MustTargetVisibleUnit,
    TargetIsOutOfRange,
    CantTargetYourOwnUnits,
    CantTargetFriendlyUnits,
    CantTargetNeutralUnits,
    CantTargetEnemyUnits,
    CantTargetInvulnerableUnits,
    CantTargetUnderConstructionUnits,
    MustTargetAirUnits,
    CantTargetAirUnits,
    MustTargetGroundUnits,
    CantTargetGroundUnits,
    MustTargetStructures,
    CantTargetStructures,
    MustTargetLightUnits,
    CantTargetLightUnits,
    MustTargetArmoredUnits,
    CantTargetArmoredUnits,
    MustTargetBiologicalUnits,
    CantTargetBiologicalUnits,
    MustTargetMechanicalUnits,
    CantTargetMechanicalUnits,
    MustTargetRoboticUnits,
    CantTargetRoboticUnits,
    MustTargetPsionicUnits,
    CantTargetPsionicUnits,
    MustTargetMassiveUnits,
    CantTargetMassiveUnits,
    MustTargetHeroicUnits,
    CantTargetHeroicUnits,
    NotEnoughCharges,
};

inline const char* cmd_error_key(CmdError e) {
    switch (e) {
        case CmdError::NotEnoughMinerals: return "e_cmdNotEnoughMinerals";
        case CmdError::NotEnoughVespene: return "e_cmdNotEnoughVespene";
        case CmdError::NotEnoughFood: return "e_cmdNotEnoughFood";
        case CmdError::TechRequirementsNotMet: return "e_cmdBuildTechRequirementsNotMet";
        case CmdError::CantBuildLocationBlocked: return "e_cmdCantBuildLocationBlocked";
        case CmdError::CantBuildTooCloseToResources: return "e_cmdCantBuildTooCloseToResources";
        case CmdError::CantBuildTooFarFromCreepSource: return "e_cmdCantBuildTooFarFromCreepSource";
        case CmdError::CantBuildTooFarFromBuildPowerSource: return "e_cmdCantBuildTooFarFromBuildPowerSource";
        case CmdError::CantBuildOnThat: return "e_cmdCantBuildOnThat";
        case CmdError::MustBuildRefineryFirst: return "e_cmdMustBuildRefineryFirst";
        case CmdError::CantBuildTooCloseToCreepSource: return "e_cmdCantBuildTooCloseToCreepSource";
        case CmdError::NotEnoughEnergy: return "e_cmdNotEnoughEnergy";
        case CmdError::NotEnoughCharges: return "e_cmdNotEnoughCharges";
        case CmdError::Cooldown: return "e_cmdCooldown";
        case CmdError::NotEnoughLife: return "e_cmdNotEnoughLife";
        case CmdError::CantTargetThatUnit: return "e_cmdCantTargetThatUnit";
        case CmdError::MustTargetUnit: return "e_cmdMustTargetUnit";
        case CmdError::MustTargetVisibleUnit: return "e_cmdMustTargetVisibleUnit";
        case CmdError::TargetIsOutOfRange: return "e_cmdTargetIsOutOfRange";
        case CmdError::CantTargetYourOwnUnits: return "e_cmdCantTargetYourOwnUnits";
        case CmdError::CantTargetFriendlyUnits: return "e_cmdCantTargetFriendlyUnits";
        case CmdError::CantTargetNeutralUnits: return "e_cmdCantTargetNeutralUnits";
        case CmdError::CantTargetEnemyUnits: return "e_cmdCantTargetEnemyUnits";
        case CmdError::CantTargetInvulnerableUnits: return "e_cmdCantTargetInvulnerableUnits";
        case CmdError::CantTargetUnderConstructionUnits: return "e_cmdCantTargetUnderConstructionUnits";
        case CmdError::MustTargetAirUnits: return "e_cmdMustTargetAirUnits";
        case CmdError::CantTargetAirUnits: return "e_cmdCantTargetAirUnits";
        case CmdError::MustTargetGroundUnits: return "e_cmdMustTargetGroundUnits";
        case CmdError::CantTargetGroundUnits: return "e_cmdCantTargetGroundUnits";
        case CmdError::MustTargetStructures: return "e_cmdMustTargetStructures";
        case CmdError::CantTargetStructures: return "e_cmdCantTargetStructures";
        case CmdError::MustTargetLightUnits: return "e_cmdMustTargetLightUnits";
        case CmdError::CantTargetLightUnits: return "e_cmdCantTargetLightUnits";
        case CmdError::MustTargetArmoredUnits: return "e_cmdMustTargetArmoredUnits";
        case CmdError::CantTargetArmoredUnits: return "e_cmdCantTargetArmoredUnits";
        case CmdError::MustTargetBiologicalUnits: return "e_cmdMustTargetBiologicalUnits";
        case CmdError::CantTargetBiologicalUnits: return "e_cmdCantTargetBiologicalUnits";
        case CmdError::MustTargetMechanicalUnits: return "e_cmdMustTargetMechanicalUnits";
        case CmdError::CantTargetMechanicalUnits: return "e_cmdCantTargetMechanicalUnits";
        case CmdError::MustTargetRoboticUnits: return "e_cmdMustTargetRoboticUnits";
        case CmdError::CantTargetRoboticUnits: return "e_cmdCantTargetRoboticUnits";
        case CmdError::MustTargetPsionicUnits: return "e_cmdMustTargetPsionicUnits";
        case CmdError::CantTargetPsionicUnits: return "e_cmdCantTargetPsionicUnits";
        case CmdError::MustTargetMassiveUnits: return "e_cmdMustTargetMassiveUnits";
        case CmdError::CantTargetMassiveUnits: return "e_cmdCantTargetMassiveUnits";
        case CmdError::MustTargetHeroicUnits: return "e_cmdMustTargetHeroicUnits";
        case CmdError::CantTargetHeroicUnits: return "e_cmdCantTargetHeroicUnits";
        case CmdError::TargetIsTooClose:
        case CmdError::None: break;
    }
    return "";
}

}
