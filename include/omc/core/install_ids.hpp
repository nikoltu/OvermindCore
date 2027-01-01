#pragma once

namespace omc::app::install_ids {

inline constexpr const char* kDataFolder = "SC2Data";
inline constexpr const char* kDataDir = "SC2Data/data";
inline constexpr const char* kConfigDir = "SC2Data/config";
inline constexpr const char* kBuildInfoFile = ".build.info";
inline constexpr const char* kBuildProduct = "SC2";
inline constexpr const char* kMapExtension = ".SC2Map";
inline constexpr const char* kReplayExtension = ".SC2Replay";
inline constexpr const char* kLayoutExtension = ".SC2Layout";
inline constexpr const char* kModExtension = ".sc2mod";
inline constexpr const char* kCampaignExtension = ".sc2campaign";
inline constexpr const char* kStoryPackage = "story.sc2campaign";
inline constexpr const char* kDataPackage = "base.sc2data";
inline constexpr const char* kAssetPackage = "base.sc2assets";
inline constexpr const char* kLocalePackage = "enus.sc2data";
inline constexpr const char* kOnlineMapExtension = ".s2ma";
inline constexpr const char* kCampaignBank = "TCampaign";
inline constexpr const char* kCampaignStage = "StoryStage";
inline constexpr const char* kCampaignMisc = "StoryMisc";
inline constexpr const char* kMiscDifficulty = "0";
inline constexpr const char* kStageIsReplay = "0";
inline constexpr const char* kStageLastMap = "2";
inline constexpr const char* kStageLastMission = "4";
inline constexpr const char* kStageLastMissionWon = "5";
inline constexpr const char* kStageLastMissionReplay = "6";
inline constexpr const char* kStageLastWonMission = "7";
inline constexpr const char* kTrackStartup = "Music_LibertyStartup";
inline constexpr const char* kTrackMenu = "Music_LibertyIntro";
inline constexpr const char* kTrackVictoryHead = "MusicVictory_";
inline constexpr const char* kSoundAlertHead = "Alert_";
inline constexpr const char* kSoundPanelChange = "UI_BnetPanelTransition";
inline constexpr const char* kSoundCampaignEnter = "C_UI_CampaignPanel_Whoosh";
inline constexpr const char* kSoundWindowOpen = "UI_BnetWindowOpen";
inline constexpr const char* kSoundWindowClose = "UI_BnetCloseWindow";
inline constexpr const char* kSoundHover = "UI_HoverTick";
inline constexpr const char* kSoundButton = "UI_ActionButtonSelect";
inline constexpr const char* kSoundCheck = "UI_CheckboxSelect";
inline constexpr const char* kSoundRow = "UI_FileSelectionSelect";
inline constexpr const char* kSoundMenuOpen = "UI_DropdownSelect";
inline constexpr const char* kSoundMenuClose = "UI_DropdownClose";
inline constexpr const char* kSoundMenuPick = "UI_DropdownListSelect";
inline constexpr const char* kSoundPlanet = "UI_MissionScreen_SelectPlanet";
inline constexpr const char* kSoundTroopPick = "UI_MercenaryBriefcase_SelectMerc";
inline constexpr const char* kSoundTroopHire = "UI_MercenaryBriefcase_HireMerc";
inline constexpr const char* kSoundResearchPick = "UI_BnetSelect01";
inline constexpr const char* kSoundPay = "UI_ResourcePickup";
inline constexpr const char* kEventSoundStop = "StopSMEventSounds";
inline constexpr const char* kCodeUnharmed = "terribleterribledamage";
inline constexpr const char* kBestTimeString = "Param/Value/lib_Camp_058AD239";
inline constexpr const char* kChallengeMapFolder = "campaigns/liberty.sc2campaign/base.sc2maps/maps/challenges/";
inline constexpr const char* kChallengeMapTail = ".sc2map/";
inline constexpr const char* kChallengeMaps[] = {"terrancombat", "protosscombat", "zergcombat", "terrancovertops", "protosspsionics",
                                                 "zerginfestation", "advancedcommand", "economy", "rushdefense"};

}
