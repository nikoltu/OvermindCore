#include "omc/render/gpu_ledger.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <list>
#include <map>
#include <mutex>
#include <utility>

#include "omc/render/texture_decode.hpp"

namespace omc::render {

namespace {

struct Ledger {
    std::mutex lock;
    std::list<GpuThing> things;
    std::array<std::uint64_t, std::size_t(GpuUse::Count)> peak{};
    std::array<std::uint64_t, std::size_t(GpuUse::Count)> now{};
};

std::shared_ptr<Ledger> ledger() {
    static auto* made = new std::shared_ptr<Ledger>(std::make_shared<Ledger>());
    return *made;
}

std::atomic<int>& forced() {
    static std::atomic<int> v{-1};
    return v;
}

const std::string*& name_now() {
    static thread_local const std::string* name = nullptr;
    return name;
}

const char*& how_now() {
    static thread_local const char* how = nullptr;
    return how;
}

const char* use_name(GpuUse use) {
    static const char* const names[] = {"pictures of models", "ground", "targets", "shadow maps", "meshes", "staging", "other"};
    return names[std::size_t(use)];
}

std::string format_name(VkFormat f) {
    switch (f) {
        case VK_FORMAT_R8G8B8A8_UNORM: return "RGBA8";
        case VK_FORMAT_R8G8B8A8_SRGB: return "RGBA8 srgb";
        case VK_FORMAT_B8G8R8A8_UNORM: return "BGRA8";
        case VK_FORMAT_B8G8R8A8_SRGB: return "BGRA8 srgb";
        case VK_FORMAT_R8_UNORM: return "R8";
        case VK_FORMAT_R16G16B16A16_SFLOAT: return "RGBA16F";
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return "R11G11B10F";
        case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: return "BC1";
        case VK_FORMAT_BC1_RGBA_SRGB_BLOCK: return "BC1 srgb";
        case VK_FORMAT_BC2_UNORM_BLOCK: return "BC2";
        case VK_FORMAT_BC2_SRGB_BLOCK: return "BC2 srgb";
        case VK_FORMAT_BC3_UNORM_BLOCK: return "BC3";
        case VK_FORMAT_BC3_SRGB_BLOCK: return "BC3 srgb";
        case VK_FORMAT_BC4_UNORM_BLOCK: return "BC4";
        case VK_FORMAT_BC5_UNORM_BLOCK: return "BC5";
        case VK_FORMAT_D16_UNORM: return "D16";
        case VK_FORMAT_D32_SFLOAT: return "D32F";
        case VK_FORMAT_X8_D24_UNORM_PACK32: return "D24";
        case VK_FORMAT_D24_UNORM_S8_UINT: return "D24S8";
        case VK_FORMAT_D32_SFLOAT_S8_UINT: return "D32FS8";
        default: return "format " + std::to_string(int(f));
    }
}

std::string buffer_name(std::uint32_t usage) {
    if (usage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT) return "staging";
    if (usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT) return "read back";
    if (usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) return "vertices";
    if (usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT) return "indices";
    if (usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) return "bones and records";
    if (usage & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) return "globals";
    return "buffer";
}

std::string size_name(const GpuThing& t) {
    std::string s = std::to_string(t.w) + "x" + std::to_string(t.h);
    if (t.layers > 1) s += "x" + std::to_string(t.layers);
    return s + (t.mips > 1 ? " levels " + std::to_string(t.mips) : "");
}

std::uint64_t first_level(const GpuThing& t) {
    if (t.mips < 2) return 0;
    double all = 0.0, part = 1.0;
    for (std::uint32_t i = 0; i < t.mips; ++i, part /= 4.0) all += part;
    return std::uint64_t(double(t.bytes) / all);
}

std::vector<GpuTableRow> sorted(const std::map<std::string, GpuTableRow>& from) {
    std::vector<GpuTableRow> out;
    for (const auto& [key, row] : from) out.push_back(row);
    std::stable_sort(out.begin(), out.end(), [](const GpuTableRow& a, const GpuTableRow& b) { return a.bytes > b.bytes; });
    return out;
}

void add(std::map<std::string, GpuTableRow>& to, const std::string& kind, std::uint64_t bytes) {
    GpuTableRow& r = to[kind];
    r.kind = kind;
    ++r.count;
    r.bytes += bytes;
}

double mb(std::uint64_t bytes) { return double(bytes) / 1048576.0; }

void put(std::string& s, const char* title, const std::vector<GpuTableRow>& rows, std::size_t most) {
    char buf[96];
    s += std::string("[gputable] ") + title + "\n";
    GpuTableRow rest;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (i >= most) {
            rest.count += rows[i].count;
            rest.bytes += rows[i].bytes;
            continue;
        }
        std::snprintf(buf, sizeof buf, "[gputable] %10.2f MB %6zu  ", mb(rows[i].bytes), rows[i].count);
        s += buf + rows[i].kind + "\n";
    }
    if (!rest.count) return;
    std::snprintf(buf, sizeof buf, "[gputable] %10.2f MB %6zu  all others\n", mb(rest.bytes), rest.count);
    s += buf;
}

}

const char* gpu_table_switch() {
    static const char* const v = std::getenv("OMC_GPU_TABLE");
    return v;
}

bool gpu_table_on() {
    const int f = forced().load(std::memory_order_relaxed);
    return f >= 0 ? f != 0 : gpu_table_switch() != nullptr;
}

