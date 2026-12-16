// Differential: VulkanScene against CpuFrameScene on a headless Vulkan device.
// Random clears, keyed/opaque/clipped bitmap draws (synthetic BMP files),
// movie pixels, alpha-blended native Bink frames, saved-frame copies and the
// cursor overlay. Every step compares all 307,200 RGB pixels.
// Exit 77 (skip) when no Vulkan 1.3 device is present.
//
//   btb_enhanced_vulkan_scene_tests [shader directory]
#include "vulkan_scene.hpp"
#include "btb/cpu_frame_scene.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <vector>

namespace {
namespace fs = std::filesystem;
using btb::full_game::CpuFrameScene;
using btb::full_game::FrameScene;
using btb::full_game::ResolvedDraw;
using Slot = FrameScene::Slot;

struct Headless {
    VkInstance instance{};
    btb::enhanced::VulkanDevice vk{};
    ~Headless() {
        if (vk.device) vkDestroyDevice(vk.device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }
    bool create() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ic.pApplicationInfo = &app;
        if (vkCreateInstance(&ic, nullptr, &instance) != VK_SUCCESS) return false;
        std::uint32_t n = 0;
        vkEnumeratePhysicalDevices(instance, &n, nullptr);
        std::vector<VkPhysicalDevice> devices(n);
        vkEnumeratePhysicalDevices(instance, &n, devices.data());
        for (auto p : devices) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(p, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) continue;
            std::uint32_t q = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(p, &q, nullptr);
            std::vector<VkQueueFamilyProperties> families(q);
            vkGetPhysicalDeviceQueueFamilyProperties(p, &q, families.data());
            for (std::uint32_t i = 0; i < q; ++i)
                if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { vk.physical = p; vk.family = i; break; }
            if (vk.physical) break;
        }
        if (!vk.physical) return false;
        float priority = 1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex = vk.family;
        qi.queueCount = 1;
        qi.pQueuePriorities = &priority;
        VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        v13.dynamicRendering = VK_TRUE;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.pNext = &v13;
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
        if (vkCreateDevice(vk.physical, &di, nullptr, &vk.device) != VK_SUCCESS) return false;
        vkGetDeviceQueue(vk.device, vk.family, 0, &vk.queue);
        return true;
    }
};

// 24-bit bottom-up BI_RGB, the format of most original artwork.
void write_bmp(const fs::path& path, int w, int h, std::mt19937& rng, bool magenta) {
    const int pitch = (w * 3 + 3) & ~3;
    std::vector<std::uint8_t> file(54 + std::size_t(pitch) * h);
    auto put32 = [&](std::size_t at, std::uint32_t v) { std::memcpy(file.data() + at, &v, 4); };
    file[0] = 'B'; file[1] = 'M';
    put32(2, std::uint32_t(file.size())); put32(10, 54); put32(14, 40);
    put32(18, std::uint32_t(w)); put32(22, std::uint32_t(h));
    file[26] = 1; file[28] = 24;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            auto* p = file.data() + 54 + std::size_t(y) * pitch + std::size_t(x) * 3;
            if (magenta && rng() % 3 == 0) { p[0] = 255; p[1] = 0; p[2] = 255; continue; }
            p[0] = std::uint8_t(rng()); p[1] = std::uint8_t(rng()); p[2] = std::uint8_t(rng());
        }
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()),
                                                std::streamsize(file.size()));
}

int compare(const CpuFrameScene& cpu, btb::enhanced::VulkanScene& gpu, const char* what, int step) {
    btb::display::PackedFrameSnapshot got;
    std::string error;
    if (!gpu.read(got, error)) { std::fprintf(stderr, "read: %s\n", error.c_str()); return 1; }
    const auto& want = cpu.frame().pixels;
    for (std::size_t i = 0; i < want.size(); i += 4)
        if (std::memcmp(&want[i], &got.pixels[i], 3) != 0) {
            std::fprintf(stderr, "step %d (%s): pixel (%zu,%zu) cpu %02x%02x%02x gpu %02x%02x%02x\n", step, what,
                         (i / 4) % 640, (i / 4) / 640, want[i + 2], want[i + 1], want[i], got.pixels[i + 2],
                         got.pixels[i + 1], got.pixels[i]);
            return 1;
        }
    return 0;
}
}  // namespace

