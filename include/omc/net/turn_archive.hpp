#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "omc/core/sha256.hpp"
#include "omc/net/turn_scheduler.hpp"

namespace omc::net {

inline constexpr uint32_t kArchiveBlockTurns = 256;

using ArchiveKey = std::array<uint8_t, 16>;

std::vector<uint8_t> pack_bytes(const std::vector<uint8_t>& raw);
bool unpack_bytes(const std::vector<uint8_t>& packed, std::size_t raw_size, std::vector<uint8_t>& out);

struct ArchivedTurn {
    Turn turn;
    bool hashed = false;
    uint64_t hash = 0;
};

struct ArchiveBlock {
    uint32_t first = 0;
    uint32_t turns = 0;
    uint32_t raw_size = 0;
    std::vector<uint8_t> packed;
    core::Sha256Digest digest{};
};

std::vector<uint8_t> encode_block(const ArchiveBlock& b);
bool decode_block(const std::vector<uint8_t>& bytes, ArchiveBlock& out);

core::Sha256Digest archive_root(const ArchiveKey& game);
ArchiveBlock pack_block(const core::Sha256Digest& previous, const ArchivedTurn* turns, std::size_t count);

class TurnArchive {
public:
    explicit TurnArchive(const ArchiveKey& game) : head_(archive_root(game)) {}

    bool append(const Turn& t);
    bool set_hash(uint32_t turn, uint64_t hash);
    bool hash_at(uint32_t turn, uint64_t& out) const;
    bool newest_hash(uint32_t& turn, uint64_t& out) const;

    uint32_t next_turn() const { return uint32_t(hashes_.size()); }
    const std::vector<ArchiveBlock>& blocks() const { return blocks_; }
    std::vector<ArchiveBlock> tail() const;
    std::size_t packed_bytes() const;

private:
    struct HashEntry {
        uint64_t hash = 0;
        bool known = false;
    };
    void seal();

    core::Sha256Digest head_;
    std::vector<ArchiveBlock> blocks_;
    std::vector<ArchivedTurn> open_;
    std::vector<HashEntry> hashes_;
};

class ArchiveReader {
public:
    explicit ArchiveReader(const ArchiveKey& game) : head_(archive_root(game)) {}

    bool add(const ArchiveBlock& b, std::vector<ArchivedTurn>& out) { return link(b) && open(b, out); }
    bool link(const ArchiveBlock& b);
    bool open(const ArchiveBlock& b, std::vector<ArchivedTurn>& out);
    uint32_t next_turn() const { return next_; }
    const core::Sha256Digest& head() const { return head_; }
    const std::string& error() const { return error_; }

private:
    bool refuse(const char* why);

    core::Sha256Digest head_;
    uint32_t next_ = 0;
    std::string error_;
};

}