void gpu_table_force(bool on) { forced() = on ? 1 : 0; }

GpuNote gpu_note(GpuThing thing) {
    if (!gpu_table_on()) return {};
    if (name_now()) thing.name = *name_now();
    if (how_now()) thing.how = how_now();
    const std::shared_ptr<Ledger> to = ledger();
    const std::size_t use = std::size_t(thing.use);
    const std::lock_guard<std::mutex> hold(to->lock);
    to->now[use] += thing.bytes;
    to->peak[use] = std::max(to->peak[use], to->now[use]);
    to->things.push_front(std::move(thing));
    const auto it = to->things.begin();
    return {std::shared_ptr<void>(static_cast<void*>(&*it), [to, it](void*) {
        const std::lock_guard<std::mutex> again(to->lock);
        to->now[std::size_t(it->use)] -= it->bytes;
        to->things.erase(it);
    })};
}

GpuNameScope::GpuNameScope(const std::string& name) : before(name_now()) { name_now() = &name; }
GpuNameScope::~GpuNameScope() { name_now() = before; }
GpuHowScope::GpuHowScope(const char* how) : before(how_now()) { how_now() = how; }
GpuHowScope::~GpuHowScope() { how_now() = before; }

GpuTable gpu_table() {
    GpuTable t;
    std::map<std::string, GpuTableRow> uses, pictures, buffers, named;
    std::map<std::string, std::uint64_t> smallest;
    const std::shared_ptr<Ledger> from = ledger();
    const std::lock_guard<std::mutex> hold(from->lock);
    for (const GpuThing& g : from->things) {
        t.bytes += g.bytes;
        add(uses, use_name(g.use), g.bytes);
        if (!g.picture) {
            add(buffers, buffer_name(g.usage), g.bytes);
            continue;
        }
        add(pictures, std::string(use_name(g.use)) + ", " + format_name(g.format) + " " + size_name(g) + (g.how.empty() ? "" : ", " + g.how), g.bytes);
        if (g.use != GpuUse::Textures && g.use != GpuUse::Terrain) continue;
        t.top_level_bytes += first_level(g);
        if (g.name.empty()) continue;
        const std::string key = g.name + ", " + format_name(g.format) + " " + size_name(g) + (g.how.empty() ? "" : ", " + g.how);
        add(named, key, g.bytes);
        const auto [low, fresh] = smallest.emplace(key, g.bytes);
        if (!fresh) low->second = std::min(low->second, g.bytes);
    }
    for (auto& [kind, row] : uses)
        for (std::size_t i = 0; i < std::size_t(GpuUse::Count); ++i)
            if (kind == use_name(GpuUse(i))) {
                char buf[48];
                std::snprintf(buf, sizeof buf, ", most so far %.2f MB", mb(from->peak[i]));
                row.kind += buf;
            }
    t.uses = sorted(uses);
    t.pictures = sorted(pictures);
    t.buffers = sorted(buffers);
    t.largest = sorted(named);
    for (const GpuTableRow& r : t.largest)
        if (r.count > 1) {
            t.repeated.push_back(r);
            t.repeated_bytes += r.bytes - smallest[r.kind];
        }
    return t;
}

std::string gpu_table_text(const GpuTable& t, std::uint64_t allocated) {
    char buf[200];
    std::snprintf(buf, sizeof buf, "[gputable] held %.2f MB, taken from the driver %.2f MB, largest levels of pictures %.2f MB, second copies of pictures %.2f MB\n", mb(t.bytes),
                  mb(allocated), mb(t.top_level_bytes), mb(t.repeated_bytes));
    std::string s = buf;
    put(s, "by use", t.uses, 99);
    put(s, "buffers", t.buffers, 99);
    put(s, "pictures by use, format and size", t.pictures, 60);
    put(s, "pictures by name, the largest", t.largest, 40);
    put(s, "pictures held more than once", t.repeated, 40);
    return s;
}

void report_gpu_table(VkPhysicalDevice pd, std::uint64_t main_memory) {
    if (!gpu_table_on()) return;
    static std::mutex lock;
    static std::chrono::steady_clock::time_point last{};
    static std::uint64_t shown = 0;
    const std::lock_guard<std::mutex> hold(lock);
    const auto now = std::chrono::steady_clock::now();
    const bool first = last.time_since_epoch().count() == 0;
    if (!first && now - last < std::chrono::seconds(5)) return;
    const std::uint64_t taken = std::uint64_t(gpu_alloc_bytes()[0] + gpu_alloc_bytes()[1]);
    const std::uint64_t apart = taken > shown ? taken - shown : shown - taken;
    if (!first && apart < (16u << 20)) return;
    last = now;
    shown = taken;
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    std::string s = gpu_table_text(gpu_table(), taken);
    char buf[160];
    TextureDecodePool* pool = TextureDecodePool::existing();
    std::snprintf(buf, sizeof buf, "[gputable] main memory: read pictures waiting %.2f MB (%zu), staging on its way %.2f MB\n", mb(pool ? pool->bytes() : 0), pool ? pool->size() : 0,
                  mb(main_memory));
    s += buf;
    const char* to = gpu_table_switch();
    std::FILE* f = to && std::strcmp(to, "1") != 0 ? std::fopen(to, "a") : nullptr;
    std::fputs(s.c_str(), f ? f : stderr);
    if (f) std::fclose(f);
    else std::fflush(stderr);
}

}
