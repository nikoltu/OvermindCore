#include <algorithm>
#include <cmath>
#include <cstdio>

#include "omc/campaign/mission_script.hpp"
#include "omc/script/script_math.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

std::string format_time(const std::string& format, std::int64_t secs) {
    secs = std::max<std::int64_t>(0, secs);
    const std::int64_t h = secs / 3600, m = secs / 60 % 60, s = secs % 60;
    auto two = [](std::int64_t v) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "%02lld", static_cast<long long>(v));
        return std::string(buf);
    };
    std::string out;
    for (std::size_t i = 0; i < format.size();) {
        const std::size_t end = format[i] == '<' ? format.find('>', i) : std::string::npos;
        if (end == std::string::npos) {
            out += format[i++];
            continue;
        }
        const std::string tag = format.substr(i + 1, end - i - 1);
        if (tag == "hour/") out += std::to_string(h % 24);
        else if (tag == "hour2/") out += two(h % 24);
        else if (tag == "hourtotal/") out += std::to_string(h);
        else if (tag == "min/") out += std::to_string(m);
        else if (tag == "min2/") out += two(m);
        else if (tag == "mintotal/") out += std::to_string(secs / 60);
        else if (tag == "sec/") out += std::to_string(s);
        else if (tag == "sec2/") out += two(s);
        else if (tag == "sectotal/") out += std::to_string(secs);
        else out.append(format, i, end - i + 1);
        i = end + 1;
    }
    return out;
}

constexpr const char* kNoEffectPrefixes[] = {"Preload",     "GameTimeOfDay", "Achievement", "HelpPanel", "GameCheat",
                                             "TechTreeUnitHelp"};
constexpr const char* kNoEffectNames[] = {"MovieStartRecording", "MovieStopRecording", "TriggerDebugOutput"};

}

void MissionScript::bind_text_natives() {
    script::Vm& vm = rt_.vm();

    vm.bind_since(script::kRunVersion, "TextReplaceWord", [this](NativeCall& c) {
        return rt_.vm().call_native("StringReplaceWord", {c.args[0], c.args[1], c.args[2], c.args[3], c.args[4]});
    });
    vm.bind_since(script::kRunVersion, "TextTimeFormat", [](NativeCall& c) { return Value::of_string(format_time(c.s(0), c.i(1))); });
    vm.bind_since(script::kRunVersion, "TextExpressionSetToken", [this](NativeCall& c) {
        natives_.expression_tokens[{c.s(0), c.s(1)}] = c.s(2);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "TextExpressionAssemble", [this](NativeCall& c) {
        const std::string* found = rt_.external(c.s(0));
        std::string out = found ? *found : c.s(0);
        for (const auto& [key, value] : natives_.expression_tokens) {
            if (key.first != c.s(0)) continue;
            const std::string mark = "~" + key.second + "~";
            for (std::size_t at = out.find(mark); at != std::string::npos; at = out.find(mark, at + value.size()))
                out.replace(at, mark.size(), value);
        }
        return Value::of_string(out);
    });

    if (!native_switch("OMC_TRANSMISSION_WAIT_OLD"))
        vm.bind_since(script::kRunVersion, "TransmissionWait", [this](NativeCall& c) {
            const std::int64_t id = c.i(0);
            if (id < 1 || id > std::int64_t(transmissions_.size())) return Value{};
            const std::int64_t offset = script::whole_number(std::ceil(c.f(1) * script::Vm::kTicksPerSecond));
            const std::int64_t early = script::whole_number(std::floor(std::abs(c.f(1)) * script::Vm::kTicksPerSecond));
            const std::int64_t left = transmissions_[std::size_t(id - 1)].end_tick + (native_switch("OMC_TRANSMISSION_WAIT_BEFORE_END") ? -early : offset) - rt_.vm().now();
            if (left > 0) c.wait_ticks(left);
            return Value{};
        });

    for (const script::NativeInfo& n : vm.program().natives) {
        if (vm.bound(n.name)) continue;
        bool none = false;
        for (const char* p : kNoEffectPrefixes) none = none || n.name.rfind(p, 0) == 0;
        for (const char* p : kNoEffectNames) none = none || n.name == p;
        if (none) vm.bind_since(script::kRunVersion, n.name, [](NativeCall&) { return Value{}; });
    }
}

}