int run(const fs::path& shaders, Headless& h, std::uint32_t max_tile, VkDeviceSize budget);
int main(int argc, char** argv) {
    Headless h;
    if (!h.create()) { std::puts("no Vulkan 1.3 device: skipped"); return 77; }
    const fs::path shaders = argc > 1 ? fs::path(argv[1]) : fs::path(argv[0]).parent_path() / "shaders";
    // Default limits, then small tiles and a tiny texture budget so bitmaps
    // are split across tiles and evicted between frames.
    if (const int r = run(shaders, h, 0, 256ull << 20)) return r;
    return run(shaders, h, 97, 1u << 20);
}

int run(const fs::path& shaders, Headless& h, std::uint32_t max_tile, VkDeviceSize budget) {
    btb::enhanced::VulkanScene gpu;
    gpu.set_limits_for_testing(max_tile, budget);
    CpuFrameScene cpu;
    std::string error;
    std::array<std::vector<std::uint32_t>, 4> words;
    btb::enhanced::SceneShaders spirv;
    if (!btb::enhanced::load_scene_shaders(shaders, words, spirv, error) || !gpu.initialize(h.vk, spirv, error)) {
        std::fprintf(stderr, "init: %s\n", error.c_str()); return 1;
    }

    std::mt19937 rng(20261214);
    const auto dir = fs::temp_directory_path() / "btb_vulkan_scene_test";
    fs::create_directories(dir);
    std::vector<ResolvedDraw> bitmaps;
    // Includes a strip wider than the old 8192 limit, like the original sprite strips.
    const int sizes[][2] = {{19, 19}, {640, 480}, {101, 37}, {256, 256}, {3, 500}, {700, 90}, {64, 64}, {1, 1}, {14803, 4}};
    for (int i = 0; i < 9; ++i) {
        const auto path = dir / ("b" + std::to_string(i) + ".bmp");
        write_bmp(path, sizes[i][0], sizes[i][1], rng, i % 2 == 0);
        ResolvedDraw d;
        d.original.bitmap = btb::full_game::BitmapRef::load(path.filename().string());
        d.source.status = btb::full_game::AssetResolutionStatus::FoundInstalled;
        d.source.absolute_path = path;
        bitmaps.push_back(d);
    }
    auto rnd = [&](int lo, int hi) { return lo + int(rng() % unsigned(hi - lo + 1)); };
    // Half the bitmaps are preloaded (decoded off-thread, uploaded by submit),
    // the rest load on first draw.
    if (max_tile) {
        std::vector<fs::path> files;
        for (std::size_t i = 0; i < bitmaps.size(); i += 2) files.push_back(bitmaps[i].source.absolute_path);
        gpu.preload(files);
        for (int i = 0; i < 2000 && gpu.preload_remaining(); ++i) {
            if (!gpu.clear(0, error) || !gpu.submit(error)) { std::fprintf(stderr, "preload: %s\n", error.c_str()); return 1; }
        }
        if (gpu.preload_remaining()) { std::fprintf(stderr, "preload never finished\n"); return 1; }
        cpu.clear(0, error);
    }

    auto random_frame = [&](std::size_t max_w, std::size_t max_h, bool full) {
        btb::bink32_recovered::BinkNativeYuVaFrame f;
        f.width = full ? max_w : std::size_t(rnd(1, int(max_w)));
        f.height = full ? max_h : std::size_t(rnd(1, int(max_h)));
        const auto cw = (f.width + 1) / 2, ch = (f.height + 1) / 2;
        const std::size_t n[4] = {f.width * f.height, cw * ch, cw * ch, f.width * f.height};
        const int alpha_mode = rnd(0, 2);  // opaque, mixed, mostly transparent
        for (int i = 0; i < 4; ++i) {
            f.planes[i].resize(n[i]);
            for (auto& v : f.planes[i]) v = std::uint8_t(rng());
        }
        for (auto& a : f.planes[3])
            a = alpha_mode == 0 ? 255 : alpha_mode == 1 ? std::uint8_t(rng()) : (rng() % 4 ? 0 : 255);
        return f;
    };
    // Movie surfaces: CPU id -> GPU id, with their sizes.
    struct Movie { FrameScene::Surface cpu, gpu; int w, h; };
    std::vector<Movie> movies;

    int failures = 0, steps = 0;
    for (int step = 0; step < 600 && !failures; ++step, ++steps) {
        int op = rnd(0, 119);
        if (op >= 100) {
            const int m = op - 100;
            op = 1000;
            if (movies.empty() || m < 3) {
                const int w = rnd(1, 640), h = rnd(1, 480);
                const auto a = cpu.create_surface(w, h, error), b = gpu.create_surface(w, h, error);
                if (!a || !b) { std::fprintf(stderr, "create_surface: %s\n", error.c_str()); ++failures; break; }
                movies.push_back({a, b, w, h});
            } else if (m < 4) {
                auto src = movies[std::size_t(rnd(0, int(movies.size()) - 1))];
                const auto a = cpu.duplicate_surface(src.cpu, error), b = gpu.duplicate_surface(src.gpu, error);
                if (!a || !b) { std::fprintf(stderr, "duplicate_surface: %s\n", error.c_str()); ++failures; break; }
                movies.push_back({a, b, src.w, src.h});
            } else if (m < 12) {
                auto& mv = movies[std::size_t(rnd(0, int(movies.size()) - 1))];
                const auto f = random_frame(std::size_t(mv.w), std::size_t(mv.h), rnd(0, 1) == 1);
                if (!cpu.write_surface(mv.cpu, f, error) || !gpu.write_surface(mv.gpu, f, error)) {
                    std::fprintf(stderr, "write_surface: %s\n", error.c_str()); ++failures; break;
                }
            } else if (m < 18) {
                const auto& mv = movies[std::size_t(rnd(0, int(movies.size()) - 1))];
                const int x = rnd(0, 640 - mv.w), y = rnd(0, 480 - mv.h);
                if (!cpu.draw_surface(mv.cpu, x, y, error) || !gpu.draw_surface(mv.gpu, x, y, error)) {
                    std::fprintf(stderr, "draw_surface: %s\n", error.c_str()); ++failures; break;
                }
                failures += compare(cpu, gpu, "draw_surface", step);
            } else {
                const auto i = std::size_t(rnd(0, int(movies.size()) - 1));
                cpu.release_surface(movies[i].cpu); gpu.release_surface(movies[i].gpu);
                movies.erase(movies.begin() + std::ptrdiff_t(i));
            }
            continue;
        }
        const char* what = "draw";
        if (op < 4) {
            what = "clear";
            const auto c = std::uint32_t(rng()) & 0xffffff;
            cpu.clear(c, error); gpu.clear(c, error);
        } else if (op < 70) {
            auto d = bitmaps[std::size_t(rnd(0, 8))];
            const auto idx = std::size_t(std::stoi(d.original.bitmap.name().substr(1)));
            const int bw = sizes[idx][0], bh = sizes[idx][1];
            d.original.x = rnd(-200, 700);
            d.original.y = rnd(-200, 560);
            d.original.color_keyed = rnd(0, 1) == 1;
            if (rnd(0, 1)) {
                const int l = rnd(0, bw - 1), t = rnd(0, bh - 1);
                d.original.source_rectangle = btb::full_game::Rect{l, t, rnd(l + 1, bw), rnd(t + 1, bh)};
            }
            if (rnd(0, 3) == 0) {
                const int l = rnd(-50, 600), t = rnd(-50, 440);
                d.original.destination_clip = btb::full_game::Rect{l, t, rnd(l, 700), rnd(t, 520)};
            }
            const bool a = cpu.draw(d, error), b = gpu.draw(d, error);
            if (a != b) { std::fprintf(stderr, "step %d draw result differs\n", step); ++failures; }
        } else if (op < 76) {
            what = "write_pixels";
            btb::display::PackedFrameSnapshot p;
            p.format = FrameScene::kFormat;
            p.width = std::size_t(rnd(1, 300));
            p.height = std::size_t(rnd(1, 200));
            p.pixels.resize(p.width * p.height * 4);
            for (auto& v : p.pixels) v = std::uint8_t(rng());
            const int x = rnd(0, 640 - int(p.width)), y = rnd(0, 480 - int(p.height));
            cpu.write_pixels(p, x, y, error); gpu.write_pixels(p, x, y, error);
        } else if (op < 84) {
            what = "write_yuva";
            const auto f = random_frame(640, 480, rnd(0, 1) == 1);
            if (!cpu.write_yuva(f, error) || !gpu.write_yuva(f, error)) {
                std::fprintf(stderr, "step %d write_yuva: %s\n", step, error.c_str()); ++failures;
            }
        } else if (op < 86) {
            what = "release_bitmaps";
            cpu.release_bitmaps(); gpu.release_bitmaps();
        } else if (op < 92) {
            what = "save";
            const auto s = Slot(rnd(0, int(FrameScene::kSlots) - 1));
            cpu.save(s); gpu.save(s);
        } else if (op < 97) {
            what = "restore";
            const auto s = Slot(rnd(0, int(FrameScene::kSlots) - 1));
            if (cpu.restore(s) != gpu.restore(s)) { std::fprintf(stderr, "restore result differs\n"); ++failures; }
        } else {
            what = "copy";
            const auto a = Slot(rnd(0, int(FrameScene::kSlots) - 1)), b = Slot(rnd(0, int(FrameScene::kSlots) - 1));
            cpu.copy(a, b); gpu.copy(a, b);
            if (cpu.has(b) != gpu.has(b)) { std::fprintf(stderr, "copy validity differs\n"); ++failures; }
        }
        if (!failures && (step % 7 == 0 || op < 4 || op >= 70)) failures += compare(cpu, gpu, what, step);
    }
    // Overlay: a saved frame plus the cursor, without touching the frame.
    if (!failures) {
        cpu.save(Slot::PendingCursorless); gpu.save(Slot::PendingCursorless);
        auto cursor = bitmaps[0];
        cursor.original.x = 630; cursor.original.y = 470; cursor.original.color_keyed = true;
        CpuFrameScene overlay;
        overlay.write_pixels(cpu.frame(), 0, 0, error);
        overlay.draw(cursor, error);
        if (!gpu.compose_overlay(Slot::PendingCursorless, cursor, error) || !gpu.submit(error)) {
            std::fprintf(stderr, "overlay: %s\n", error.c_str()); ++failures;
        }
        // The overlay must not have changed the frame.
        failures += compare(cpu, gpu, "frame after overlay", steps);
        btb::display::PackedFrameSnapshot got;
        if (!gpu.read_overlay(got, error)) { std::fprintf(stderr, "read overlay: %s\n", error.c_str()); ++failures; }
        else for (std::size_t i = 0; i < got.pixels.size(); i += 4)
            if (std::memcmp(&overlay.frame().pixels[i], &got.pixels[i], 3) != 0) {
                std::fprintf(stderr, "overlay pixel %zu differs\n", i / 4); ++failures; break;
            }
    }
    fs::remove_all(dir);
    if (failures) return 1;
    std::printf("vulkan scene matches the CPU reference over %d operations (tile limit %u, texture budget %llu)\n",
                steps, max_tile, static_cast<unsigned long long>(budget));
    return 0;
}
