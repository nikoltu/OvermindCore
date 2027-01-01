#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"

namespace omc::app {

struct CreditEntry {
    enum class Kind : std::uint8_t { Text, Background, Fading };
    Kind kind = Kind::Text;
    std::string look;
    std::string text;
    std::string texture;
    int fade_ms = 0;
    double offset = 0.0;
};

std::vector<CreditEntry> read_credits(const std::vector<std::uint8_t>& xml);

class CreditsRoll {
public:
    static constexpr float kUnitsPerSecond = 80.0f;
    static constexpr float kPage = 1200.0f;
    static constexpr float kBar = 120.0f;
    static constexpr float kSpeedStep = 2.0f;
    static constexpr float kSlowest = 0.25f, kFastest = 8.0f;

    void start(std::vector<CreditEntry> entries, std::vector<float> heights);
    void advance(float ms);
    void play() { paused_ = false; }
    void pause() { paused_ = true; }
    void faster();
    void slower();
    bool paused() const { return paused_; }
    float pace() const { return pace_; }
    bool finished() const;
    const std::vector<CreditEntry>& entries() const { return entries_; }
    float top(std::size_t entry) const;
    float height(std::size_t entry) const { return heights_[entry]; }
    float seen(std::size_t entry) const;
    std::string backdrop() const;

private:
    std::vector<CreditEntry> entries_;
    std::vector<float> heights_, at_;
    float length_ = 0.0f, pace_ = 1.0f;
    double position_ = 0.0;
    bool paused_ = false;
};

class CreditsView {
public:
    void open(RetailGlue& glue);
    CreditsRoll& roll() { return roll_; }
    bool press(RetailGlue& glue, std::uint32_t w, std::uint32_t h, float x, float y);
    void paint(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);

private:
    struct Look {
        std::string style, picture;
        float width = 0.0f, height = 0.0f;
    };
    static Look look_of(const RetailGlue& glue, const std::string& name);
    void paint_backdrop(RetailGlue& glue, std::uint32_t w, std::uint32_t h);
    CreditsRoll roll_;
    std::vector<Look> looks_;
    std::vector<std::vector<std::string>> lines_;
    std::vector<std::uint8_t> under_;
    std::string under_name_;
    std::uint32_t under_w_ = 0, under_h_ = 0;
};

}
