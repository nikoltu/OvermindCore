#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omc::app {

// A replay or saved game the installed game wrote into the player's own game folder
// (Documents/<game>/Accounts/<id>/<region>/Replays or Saves). Listed read only: this client never writes there and
// cannot play these files yet. OMC_SC2_FOLDER names another game folder; OMC_PLAYER_FILES_OLD turns the listing off, OMC_SAVE_DETAILS_OLD leaves out what a save says about itself.
struct PlayerFile {
    std::string path;
    std::string name;      // file name without extension
    std::string kind;      // first folder below Replays/Saves: Campaign, Challenge, Multiplayer (empty at the top)
    std::string players;   // "Name (Race) vs Name (Race)" for a replay
    std::string map;       // map title when the file holds one
    std::string date;      // "YYYY-MM-DD HH:MM", the file's last write
    long long seconds = 0; // play time when the file holds it
    std::string title;     // the save's own title (mission name)
    std::string difficulty;
    std::string image;     // game path of the picture a save shows in its details
    std::string version;   // game version the file was written by, "5.0.16.97563"
    bool old_build = false;
};

const std::vector<PlayerFile>& player_files(bool saves);
std::uint32_t player_files_changes();
void wait_player_files(bool saves);

void rescan_player_files();
void rescan_player_files(bool saves);

}  // namespace omc::app
