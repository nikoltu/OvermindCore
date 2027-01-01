#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "frame_scratch.hpp"
#include "gpu_context.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/vk_helpers.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::render {

struct DecodedTexture;
struct SurfacePicture;

using TakenPictures = std::unordered_map<std::string, std::shared_ptr<DecodedTexture>>;

struct PictureSlice {
    std::function<bool()> spent;
    TakenPictures& taken;
    bool decoded_only = true;
    bool missing = false;
};

struct TextureCache {
    const casc::Storage* storage = nullptr;
    std::string texture_root;
    std::uint32_t max_dim = 0;
    bool halve = false;
    int top_off = 0;

    int white = 0, normal_flat = 1, emissive_none = 2, specular_none = 3, clear = 4;
    int cloak_tile = -1;

    std::vector<Image> pictures;
    std::vector<std::size_t> sizes;
    std::vector<int> free_slots;
    std::vector<std::uint64_t> used;
    std::uint64_t round = 0;
    std::size_t total_bytes = 0;
    std::unordered_map<std::string, int> index;
    std::map<std::pair<std::uint64_t, const void*>, int> inline_index;
    std::set<int> env_spheres;

    struct Moving {
        int idx = 0;
        std::uint64_t model = 0;
        std::string layer;
        int channel = -1;
        bool srgb = false;
        std::uint64_t serial = 0;
    };
    std::vector<Moving> moving;
    struct PagesOwner {
        PagesOwner() = default;
        ~PagesOwner();
        PagesOwner(const PagesOwner&) = delete;
        PagesOwner& operator=(const PagesOwner&) = delete;
    };
    PagesOwner pages_owner;
    int moving_slot(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, const formats::M3Layer& layer, bool srgb);
    void show_moving(const GpuContext& gpu, UploadQueue& uploads, const std::vector<SurfacePicture>& shown);

    int batch_depth = 0;
    VkCommandBuffer batch_cb = VK_NULL_HANDLE;
    std::vector<Buffer> batch_keep;
    std::size_t batch_keep_bytes = 0;
    TakenPictures batch_taken;
    PictureSlice* slice = nullptr;
    std::set<std::string> batch_shared_keys;

    void create_defaults(const GpuContext& gpu, UploadQueue& uploads, FrameSlots& slots);
    int upload(const GpuContext& gpu, UploadQueue& uploads, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& rgba, bool srgb = false);
    int upload_decoded(const GpuContext& gpu, UploadQueue& uploads, const DecodedTexture& d, bool srgb, const VkComponentMapping* view = nullptr);
    int resolve(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material, const char* usage, int def);
    int resolve_env(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material);
    void touch(int idx) {
        if (idx < 0) return;
        if (used.size() < pictures.size()) used.resize(pictures.size(), round);
        used[std::size_t(idx)] = round;
    }
    bool preload(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, std::size_t byte_budget, PictureSlice* slice = nullptr);

    void begin_batch() { ++batch_depth; }
    void end_batch(const GpuContext& gpu, UploadQueue& uploads);
    void drop(FrameRing& frames, FrameSlots& slots, const std::set<int>& dead);
    void bind_cloak_tile(const GpuContext& gpu, FrameSlot& slot, int idx);

private:
    int find(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material, const char* usage, int def);
    int find_env(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material);
    static void write_whole(VkCommandBuffer cb, VkImage image, VkBuffer from, VkImageLayout before);
    int keep(const GpuContext& gpu, UploadQueue& uploads, Image&& img, Buffer&& stg, std::size_t staged, std::size_t bytes, const std::function<void(VkCommandBuffer)>& fill);
    void flush_batch(const GpuContext& gpu, UploadQueue& uploads);
    std::shared_ptr<DecodedTexture> take_decoded(const std::string& key);
    bool left_for_later() { return slice && slice->decoded_only && (slice->missing = true); }
    void keep_decoded(const std::string& key, const std::shared_ptr<DecodedTexture>& d);
};

}
