#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "omc/app/background_list.hpp"

namespace omc::app {

struct RecordingHead {
    bool ok = false;
    std::string map_id;
    std::vector<std::int32_t> races, controllers, teams, colours;
    std::vector<std::string> names;
    long long ticks = 0;
    std::string reason;
    bool mission = false;
    bool map_missing = false;
    std::int32_t difficulty = 0;
    std::string version;
};

struct RecordingFile {
    std::string path, name, date;
    bool automatic = false;
    std::filesystem::file_time_type time{};
    std::uintmax_t size = 0;
    RecordingHead head;

    bool same(const RecordingFile& o) const { return path == o.path && time == o.time && size == o.size; }
};

RecordingHead read_recording_head(const std::string& path);

BackgroundList<RecordingFile>::Scan recording_scan(std::string dir, std::string automatic_dir, bool by_date,
                                                   std::string (*date)(const std::filesystem::path&, const std::string&));

template <class Row>
int kept_row(const std::vector<Row>& rows, int sel, const std::string& path) {
    if (sel < 0) return -1;
    if (sel < int(rows.size()) && (path.empty() || rows[std::size_t(sel)].path == path)) return sel;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (!path.empty() && rows[i].path == path) return int(i);
    return -1;
}

template <class Row>
std::string row_path(const std::vector<Row>& rows, int sel) {
    return sel >= 0 && sel < int(rows.size()) ? rows[std::size_t(sel)].path : std::string();
}

}
