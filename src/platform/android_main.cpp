#include <android_native_app_glue.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "omc/audio/wasapi.hpp"
#include "omc/formats/m3.hpp"
#include "omc/platform/app_host.hpp"
#include "omc/render/game_window.hpp"
#include "omc/render/scene.hpp"

int omc_client_main(int argc, char** argv);

namespace omc::platform {
void host_attach(android_app* app);
void host_detach_thread();
}

namespace {

using namespace omc;

formats::Model pyramid() {
    formats::Model m;
    m.vertex_count = 12;
    const float b = 2.0f, t = 3.0f;
    m.positions = {-b, -b, 0, b, -b, 0, 0, 0, t, b, -b, 0, b, b, 0, 0, 0, t, b, b, 0, -b, b, 0, 0, 0, t, -b, b, 0, -b, -b, 0, 0, 0, t};
    m.uvs.assign(24, 0.0f);
    for (uint32_t i = 0; i < 12; ++i) m.indices.push_back(i);
    formats::M3Region r;
    r.first_vertex = 0;
    r.num_vertices = 12;
    r.first_index = 0;
    r.num_indices = 12;
    m.regions.push_back(r);
    m.region_material.push_back(-1);
    return m;
}

void fill_rect(std::vector<uint8_t>& px, uint32_t w, uint32_t h, int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
    x0 = std::max(x0, 0);
    y0 = std::max(y0, 0);
    x1 = std::min(x1, int(w));
    y1 = std::min(y1, int(h));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            uint8_t* p = &px[(size_t(y) * w + size_t(x)) * 4];
            p[0] = r;
            p[1] = g;
            p[2] = b;
            p[3] = 255;
        }
}

int surface_check() {
    const formats::Model model = pyramid();
    audio::WasapiSink sink;
    const bool sound = sink.start([](std::int16_t* out, std::size_t frames) { std::memset(out, 0, frames * 4); });
    std::printf("surface-check: audio stream %s, rate %u\n", sound ? "open" : "failed", sink.rate());
    float angle = 0;
    uint64_t frames = 0;
    float px = -1, py = -1;
    bool l = false, r = false, m = false;
    auto frame = [&](const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam,
                     std::vector<uint8_t>& overlay) -> bool {
        angle += dt_ms * 0.001f;
        render::SceneInstance s;
        s.model = &model;
        s.world = render::translation(0, 0, 0);
        s.team = {0.2f, 0.5f, 0.9f, 1.0f};
        s.seq = -1;
        scene.push_back(s);
        cam.eye = {8.0f * std::cos(angle), 8.0f * std::sin(angle), 5.0f};
        cam.center = {0, 0, 1};
        cam.up = {0, 0, 1};
        if (in.left_pressed || in.right_pressed || in.wheel != 0.0f || in.middle_down != m || in.left_released != false) {
            std::printf("surface-check: input at %.0f,%.0f left %d/%d right %d/%d middle %d wheel %.0f\n", in.mouse_x, in.mouse_y, int(in.left_pressed),
                        int(in.left_released), int(in.right_pressed), int(in.right_released), int(in.middle_down), in.wheel);
        }
        if (in.quit) std::printf("surface-check: back key\n");
        l = in.left_down;
        r = in.right_down;
        m = in.middle_down;
        px = in.mouse_x;
        py = in.mouse_y;
        overlay.assign(size_t(in.view_w) * in.view_h * 4, 0);
        const int cx = int(px), cy = int(py);
        fill_rect(overlay, in.view_w, in.view_h, cx - 30, cy - 2, cx + 30, cy + 2, 255, 255, 255);
        fill_rect(overlay, in.view_w, in.view_h, cx - 2, cy - 30, cx + 2, cy + 30, 255, 255, 255);
        fill_rect(overlay, in.view_w, in.view_h, 40, 40, 120, 120, l ? 80 : 40, l ? 220 : 60, 40);
        fill_rect(overlay, in.view_w, in.view_h, 140, 40, 220, 120, r ? 220 : 60, 40, 40);
        fill_rect(overlay, in.view_w, in.view_h, 240, 40, 320, 120, 40, 40, m ? 220 : 60);
        ++frames;
        if (frames == 1 || frames % 300 == 0) std::printf("surface-check: frame %llu view %ux%u dt %.2f ms\n", (unsigned long long)frames, in.view_w, in.view_h, dt_ms);
        return !in.quit;
    };
    render::WindowResult res = render::run_game_window(frame, nullptr, 0, 0, "", 0);
    std::printf("surface-check: done, presented %u\n", res.frames_presented);
    return 0;
}

}

void android_main(android_app* app) {
    platform::host_attach(app);
    const bool ready = platform::host_wait_for_surface();
    const std::string extra = platform::host_launch_args();
    std::vector<std::string> args{"overmindcore"};
    std::istringstream is(extra);
    bool check = false;
    for (std::string a; is >> a;) {
        if (a == "--surface-check") check = true;
        else if (const std::size_t eq = a.find('='); a.rfind("OMC_", 0) == 0 && eq != std::string::npos) {
            if (platform::host_debuggable()) setenv(a.substr(0, eq).c_str(), a.substr(eq + 1).c_str(), 1);
        } else args.push_back(a);
    }
    int rc = 0;
    try {
        if (ready && check) {
            rc = surface_check();
        } else if (ready) {
            std::vector<char*> argv;
            for (std::string& a : args) argv.push_back(a.data());
            rc = omc_client_main(int(argv.size()), argv.data());
        }
    } catch (const std::exception& e) {
        std::printf("overmindcore: fatal: %s\n", e.what());
        rc = 1;
    }
    std::printf("overmindcore: exit %d\n", rc);
    std::fflush(stdout);
    ANativeActivity_finish(app->activity);
    while (!platform::host_quit_requested()) platform::host_pump(50);
    platform::host_detach_thread();
}
