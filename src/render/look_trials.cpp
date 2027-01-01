#include "omc/render/look_trials.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#include "look_numbers.hpp"
#include "omc/data/environment.hpp"
#include "omc/formats/png.hpp"
#include "omc/render/queue_lock.hpp"

namespace omc::render {

LookNow*& look_now() {
    static thread_local LookNow* now = nullptr;
    return now;
}

const char* look_value(const char* name, const char* usual) {
    LookNow* now = look_now();
    if (!now) return usual;
    if (std::strcmp(name, "OMC_SHOW_PART") == 0) return now->part.empty() ? nullptr : now->part.c_str();
    if (now->trial)
        for (const auto& [key, value] : now->trial->set)
            if (key == name) {
                now->heard.insert(key);
                return value.empty() ? nullptr : value.c_str();
            }
    return usual;
}

static std::vector<std::string> parts_of(const std::string& text, const char* cuts) {
    std::vector<std::string> out(1);
    for (const char c : text) {
        if (std::strchr(cuts, c)) out.emplace_back();
        else if (!std::isspace(static_cast<unsigned char>(c))) out.back() += c;
    }
    out.erase(std::remove(out.begin(), out.end(), std::string()), out.end());
    return out;
}

std::vector<LookTrial> read_look_trials(const std::string& text) {
    std::vector<LookTrial> out{{"as-it-is", {}}};
    for (const std::string& part : parts_of(text, ";\n")) {
        LookTrial t;
        for (const std::string& one : parts_of(part, "+")) {
            const std::size_t eq = one.find('=');
            t.set.emplace_back(one.substr(0, eq), eq == std::string::npos ? "1" : one.substr(eq + 1));
        }
        for (const char c : part) t.name += std::isalnum(static_cast<unsigned char>(c)) || std::strchr("_-.+", c) ? c : '-';
        out.push_back(std::move(t));
    }
    return out;
}

static const std::string& asked_text() {
    static const std::string text = OMC_ENV_ONCE("OMC_LOOK_TRIALS") ? OMC_ENV_ONCE("OMC_LOOK_TRIALS") : "";
    return text;
}

static std::filesystem::path beside(const std::string& ending) { return std::filesystem::u8path(asked_text().substr(0, asked_text().find(';')) + ending); }

bool look_trials_asked() {
    if (asked_text().empty()) return false;
    std::error_code none;
    return std::filesystem::exists(beside(".ask"), none);
}

namespace {

class LookDesk {
public:
    LookDesk(const LookDevice& gpu, SceneRenderer& scene, const LookFrame& frame)
        : gpu_(gpu), scene_(scene), frame_(frame), usual_(scene.tunables()), count_(std::size_t(scene.width()) * scene.height()) {
        check(queue_drain(gpu.dev, gpu.queue), "vkQueueWaitIdle(look trials)");
        shown_ = make_buffer(gpu.pd, gpu.dev, count_ * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
        light_ = make_buffer(gpu.pd, gpu.dev, count_ * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
        VkCommandPoolCreateInfo pi = vk_init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pi.queueFamilyIndex = gpu.family;
        VkCommandPool raw = VK_NULL_HANDLE;
        check(vkCreateCommandPool(gpu.dev, &pi, nullptr, &raw), "vkCreateCommandPool(look trials)");
        pool_ = Unique<VkCommandPool>(raw, [dev = gpu.dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
        VkCommandBufferAllocateInfo ai = vk_init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ai.commandPool = raw;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(gpu.dev, &ai, &cmd_), "vkAllocateCommandBuffers(look trials)");
    }
    ~LookDesk() {
        look_now() = nullptr;
        scene_.restore(usual_);
    }
    LookDesk(const LookDesk&) = delete;
    LookDesk& operator=(const LookDesk&) = delete;

    void draw(const LookTrial& trial, int part) {
        now_.trial = &trial;
        now_.part = part ? std::to_string(part) : std::string();
        look_now() = &now_;
        scene_.restore(usual_);
        if (frame_.env) scene_.set_environment(*frame_.env);
        VkCommandBufferBeginInfo begin = vk_init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd_, &begin), "vkBeginCommandBuffer(look trials)");
        scene_.record(cmd_, frame_.live, frame_.cam, frame_.pverts, frame_.pgroups);
        look_now() = nullptr;
        take(scene_.ldr_image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shown_);
        take(scene_.light_image(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, light_);
        check(vkEndCommandBuffer(cmd_), "vkEndCommandBuffer(look trials)");
        VkSubmitInfo go = vk_init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        go.commandBufferCount = 1;
        go.pCommandBuffers = &cmd_;
        check(queue_submit(gpu_.queue, 1, &go, VK_NULL_HANDLE), "vkQueueSubmit(look trials)");
        check(queue_drain(gpu_.dev, gpu_.queue), "vkQueueWaitIdle(look trials)");
    }

    std::vector<std::uint8_t> shown() const {
        std::vector<std::uint8_t> px = read<std::uint8_t>(shown_);
        const bool turned = scene_.ldr_format() == VK_FORMAT_B8G8R8A8_UNORM || scene_.ldr_format() == VK_FORMAT_B8G8R8A8_SRGB;
        for (std::size_t i = 0; i < px.size(); i += 4) {
            if (turned) std::swap(px[i], px[i + 2]);
            px[i + 3] = 255;
        }
        return px;
    }
    std::vector<std::uint16_t> light() const { return read<std::uint16_t>(light_); }

    std::string unheard(const LookTrial& trial) const {
        std::string out;
        for (const auto& [key, value] : trial.set)
            if (!now_.heard.count(key)) out += " " + key;
        return out;
    }
    void forget() { now_.heard.clear(); }

private:
    void turn(VkImage image, VkImageLayout from, VkImageLayout to) const {
        VkImageMemoryBarrier b = vk_init<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    void take(VkImage image, VkImageLayout stands, const Buffer& to) const {
        turn(image, stands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy all{};
        all.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        all.imageExtent = {scene_.width(), scene_.height(), 1};
        vkCmdCopyImageToBuffer(cmd_, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to.buf.get(), 1, &all);
        turn(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stands);
    }

    template <class T>
    std::vector<T> read(const Buffer& from) const {
        std::vector<T> out(count_ * 4);
        void* at = nullptr;
        check(vkMapMemory(gpu_.dev, from.mem.get(), 0, VK_WHOLE_SIZE, 0, &at), "vkMapMemory(look trials)");
        std::memcpy(out.data(), at, out.size() * sizeof(T));
        vkUnmapMemory(gpu_.dev, from.mem.get());
        return out;
    }

    LookDevice gpu_;
    SceneRenderer& scene_;
    const LookFrame& frame_;
    SceneRenderer::Tunables usual_;
    std::size_t count_;
    Buffer shown_, light_;
    Unique<VkCommandPool> pool_;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    LookNow now_;
};

}

static std::string told_list() {
    std::ifstream f(beside(".ask"), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (text.find_first_not_of(" \t\r\n;") != std::string::npos) return text;
    const std::size_t cut = asked_text().find(';');
    return cut == std::string::npos ? std::string() : asked_text().substr(cut + 1);
}

static void write_look(const std::string& ending, const char* bytes, std::size_t count) {
    std::ofstream f(beside(ending), std::ios::binary);
    f.write(bytes, std::streamsize(count));
    if (!f) std::fprintf(stderr, "look trials: %s was not written\n", beside(ending).u8string().c_str());
}

void draw_look_trials(const LookDevice& gpu, SceneRenderer& scene, const LookFrame& frame) {
    static int run = 0;
    const std::vector<LookTrial> trials = read_look_trials(told_list());
    std::error_code none;
    std::filesystem::remove(beside(".ask"), none);
    const std::string start = "." + std::to_string(++run) + ".";
    std::string table = look_head();
    LookDesk desk(gpu, scene, frame);
    for (const LookTrial& t : trials) {
        desk.forget();
        for (int part = 0; part < 8; ++part) {
            desk.draw(t, part);
            const std::vector<std::uint8_t> px = desk.shown();
            if (part == 0) {
                const std::vector<std::uint8_t> png = formats::write_png(px, scene.width(), scene.height());
                write_look(start + t.name + ".png", reinterpret_cast<const char*>(png.data()), png.size());
            }
            table += look_row(t.name, part, "before-curve", light_numbers(desk.light()));
            table += look_row(t.name, part, "after-curve", screen_numbers(px));
        }
        if (const std::string left = desk.unheard(t); !left.empty()) std::fprintf(stderr, "look trials: nothing listened to%s\n", left.c_str());
    }
    write_look(start + "numbers.tsv", table.data(), table.size());
    std::fputs(table.c_str(), stderr);
}

}
