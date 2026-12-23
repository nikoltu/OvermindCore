#include "omc/casc/blte.hpp"

#include <cstdlib>
#include <exception>
#include <stdexcept>

#include "omc/core/byte_reader.hpp"
#include "omc/core/inflate.hpp"
#include "omc/core/par_rows.hpp"

namespace omc::casc {

using core::ByteReader;

namespace {

struct Chunk {
    uint32_t comp_size;
    uint32_t decomp_size;
};

void decode_chunk(const uint8_t* body_with_mode, size_t comp_size,
                  std::vector<uint8_t>& out) {
    if (comp_size == 0) throw std::runtime_error("blte: zero-length chunk");
    uint8_t mode = body_with_mode[0];
    const uint8_t* body = body_with_mode + 1;
    size_t body_len = comp_size - 1;
    switch (mode) {
        case 'N':
            out.insert(out.end(), body, body + body_len);
            break;
        case 'Z': {
            if (body_len >= 2 && body_len < 6 && (body[1] & 0x20)) throw std::runtime_error("blte: truncated zlib header");
            auto d = core::zlib_inflate(body, body_len);
            out.insert(out.end(), d.begin(), d.end());
            break;
        }
        case 'F': {
            static thread_local int blte_depth = 0;
            if (blte_depth >= 16) throw std::runtime_error("blte: nested deeper than 16");
            ++blte_depth;
            std::vector<uint8_t> d;
            try { d = blte_decode(body, body_len); } catch (...) { --blte_depth; throw; }
            --blte_depth;
            out.insert(out.end(), d.begin(), d.end());
            break;
        }
        case 'E':
            throw BlteEncrypted{out};
        default:
            throw std::runtime_error("blte: unknown chunk mode");
    }
}

constexpr size_t kParallelBytes = 1u << 20;

bool plain_chunks(const uint8_t* data, size_t size, size_t p, const std::vector<Chunk>& chunks) {
    if (chunks.size() < 2 || size < kParallelBytes || std::getenv("OMC_CASC_SERIAL_OLD")) return false;
    for (const Chunk& c : chunks) {
        if (c.comp_size == 0 || p > size || c.comp_size > size - p) return false;
        if (data[p] != 'N' && data[p] != 'Z') return false;
        p += c.comp_size;
    }
    return true;
}

std::vector<uint8_t> decode_together(const uint8_t* data, size_t p, const std::vector<Chunk>& chunks) {
    std::vector<size_t> at(chunks.size());
    for (size_t i = 0; i < chunks.size(); ++i) {
        at[i] = p;
        p += chunks[i].comp_size;
    }
    std::vector<std::vector<uint8_t>> parts(chunks.size());
    std::vector<std::exception_ptr> errors(chunks.size());
    core::RowPool::instance().run(0, int(chunks.size()), 1, [&](int a, int b) {
        for (size_t i = size_t(a); i < size_t(b); ++i) try {
                decode_chunk(data + at[i], chunks[i].comp_size, parts[i]);
            } catch (...) {
                errors[i] = std::current_exception();
            }
    });
    for (const std::exception_ptr& e : errors)
        if (e) std::rethrow_exception(e);
    size_t total = 0;
    for (const auto& part : parts) total += part.size();
    std::vector<uint8_t> out;
    out.reserve(total);
    for (auto& part : parts) {
        out.insert(out.end(), part.begin(), part.end());
        std::vector<uint8_t>().swap(part);
    }
    return out;
}

}

std::vector<uint8_t> blte_decode(const uint8_t* data, size_t size) {
    ByteReader r(data, size);
    if (size < 8 || r.u8() != 'B' || r.u8() != 'L' || r.u8() != 'T' ||
        r.u8() != 'E')
        throw std::runtime_error("blte: bad magic");
    uint32_t header_size = r.u32be();

    std::vector<Chunk> chunks;
    size_t data_start;
    if (header_size > 0) {
        r.u8();
        uint32_t count = r.u24be();
        if (count > r.remaining() / 24) throw std::runtime_error("blte: chunk table does not fit");
        chunks.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            Chunk c;
            c.comp_size = r.u32be();
            c.decomp_size = r.u32be();
            r.skip(16);
            chunks.push_back(c);
        }
        data_start = header_size;
    } else {
        chunks.push_back({uint32_t(size - 8), 0});
        data_start = 8;
    }

    if (plain_chunks(data, size, data_start, chunks)) return decode_together(data, data_start, chunks);

    std::vector<uint8_t> out;
    size_t p = data_start;
    for (const Chunk& c : chunks) {
        if (p + c.comp_size > size) throw std::runtime_error("blte: chunk overrun");
        decode_chunk(data + p, c.comp_size, out);
        p += c.comp_size;
    }
    return out;
}

std::vector<uint8_t> blte_decode(const std::vector<uint8_t>& data) {
    return blte_decode(data.data(), data.size());
}

}
