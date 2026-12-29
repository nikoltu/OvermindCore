#include "omc/formats/dds.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#include "omc/core/byte_reader.hpp"

namespace omc::formats {

using core::ByteReader;

static void check_surface_dims(uint32_t w, uint32_t h, size_t off, size_t size) {
    constexpr uint32_t kMaxDim = 16384;
    if (w == 0 || h == 0 || w > kMaxDim || h > kMaxDim)
        throw std::runtime_error("dds: bad surface dimensions " + std::to_string(w) + "x" + std::to_string(h));
    if (off > size) throw std::runtime_error("dds: data offset past end of file");
}

static void check_block_surface(uint32_t w, uint32_t h, size_t blk, size_t off, size_t size) {
    constexpr size_t kMaxMissing = 64;
    check_surface_dims(w, h, off, size);
    const size_t blocks = size_t((w + 3) / 4) * ((h + 3) / 4);
    if (blocks / kMaxMissing > (size - off) / blk) throw std::runtime_error("dds: truncated surface");
}

DdsInfo dds_parse(const std::vector<uint8_t>& data) {
    if (data.size() < 128 || data[0] != 'D' || data[1] != 'D' || data[2] != 'S' ||
        data[3] != ' ')
        throw std::runtime_error("dds: bad magic");

    ByteReader r(data);
    r.seek(4);
    if (r.u32le() != 124) throw std::runtime_error("dds: bad header size");

    DdsInfo info;
    r.seek(0x0C);
    info.height = r.u32le();
    info.width = r.u32le();
    r.u32le();
    r.u32le();
    info.mip_count = r.u32le();
    if (info.mip_count == 0) info.mip_count = 1;

    r.seek(0x4C);
    r.u32le();
    uint32_t pf_flags = r.u32le();
    uint32_t fourcc = r.u32le();
    constexpr uint32_t kFourCC = 0x4;
    if (pf_flags & kFourCC) {
        char c[4] = {char(fourcc & 0xFF), char((fourcc >> 8) & 0xFF),
                     char((fourcc >> 16) & 0xFF), char((fourcc >> 24) & 0xFF)};
        info.fourcc.assign(c, 4);
    }

    info.pf_flags = pf_flags;
    r.seek(0x58);
    info.rgb_bit_count = r.u32le();
    info.r_mask = r.u32le();
    info.g_mask = r.u32le();
    info.b_mask = r.u32le();
    info.a_mask = r.u32le();

    info.data_offset = 128;
    if (info.fourcc == "DX10") {
        if (data.size() < 148) throw std::runtime_error("dds: truncated DX10 header");
        r.seek(128);
        info.dxgi_format = r.u32le();
        info.data_offset = 148;
    }
    return info;
}

namespace {
struct Rgb {
    int r, g, b;
};
static int rdiv(int v, int n) { return (2 * v + n) / (2 * n); }

static Rgb color565(uint16_t c) {
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return {(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)};
}

static uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 |
           uint32_t(p[3]) << 24;
}

static void decode_bc_chan(const uint8_t* b, int out[16]) {
    int e0 = b[0], e1 = b[1];
    int lut[8] = {e0, e1, 0, 0, 0, 0, 0, 0};
    if (e0 > e1)
        for (int k = 1; k <= 6; ++k) lut[k + 1] = rdiv((7 - k) * e0 + k * e1, 7);
    else {
        for (int k = 1; k <= 4; ++k) lut[k + 1] = rdiv((5 - k) * e0 + k * e1, 5);
        lut[6] = 0;
        lut[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= uint64_t(b[2 + i]) << (8 * i);
    for (int k = 0; k < 16; ++k) out[k] = lut[(bits >> (3 * k)) & 7];
}

static bool blocks_old() {
    static const bool old = std::getenv("OMC_DDS_BLOCKS_OLD") != nullptr;
    return old;
}

static void bc_lut(const uint8_t* b, uint32_t lut[8]) {
    const int e0 = b[0], e1 = b[1];
    lut[0] = uint32_t(e0);
    lut[1] = uint32_t(e1);
    if (e0 > e1)
        for (int k = 1; k <= 6; ++k) lut[k + 1] = uint32_t(rdiv((7 - k) * e0 + k * e1, 7));
    else {
        for (int k = 1; k <= 4; ++k) lut[k + 1] = uint32_t(rdiv((5 - k) * e0 + k * e1, 5));
        lut[6] = 0;
        lut[7] = 255;
    }
}

static uint64_t bc_bits(const uint8_t* b) {
    return uint64_t(rd32(b + 2)) | uint64_t(rd16(b + 6)) << 32;
}

static void put_pixel(uint8_t* d, uint32_t v) {
    d[0] = uint8_t(v);
    d[1] = uint8_t(v >> 8);
    d[2] = uint8_t(v >> 16);
    d[3] = uint8_t(v >> 24);
}

template <class Block>
static std::vector<uint8_t> decode_blocks(const std::vector<uint8_t>& data, size_t off, uint32_t w, uint32_t h, size_t blk, const Block& block) {
    std::vector<uint8_t> out(size_t(w) * h * 4, 0);
    const uint32_t bxn = (w + 3) / 4, byn = (h + 3) / 4;
    const size_t have = data.size() > off ? (data.size() - off) / blk : 0;
    const size_t row = size_t(w) * 4;
    const uint8_t* src = data.data() + off;
    size_t n = 0;
    for (uint32_t by = 0; by < byn; ++by)
        for (uint32_t bx = 0; bx < bxn; ++bx, ++n, src += blk) {
            if (n >= have) return out;
            uint32_t px[16];
            block(src, px);
            uint8_t* d = &out[(size_t(by) * 4 * w + size_t(bx) * 4) * 4];
            const uint32_t cols = std::min(4u, w - bx * 4), rows = std::min(4u, h - by * 4);
            for (uint32_t y = 0; y < rows; ++y, d += row)
                for (uint32_t x = 0; x < cols; ++x) put_pixel(d + x * 4, px[y * 4 + x]);
        }
    return out;
}

static void colour_palette(uint16_t c0, uint16_t c1, bool onebit, uint32_t alpha, uint32_t pal[4]) {
    const Rgb r0 = color565(c0), r1 = color565(c1);
    const auto pack = [alpha](int r, int g, int b) { return uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16 | alpha; };
    pal[0] = pack(r0.r, r0.g, r0.b);
    pal[1] = pack(r1.r, r1.g, r1.b);
    if (onebit) {
        pal[2] = pack((r0.r + r1.r) >> 1, (r0.g + r1.g) >> 1, (r0.b + r1.b) >> 1);
        pal[3] = 0;
    } else {
        pal[2] = pack(rdiv(2 * r0.r + r1.r, 3), rdiv(2 * r0.g + r1.g, 3), rdiv(2 * r0.b + r1.b, 3));
        pal[3] = pack(rdiv(r0.r + 2 * r1.r, 3), rdiv(r0.g + 2 * r1.g, 3), rdiv(r0.b + 2 * r1.b, 3));
    }
}

static std::vector<uint8_t> decode_dxt_blocks(const std::vector<uint8_t>& data, size_t off, uint32_t w, uint32_t h, int dxt) {
    if (dxt == 1)
        return decode_blocks(data, off, w, h, 8, [](const uint8_t* b, uint32_t px[16]) {
            const uint16_t c0 = rd16(b), c1 = rd16(b + 2);
            uint32_t pal[4];
            colour_palette(c0, c1, c0 <= c1, 0xFF000000u, pal);
            uint32_t idx = rd32(b + 4);
            for (int k = 0; k < 16; ++k, idx >>= 2) px[k] = pal[idx & 3];
        });
    if (dxt == 3)
        return decode_blocks(data, off, w, h, 16, [](const uint8_t* b, uint32_t px[16]) {
            uint32_t pal[4];
            colour_palette(rd16(b + 8), rd16(b + 10), false, 0, pal);
            uint64_t alpha = uint64_t(rd32(b)) | uint64_t(rd32(b + 4)) << 32;
            uint32_t idx = rd32(b + 12);
            for (int k = 0; k < 16; ++k, idx >>= 2, alpha >>= 4) px[k] = pal[idx & 3] | (uint32_t(alpha & 15) * 17) << 24;
        });
    return decode_blocks(data, off, w, h, 16, [](const uint8_t* b, uint32_t px[16]) {
        uint32_t pal[4], lut[8];
        colour_palette(rd16(b + 8), rd16(b + 10), false, 0, pal);
        bc_lut(b, lut);
        for (uint32_t& v : lut) v <<= 24;
        uint64_t bits = bc_bits(b);
        uint32_t idx = rd32(b + 12);
        for (int k = 0; k < 16; ++k, idx >>= 2, bits >>= 3) px[k] = pal[idx & 3] | lut[bits & 7];
    });
}

static uint8_t normal_third(int r, int g) {
    const double nx = r / 255.0 * 2.0 - 1.0, ny = g / 255.0 * 2.0 - 1.0;
    const double nz = std::sqrt(std::max(0.0, 1.0 - nx * nx - ny * ny));
    return uint8_t(int(std::lround((nz * 0.5 + 0.5) * 255.0)));
}

static std::vector<uint8_t> decode_bc45_blocks(const std::vector<uint8_t>& data, size_t off, uint32_t w, uint32_t h, bool two_channel) {
    if (!two_channel)
        return decode_blocks(data, off, w, h, 8, [](const uint8_t* b, uint32_t px[16]) {
            uint32_t lut[8];
            bc_lut(b, lut);
            uint64_t bits = bc_bits(b);
            for (int k = 0; k < 16; ++k, bits >>= 3) px[k] = lut[bits & 7] | 0xFF000000u;
        });
    static const std::vector<uint8_t> third = [] {
        std::vector<uint8_t> t(65536);
        for (int r = 0; r < 256; ++r)
            for (int g = 0; g < 256; ++g) t[size_t(r) * 256 + size_t(g)] = normal_third(r, g);
        return t;
    }();
    const uint8_t* blue = third.data();
    return decode_blocks(data, off, w, h, 16, [blue](const uint8_t* b, uint32_t px[16]) {
        uint32_t red[8], green[8];
        bc_lut(b, red);
        bc_lut(b + 8, green);
        uint64_t rb = bc_bits(b), gb = bc_bits(b + 8);
        for (int k = 0; k < 16; ++k, rb >>= 3, gb >>= 3) {
            const uint32_t r = red[rb & 7], g = green[gb & 7];
            px[k] = r | g << 8 | uint32_t(blue[r * 256 + g]) << 16 | 0xFF000000u;
        }
    });
}
}

std::vector<uint8_t> decode_dxt(const std::vector<uint8_t>& data, size_t off,
                                uint32_t w, uint32_t h, const std::string& fourcc) {
    int dxt;
    if (fourcc == "DXT1")
        dxt = 1;
    else if (fourcc == "DXT2" || fourcc == "DXT3")
        dxt = 3;
    else if (fourcc == "DXT4" || fourcc == "DXT5")
        dxt = 5;
    else
        throw std::runtime_error("dds: unsupported fourCC '" + fourcc +
                                 "' (decode_dxt handles only DXT1/2/3/4/5 block formats)");
    size_t blk = (dxt == 1) ? 8 : 16;
    check_block_surface(w, h, blk, off, data.size());
    if (!blocks_old()) return decode_dxt_blocks(data, off, w, h, dxt);
    std::vector<uint8_t> out(size_t(w) * h * 4, 0);
    uint32_t bxn = (w + 3) / 4, byn = (h + 3) / 4;
    size_t p = off;

    for (uint32_t by = 0; by < byn; ++by) {
        for (uint32_t bx = 0; bx < bxn; ++bx) {
            if (p + blk > data.size()) return out;
            int alpha[16];
            bool have_alpha = false;
            size_t coff = p;
            if (dxt == 5) {
                decode_bc_chan(&data[p], alpha);
                have_alpha = true;
                coff = p + 8;
            } else if (dxt == 3) {
                for (int k = 0; k < 16; ++k)
                    alpha[k] = ((data[p + (k >> 1)] >> ((k & 1) * 4)) & 0xF) * 17;
                have_alpha = true;
                coff = p + 8;
            }

            uint16_t c0 = rd16(&data[coff]), c1 = rd16(&data[coff + 2]);
            Rgb r0 = color565(c0), r1 = color565(c1);
            Rgb pal[4] = {r0, r1, {}, {}};
            bool onebit = (dxt == 1 && c0 <= c1);
            if (onebit) {
                pal[2] = {(r0.r + r1.r) >> 1, (r0.g + r1.g) >> 1, (r0.b + r1.b) >> 1};
                pal[3] = {0, 0, 0};
            } else {
                pal[2] = {rdiv(2 * r0.r + r1.r, 3), rdiv(2 * r0.g + r1.g, 3),
                          rdiv(2 * r0.b + r1.b, 3)};
                pal[3] = {rdiv(r0.r + 2 * r1.r, 3), rdiv(r0.g + 2 * r1.g, 3),
                          rdiv(r0.b + 2 * r1.b, 3)};
            }
            uint32_t idx = rd32(&data[coff + 4]);
            for (int k = 0; k < 16; ++k) {
                int ci = (idx >> (2 * k)) & 3;
                const Rgb& col = pal[ci];
                int a = (onebit && ci == 3) ? 0 : have_alpha ? alpha[k] : 255;
                uint32_t lx = bx * 4 + (k & 3), ly = by * 4 + (k >> 2);
                if (lx >= w || ly >= h) continue;
                size_t di = (size_t(ly) * w + lx) * 4;
                out[di] = uint8_t(col.r);
                out[di + 1] = uint8_t(col.g);
                out[di + 2] = uint8_t(col.b);
                out[di + 3] = uint8_t(a);
            }
            p += blk;
        }
    }
    return out;
}

std::vector<uint8_t> decode_bc45(const std::vector<uint8_t>& data, size_t off, uint32_t w,
                                 uint32_t h, bool two_channel) {
    const size_t blk = two_channel ? 16 : 8;
    check_block_surface(w, h, blk, off, data.size());
    if (!blocks_old()) return decode_bc45_blocks(data, off, w, h, two_channel);
    std::vector<uint8_t> out(size_t(w) * h * 4, 0);
    uint32_t bxn = (w + 3) / 4, byn = (h + 3) / 4;
    size_t p = off;
    for (uint32_t by = 0; by < byn; ++by) {
        for (uint32_t bx = 0; bx < bxn; ++bx) {
            if (p + blk > data.size()) return out;
            int red[16];
            decode_bc_chan(&data[p], red);
            int grn[16] = {0};
            if (two_channel) decode_bc_chan(&data[p + 8], grn);
            for (int k = 0; k < 16; ++k) {
                uint32_t lx = bx * 4 + (k & 3), ly = by * 4 + (k >> 2);
                if (lx >= w || ly >= h) continue;
                const int R = red[k], G = two_channel ? grn[k] : 0;
                int B = 0;
                if (two_channel) {
                    const double nx = R / 255.0 * 2.0 - 1.0, ny = G / 255.0 * 2.0 - 1.0;
                    const double nz = std::sqrt(std::max(0.0, 1.0 - nx * nx - ny * ny));
                    B = int(std::lround((nz * 0.5 + 0.5) * 255.0));
                }
                size_t di = (size_t(ly) * w + lx) * 4;
                out[di] = uint8_t(R);
                out[di + 1] = uint8_t(G);
                out[di + 2] = uint8_t(B);
                out[di + 3] = 255;
            }
            p += blk;
        }
    }
    return out;
}

namespace {

uint8_t expand_channel(uint32_t value, uint32_t mask) {
    if (!mask) return 0;
    int shift = 0;
    while (!((mask >> shift) & 1u)) ++shift;
    uint32_t m = mask >> shift;
    int bits = 0;
    while (m) { ++bits; m >>= 1; }
    uint32_t v = (value & mask) >> shift;
    if (bits >= 8) return uint8_t(v >> (bits - 8));
    uint32_t out = 0;
    for (int filled = 0; filled < 8; filled += bits) out = (out << bits) | v;
    return uint8_t(out >> (((8 + bits - 1) / bits) * bits - 8));
}

size_t check_uncompressed(const std::vector<uint8_t>& data, const DdsInfo& info) {
    const uint32_t bpp = info.rgb_bit_count;
    if (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
        throw std::runtime_error("dds: unsupported uncompressed bit count " + std::to_string(bpp));
    const size_t stride = size_t(bpp / 8);
    check_surface_dims(info.width, info.height, info.data_offset, data.size());
    const size_t need = size_t(info.width) * size_t(info.height) * stride;
    if (need > data.size() - info.data_offset) throw std::runtime_error("dds: truncated surface");
    return stride;
}

std::vector<uint8_t> decode_uncompressed(const std::vector<uint8_t>& data, const DdsInfo& info) {
    const size_t stride = check_uncompressed(data, info);
    constexpr uint32_t kAlphaPixels = 0x1, kLuminance = 0x20000;
    std::vector<uint8_t> out(size_t(info.width) * size_t(info.height) * 4);
    const uint8_t* src = data.data() + info.data_offset;
    for (size_t i = 0, n = size_t(info.width) * size_t(info.height); i < n; ++i) {
        uint32_t texel = 0;
        for (size_t k = 0; k < stride; ++k) texel |= uint32_t(src[i * stride + k]) << (8 * k);
        uint8_t r, g, b;
        if (info.pf_flags & kLuminance) {
            r = g = b = expand_channel(texel, info.r_mask);
        } else {
            r = expand_channel(texel, info.r_mask);
            g = expand_channel(texel, info.g_mask);
            b = expand_channel(texel, info.b_mask);
        }
        const uint8_t a = ((info.pf_flags & kAlphaPixels) && info.a_mask)
                              ? expand_channel(texel, info.a_mask)
                              : 255;
        out[i * 4] = r;
        out[i * 4 + 1] = g;
        out[i * 4 + 2] = b;
        out[i * 4 + 3] = a;
    }
    return out;
}

}

namespace {

enum class DdsForm { Plain, Bc4, Bc5, Dxt1, Dxt3, Dxt5, Named };

DdsForm dds_form(const DdsInfo& info) {
    const std::string& fc = info.fourcc;
    const uint32_t dx = info.dxgi_format;
    if (info.uncompressed()) return DdsForm::Plain;
    if (fc == "ATI2" || fc == "BC5U" || fc == "BC5S" || (fc == "DX10" && dx >= 82 && dx <= 84)) return DdsForm::Bc5;
    if (fc == "ATI1" || fc == "BC4U" || fc == "BC4S" || (fc == "DX10" && dx >= 79 && dx <= 81)) return DdsForm::Bc4;
    if (fc == "DX10") return dx >= 70 && dx <= 72 ? DdsForm::Dxt1 : dx >= 73 && dx <= 75 ? DdsForm::Dxt3 : DdsForm::Dxt5;
    return DdsForm::Named;
}

}

std::vector<uint8_t> dds_decode_rgba(const std::vector<uint8_t>& data, DdsInfo& out) {
    out = dds_parse(data);
    switch (dds_form(out)) {
        case DdsForm::Plain: return decode_uncompressed(data, out);
        case DdsForm::Bc5: return decode_bc45(data, out.data_offset, out.width, out.height, true);
        case DdsForm::Bc4: return decode_bc45(data, out.data_offset, out.width, out.height, false);
        case DdsForm::Dxt1: return decode_dxt(data, out.data_offset, out.width, out.height, "DXT1");
        case DdsForm::Dxt3: return decode_dxt(data, out.data_offset, out.width, out.height, "DXT3");
        case DdsForm::Dxt5: return decode_dxt(data, out.data_offset, out.width, out.height, "DXT5");
        case DdsForm::Named: break;
    }
    return decode_dxt(data, out.data_offset, out.width, out.height, out.fourcc);
}

DdsInfo dds_measure(const std::vector<uint8_t>& data) {
    DdsInfo info = dds_parse(data);
    const DdsForm form = dds_form(info);
    const std::string& fc = info.fourcc;
    if (form == DdsForm::Plain) check_uncompressed(data, info);
    else if (form == DdsForm::Bc4 || form == DdsForm::Dxt1 || fc == "DXT1")
        check_block_surface(info.width, info.height, 8, info.data_offset, data.size());
    else if (form != DdsForm::Named || fc == "DXT2" || fc == "DXT3" || fc == "DXT4" || fc == "DXT5")
        check_block_surface(info.width, info.height, 16, info.data_offset, data.size());
    else dds_decode_rgba(data, info);
    return info;
}

BlockPicture dds_blocks(const std::vector<uint8_t>& data) {
    const DdsInfo info = dds_measure(data);
    BlockPicture out;
    const std::string& fc = info.fourcc;
    switch (dds_form(info)) {
        case DdsForm::Plain: return out;
        case DdsForm::Bc4: out.form = BlockForm::Bc4; break;
        case DdsForm::Bc5: out.form = BlockForm::Bc5; break;
        case DdsForm::Dxt1: out.form = BlockForm::Bc1; break;
        case DdsForm::Dxt3: out.form = BlockForm::Bc2; break;
        case DdsForm::Dxt5: out.form = BlockForm::Bc3; break;
        case DdsForm::Named: out.form = fc == "DXT1" ? BlockForm::Bc1 : fc == "DXT2" || fc == "DXT3" ? BlockForm::Bc2 : BlockForm::Bc3; break;
    }
    uint32_t w = info.width, h = info.height;
    size_t at = info.data_offset;
    for (uint32_t i = 0; i < info.mip_count; ++i) {
        const size_t bytes = size_t((w + 3) / 4) * ((h + 3) / 4) * out.block_bytes();
        if (at > data.size() || bytes > data.size() - at) break;
        out.levels.push_back({w, h, at, bytes});
        if (w == 1 && h == 1) break;
        at += bytes;
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    if (out.levels.empty()) out.form = BlockForm::None;
    return out;
}

std::vector<uint8_t> decode_level(const std::vector<uint8_t>& data, const BlockPicture& picture, size_t level) {
    if (level >= picture.levels.size()) throw std::runtime_error("dds: no such level");
    const BlockLevel& l = picture.levels[level];
    switch (picture.form) {
        case BlockForm::Bc4: return decode_bc45(data, l.offset, l.width, l.height, false);
        case BlockForm::Bc5: return decode_bc45(data, l.offset, l.width, l.height, true);
        case BlockForm::Bc1: return decode_dxt(data, l.offset, l.width, l.height, "DXT1");
        case BlockForm::Bc2: return decode_dxt(data, l.offset, l.width, l.height, "DXT3");
        case BlockForm::Bc3: return decode_dxt(data, l.offset, l.width, l.height, "DXT5");
        case BlockForm::None: break;
    }
    throw std::runtime_error("dds: no blocks");
}

bool widen_bc1(const uint8_t* bc1, size_t bytes, std::vector<uint8_t>& bc3) {
    const size_t blocks = bytes / 8, start = bc3.size();
    for (size_t i = 0; i < blocks; ++i) {
        const uint8_t* b = bc1 + i * 8;
        if (rd16(b) > rd16(b + 2)) continue;
        if (rd16(b) < rd16(b + 2)) return false;
        for (uint32_t bits = rd32(b + 4), k = 0; k < 16; ++k, bits >>= 2)
            if ((bits & 3) == 3) return false;
    }
    bc3.resize(start + blocks * 16, 0);
    for (size_t i = 0; i < blocks; ++i) {
        uint8_t* o = &bc3[start + i * 16];
        o[0] = o[1] = 255;
        std::memcpy(o + 8, bc1 + i * 8, 8);
    }
    return true;
}

}
