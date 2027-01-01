#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "omc/script/program.hpp"

namespace omc::script {

struct Value;

enum class StateKind : std::uint8_t { Machine = 1, Runtime = 2, Mission = 3, Dialogs = 4, Conversations = 5, TextTags = 6, Portraits = 7, SceneAnimation = 8, Natives = 9, ConversationNodes = 10, MissionPanel = 11, NextDifficulty = 12, SavedBanks = 13, Sounds = 14, StoryView = 15, TypeAnims = 16, StoryPanels = 17, HubView = 18, MissionData = 19, Rooms = 20, Waves = 21, Ground = 22, Rebuild = 23, Town = 24, Ending = 25, Screen = 26, AiSettings = 27, AwardCounts = 28, Rest = 29, Posts = 30 };

constexpr std::uint32_t kFirstRunVersion = 3;
constexpr std::uint32_t kNativesRunVersion = 4;
constexpr std::uint32_t kTriggerRunVersion = 5;
constexpr std::uint32_t kCatalogRunVersion = 6;
constexpr std::uint32_t kRunVersion = kCatalogRunVersion;

using ProgramHash = std::array<std::uint8_t, 32>;

ProgramHash program_hash(const Program& program);

class StateWriter {
  public:
    void u8(std::uint8_t v) { body_.push_back(v); }
    void u32(std::uint32_t v);
    void u64(std::uint64_t v);
    void i32(std::int32_t v) { u32(std::uint32_t(v)); }
    void i64(std::int64_t v) { u64(std::uint64_t(v)); }
    void flag(bool v) { u8(v ? 1 : 0); }
    void bits(double v);
    void count(std::size_t n) { u32(std::uint32_t(n)); }
    void text(const std::string& s);
    void value(const Value& v);
    std::size_t open_block();
    void close_block(std::size_t at);
    void set_version(std::uint32_t v) { version_ = v; }
    std::uint32_t version() const { return version_; }

    std::vector<std::uint8_t> finish(StateKind kind, const ProgramHash& program) const;

  private:
    std::uint32_t text_id(const std::string& s);

    std::uint32_t version_ = kNativesRunVersion;
    std::vector<std::uint8_t> body_;
    std::map<std::string, std::uint32_t> ids_;
    std::vector<const std::string*> texts_;
};

class StateReader {
  public:
    void enter(StateKind part) { part_ = ok() ? part : part_; }
    StateKind part() const { return part_; }
    bool open(const std::vector<std::uint8_t>& buffer, StateKind kind, const ProgramHash& program, std::string& error);

    std::uint8_t u8();
    std::uint32_t u32();
    std::uint64_t u64();
    std::int32_t i32() { return std::int32_t(u32()); }
    std::int64_t i64() { return std::int64_t(u64()); }
    bool flag();
    double bits();
    std::size_t count(std::size_t min_bytes);
    std::string text();
    Value value();

    bool ok() const { return ok_; }
    std::uint32_t version() const { return version_; }
    void reject() { ok_ = false; }
    std::size_t position() const { return pos_; }
    bool at_end() const { return ok_ && pos_ == end_; }
    std::size_t limit(std::size_t end) { return std::exchange(end_, end); }

  private:
    bool need(std::size_t n);

    const std::uint8_t* data_ = nullptr;
    std::size_t pos_ = 0;
    std::size_t end_ = 0;
    bool ok_ = false;
    std::uint32_t version_ = 0;
    std::vector<std::shared_ptr<const std::string>> texts_;
    StateKind part_ = StateKind::Mission;
};

}
