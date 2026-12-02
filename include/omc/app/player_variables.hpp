#pragma once

#include <string>

namespace omc::app {

// The player's own settings file of the installed game (Documents/<game>/Variables.txt), read only. The Options pages
// take the first value of a control from it when the client has no value of its own. Missing file: no values.
// OMC_SC2_VARIABLES names another file; OMC_OPTIONS_VARIABLES_OLD turns the lookup off.
class PlayerVariables {
public:
    static void set_install_name(const std::string& name);
    static bool switched_off();
    static std::string game_folder();
    static std::string get(const std::string& key);
    static bool get_bool(const std::string& key, bool dflt);
    static int get_int(const std::string& key, int dflt);
    static bool iequals(const std::string& a, const std::string& b);
    static std::string lower_case(const std::string& s);
};

}  // namespace omc::app
