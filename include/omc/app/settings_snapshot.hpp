#pragma once
#include <map>
#include <string>
#include <vector>

namespace omc::app {

class ShellSettings;

bool settings_cancel_old();

class SettingsSnapshot {
public:
    bool open() const { return open_; }
    void take(const ShellSettings& settings, const std::vector<std::string>& keys);
    void note(const ShellSettings& settings, const std::string& key);
    bool restore(ShellSettings& settings) const;
    void close();

private:
    bool open_ = false;
    std::map<std::string, std::string> was_;
};

}
