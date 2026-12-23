#include "omc/app/settings_snapshot.hpp"

#include <cstdlib>

#include "omc/app/shell_ui.hpp"

namespace omc::app {

bool settings_cancel_old() {
    static const bool old = std::getenv("OMC_SETTINGS_CANCEL_OLD") != nullptr;
    return old;
}

void SettingsSnapshot::take(const ShellSettings& settings, const std::vector<std::string>& keys) {
    was_.clear();
    open_ = true;
    for (const std::string& k : keys) was_[k] = settings_cancel_old() ? settings.get(k) : settings.stored(k);
}

void SettingsSnapshot::note(const ShellSettings& settings, const std::string& key) {
    if (open_ && !settings_cancel_old() && !was_.count(key)) was_[key] = settings.stored(key);
}

bool SettingsSnapshot::restore(ShellSettings& settings) const {
    bool ok = true;
    for (const auto& kv : was_)
        if ((settings_cancel_old() ? settings.get(kv.first) : settings.stored(kv.first)) != kv.second) ok = settings.set(kv.first, kv.second) && ok;
    return ok;
}

void SettingsSnapshot::close() {
    open_ = false;
    was_.clear();
}

}
