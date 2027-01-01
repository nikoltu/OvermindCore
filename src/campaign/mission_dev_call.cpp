#include "omc/campaign/mission_script.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace omc::campaign {

std::vector<ScriptCall> parse_script_calls(const std::string& text) {
    std::vector<ScriptCall> out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find(';', at), text.size());
        std::string one = text.substr(at, end - at);
        at = end + 1;
        ScriptCall call;
        if (const std::size_t when = one.rfind('@'); when != std::string::npos) {
            call.second = std::max(0, std::atoi(one.c_str() + when + 1));
            one.resize(when);
        }
        const std::size_t open = one.find('(');
        const std::size_t close = one.rfind(')');
        call.name = one.substr(0, open);
        if (open != std::string::npos && close != std::string::npos && close > open + 1) {
            std::size_t from = open + 1;
            while (from <= close) {
                const std::size_t stop = std::min(one.find(',', from), close);
                call.args.push_back(std::strtoll(one.substr(from, stop - from).c_str(), nullptr, 10));
                from = stop + 1;
            }
        }
        if (!call.name.empty()) out.push_back(std::move(call));
    }
    return out;
}

void MissionScript::developer_calls(std::int64_t tick) {
    if (!dev_calls_read_) {
        dev_calls_read_ = true;
        const char* text = std::getenv("OMC_SCRIPT_CALL");
        if (text && *text) dev_calls_ = parse_script_calls(text);
    }
    for (std::size_t i = 0; i < dev_calls_.size();) {
        if (tick < std::int64_t(dev_calls_[i].second) * script::Vm::kTicksPerSecond) {
            ++i;
            continue;
        }
        const ScriptCall call = dev_calls_[i];
        dev_calls_.erase(dev_calls_.begin() + std::ptrdiff_t(i));
        const script::Program& program = rt_.vm().program();
        const int fn = program.find_function(call.name);
        const bool ok = fn >= 0 && program.functions[std::size_t(fn)].defined &&
                        program.functions[std::size_t(fn)].params.size() == call.args.size();
        rt_.log(ok ? "script_call" : "script_call_refused", call.name);
        if (!ok) continue;
        std::vector<script::Value> args;
        for (const std::int64_t v : call.args) args.push_back(script::Value::of_int(v));
        rt_.vm().spawn(fn, std::move(args), script::EventContext{}, 0);
    }
}

}
