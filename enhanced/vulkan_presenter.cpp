// Win32 presentation of the native Vulkan scene: swapchain, scaling,
// borderless fullscreen, frame pacing, the late-sampled cursor and Discord.
// The game frame itself is rendered by VulkanScene; this file only shows it.
#include "vulkan_presenter.hpp"

#include "cursor_runs.hpp"
#include "discord_presence.hpp"
#include "frame_pacing.hpp"
#include "native_cursor.hpp"
#include "presentation_activity.hpp"
#include "presentation_policy.hpp"
#include "vulkan_scene.hpp"
#include "vulkan_swapchain.hpp"
#include "win32_scene_renderer.hpp"

#include "btb/bmp_decoder.hpp"

#if defined(BTB_EMBEDDED_SCENE_SHADERS)
#include "btb_scene_shaders.hpp"  // generated from shaders/scene.slang at build time
#endif

#include <vulkan/vulkan.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace btb::enhanced {
namespace {
using Slot = full_game::FrameScene::Slot;

bool env_flag(const wchar_t* name) noexcept {
    wchar_t v[8]{};
    return GetEnvironmentVariableW(name, v, 8) == 1 && v[0] == L'1';
}
std::wstring env_text(const wchar_t* name) {
    wchar_t v[32]{};
    const auto n = GetEnvironmentVariableW(name, v, 32);
    return n > 0 && n < 32 ? std::wstring(v, n) : std::wstring{};
}
std::uint64_t now_ns() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
bool vk_ok(VkResult result, const char* step, std::string& error) {
    if (result == VK_SUCCESS) return true;
    error = std::string(step) + " failed (VkResult " + std::to_string(int(result)) + ")";
    return false;
}

class VulkanPresenter final : public full_game::Win32FrameOutput {
    HWND hwnd_{};
    VkInstance instance_{};
    VkSurfaceKHR surface_{};
    VulkanDevice vk_{};
    VulkanScene scene_{};
    VulkanSwapchain swapchain_{};

    // What the game last presented.
    bool have_frame_{}, frame_pending_{};
    std::optional<full_game::ResolvedDraw> cursor_{};  // default arrow drawn this frame
    CursorPixels cursor_pixels_{};
    std::filesystem::path cursor_path_{};
    std::uint64_t cursor_revision_{};

    FramePacer pacer_{configured_fps(env_text(L"BTB_MAX_FPS"))};
    PresentationActivity activity_;
    NativeCursor native_cursor_;
    bool native_cursor_ready_{};
    const bool native_cursor_enabled_{env_text(L"BTB_HARDWARE_CURSOR") != L"0"};
    const bool late_cursor_enabled_{!env_flag(L"BTB_DISABLE_LATE_CURSOR")};
    const bool continuous_{env_flag(L"BTB_CONTINUOUS_PRESENT")};
    const bool linear_{env_flag(L"BTB_LINEAR_FILTER")};
    const bool integer_{!env_flag(L"BTB_FRACTIONAL_SCALE")};
    const bool immediate_{env_flag(L"BTB_UNCAPPED_PRESENT")};
    const std::wstring requested_mode_{env_text(L"BTB_PRESENT_MODE")};
    const bool show_fps_{env_flag(L"BTB_SHOW_FPS")};
    unsigned long long presents_{}, frames_{}, stats_presents_{}, stats_frames_{};
    std::uint64_t stats_ns_{};
    bool borderless_{};
    WINDOWPLACEMENT placement_{sizeof(WINDOWPLACEMENT)};
    LONG_PTR style_{};
    DiscordPresence presence_;

    bool pick_device(std::string& error) {
        std::uint32_t count = 0;
        if (!vk_ok(vkEnumeratePhysicalDevices(instance_, &count, nullptr), "enumerate GPUs", error)) return false;
        std::vector<VkPhysicalDevice> devices(count);
        if (!vk_ok(vkEnumeratePhysicalDevices(instance_, &count, devices.data()), "enumerate GPUs", error)) return false;
        int best = -1;
        for (auto p : devices) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(p, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) continue;
            std::uint32_t ne = 0;
            if (vkEnumerateDeviceExtensionProperties(p, nullptr, &ne, nullptr) != VK_SUCCESS) continue;
            std::vector<VkExtensionProperties> extensions(ne);
            if (vkEnumerateDeviceExtensionProperties(p, nullptr, &ne, extensions.data()) != VK_SUCCESS) continue;
            if (std::none_of(extensions.begin(), extensions.end(), [](const auto& x) {
                    return std::strcmp(x.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
                })) continue;
            std::uint32_t n = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(p, &n, nullptr);
            std::vector<VkQueueFamilyProperties> families(n);
            vkGetPhysicalDeviceQueueFamilyProperties(p, &n, families.data());
            for (std::uint32_t i = 0; i < n; ++i) {
                VkBool32 present = VK_FALSE;
                if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
                    vkGetPhysicalDeviceSurfaceSupportKHR(p, i, surface_, &present) != VK_SUCCESS || !present)
                    continue;
                const int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
                                  : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
                if (score > best) { vk_.physical = p; vk_.family = i; best = score; }
                break;
            }
        }
        if (!vk_.physical) { error = "No Vulkan 1.3 GPU that can present to this window"; return false; }
        return true;
    }

    VulkanSwapchain::Mode mode() const {
        if (requested_mode_ == L"mailbox") return VulkanSwapchain::Mode::Mailbox;
        if (requested_mode_ == L"immediate" || (requested_mode_.empty() && immediate_))
            return VulkanSwapchain::Mode::Immediate;
        return VulkanSwapchain::Mode::Fifo;
    }

    bool load_cursor(const std::filesystem::path& path) {
        if (path == cursor_path_) return true;
        display::DecodedBitmap decoded;
        std::string error;
        if (!display::decode_bmp_file(path, decoded, error) || decoded.width != cursor_size ||
            decoded.height != cursor_size) return false;
        for (std::size_t i = 0; i < cursor_pixels_.size(); ++i) {
            const auto* p = decoded.bgra.data() + i * 4;
            cursor_pixels_[i] = 0xff000000U | (std::uint32_t(p[0]) << 16) | (std::uint32_t(p[1]) << 8) | p[2];
        }
        cursor_path_ = path;
        ++cursor_revision_;
        return true;
    }
    bool pointer(int& x, int& y) const {
        POINT p{};
        RECT rect{};
        if (!GetCursorPos(&p) || WindowFromPoint(p) != hwnd_ || !ScreenToClient(hwnd_, &p) ||
            !GetClientRect(hwnd_, &rect)) return false;
        x = p.x;
        y = p.y;
        enhanced::map_pointer(x, y, viewport(rect.right, rect.bottom, integer_));
        return true;
    }
    // Windows draws the arrow at the display rate when a scaled hardware
    // cursor could be built; otherwise the scene draws it at present time.
    void sync_native_cursor() {
        native_cursor_ready_ = false;
        if (native_cursor_enabled_ && cursor_) {
            RECT rect{};
            if (GetClientRect(hwnd_, &rect)) {
                const auto dims = native_cursor_dimensions(viewport(rect.right, rect.bottom, integer_));
                if (dims.width && dims.height)
                    native_cursor_ready_ = native_cursor_.ensure(cursor_pixels_, dims.width, dims.height, cursor_revision_);
            }
        }
        int x = 0, y = 0;
        RECT rect{};
        if (!pointer(x, y) || !GetClientRect(hwnd_, &rect)) return;
        if (x >= 0 && x < 640 && y >= 0 && y < 480) {
            if (native_cursor_ready_) { if (GetCursor() != native_cursor_.get()) SetCursor(native_cursor_.get()); }
            else if (native_cursor_.get() && GetCursor() == native_cursor_.get()) SetCursor(nullptr);
        } else if (native_cursor_.get() && GetCursor() == native_cursor_.get()) {
            SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
        }
    }
    CursorStamp late_cursor() const {
        if (!cursor_ || native_cursor_ready_ || !late_cursor_enabled_) return {};
        int x = 0, y = 0;
        if (pointer(x, y) && cursor_position(x, y)) return {x, y, cursor_revision_};
        return {};
    }
    void update_stats(std::uint64_t now) {
        if (!show_fps_) return;
        if (!stats_ns_) { stats_ns_ = now; stats_presents_ = presents_; stats_frames_ = frames_; return; }
        if (now - stats_ns_ < 1000000000ULL) return;
        const double seconds = double(now - stats_ns_) / 1e9;
        const auto title = L"Bob Builds a Park Enhanced | " +
                           std::to_wstring(unsigned((presents_ - stats_presents_) / seconds + 0.5)) + L" presents/s | " +
                           std::to_wstring(unsigned((frames_ - stats_frames_) / seconds + 0.5)) + L" game frames/s";
        SetWindowTextW(hwnd_, title.c_str());
        stats_ns_ = now;
        stats_presents_ = presents_;
        stats_frames_ = frames_;
    }

    bool show(std::string& error) {
        const auto now = now_ns();
        update_stats(now);
        if (!have_frame_ || !pacer_.due(now)) { error.clear(); return true; }
        RECT rect{};
        GetClientRect(hwnd_, &rect);
        if (IsIconic(hwnd_) || rect.right <= rect.left || rect.bottom <= rect.top) { error.clear(); return true; }
        sync_native_cursor();
        const auto width = std::uint32_t(rect.right - rect.left), height = std::uint32_t(rect.bottom - rect.top);
        const bool resized = swapchain_.needs_resize(width, height);
        auto stamp = late_cursor();
        if (!activity_.needs_frame(continuous_, frame_pending_, resized, stamp)) { error.clear(); return true; }
        if (resized && !swapchain_.resize(width, height, mode(), error)) return false;
        if (resized) activity_.request_repaint();

        // Picture: the frame, the frame without its arrow (hardware cursor),
        // or the frame redrawn with the arrow at the newest pointer position.
        VkImage picture = scene_.frame_image();
        if (cursor_ && scene_.has(Slot::PresentedCursorless)) {
            if (native_cursor_ready_) {
                picture = scene_.image(Slot::PresentedCursorless);
            } else if (stamp.visible()) {
                auto moved = *cursor_;
                moved.original.x = stamp.x;
                moved.original.y = stamp.y;
                if (!scene_.compose_overlay(Slot::PresentedCursorless, moved, error)) return false;
                picture = scene_.overlay_image();
            }
        }
        if (!scene_.submit(error)) return false;
        switch (swapchain_.present(picture, integer_, linear_, error)) {
        case VulkanSwapchain::Result::Failed: return false;
        case VulkanSwapchain::Result::Skipped: return true;  // try again on the next idle present
        case VulkanSwapchain::Result::Presented: break;
        }
        frame_pending_ = false;
        ++presents_;
        pacer_.submitted(now_ns());
        activity_.presented(stamp);
        error.clear();
        return true;
    }

public:
    ~VulkanPresenter() override { shutdown(); }

    bool initialize(HWND hwnd, std::string& error) override {
        hwnd_ = hwnd;
        std::uint32_t loader = VK_API_VERSION_1_0;
        auto enumerate = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
            vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
        if (!enumerate || enumerate(&loader) != VK_SUCCESS || loader < VK_API_VERSION_1_3) {
            error = "Vulkan 1.3 is not available; install a current GPU driver"; return false;
        }
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Bob Builds a Park Enhanced";
        app.apiVersion = VK_API_VERSION_1_3;
        const char* extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ic.pApplicationInfo = &app;
        ic.enabledExtensionCount = 2;
        ic.ppEnabledExtensionNames = extensions;
        if (!vk_ok(vkCreateInstance(&ic, nullptr, &instance_), "create Vulkan instance", error)) return false;
        VkWin32SurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        si.hinstance = GetModuleHandleW(nullptr);
        si.hwnd = hwnd_;
        if (!vk_ok(vkCreateWin32SurfaceKHR(instance_, &si, nullptr, &surface_), "create window surface", error) ||
            !pick_device(error)) return false;
        float priority = 1.f;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex = vk_.family;
        qi.queueCount = 1;
        qi.pQueuePriorities = &priority;
        VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        v13.dynamicRendering = VK_TRUE;
        const char* swap = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.pNext = &v13;
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
        di.enabledExtensionCount = 1;
        di.ppEnabledExtensionNames = &swap;
        if (!vk_ok(vkCreateDevice(vk_.physical, &di, nullptr, &vk_.device), "create Vulkan device", error)) return false;
        vkGetDeviceQueue(vk_.device, vk_.family, 0, &vk_.queue);
        if (!swapchain_.initialize(vk_, surface_, error)) return false;
#if defined(BTB_EMBEDDED_SCENE_SHADERS)
        const SceneShaders shaders{shaders::kBlitVS, shaders::kBlitPS, shaders::kMovieVS, shaders::kMoviePS};
#else
        wchar_t exe[32768]{};
        const auto n = GetModuleFileNameW(nullptr, exe, 32768);
        if (!n || n >= 32768) { error = "Cannot locate the shader directory"; return false; }
        std::array<std::vector<std::uint32_t>, 4> words;
        SceneShaders shaders;
        if (!load_scene_shaders(std::filesystem::path(exe).parent_path() / L"shaders", words, shaders, error)) return false;
#endif
        if (!scene_.initialize(vk_, shaders, error)) return false;
        presence_.start();
        error.clear();
        return true;
    }

    full_game::FrameScene* scene() noexcept override { return &scene_; }
    std::unique_ptr<full_game::Win32GameRenderer> create_renderer() override {
        return std::make_unique<Win32SceneRenderer>(*this);
    }

    bool present(const full_game::ResolvedDraw* cursor, std::string& error) override {
        cursor_.reset();
        if (cursor && load_cursor(cursor->source.absolute_path)) cursor_ = *cursor;
        have_frame_ = frame_pending_ = true;
        activity_.quiet = false;
        ++frames_;
        if (!scene_.submit(error)) return false;
        return show(error);
    }
    bool wants_idle_present() const noexcept override { return true; }
    bool idle_present(std::string& error) override { return show(error); }
    unsigned idle_wait_us() const noexcept override {
        return activity_.wait_us(pacer_.wait_us(now_ns()), cursor_ && !native_cursor_ready_);
    }
    bool apply_client_cursor() noexcept override {
        if (!native_cursor_ready_ || !native_cursor_.get()) return false;
        SetCursor(native_cursor_.get());
        return true;
    }
    void request_redraw() noexcept override { activity_.request_repaint(); }
    unsigned long long presented_frames() const noexcept override { return presents_; }
    void state_changed(int state) noexcept override { presence_.update(state); }
    void map_pointer(int& x, int& y, int w, int h) const noexcept override {
        enhanced::map_pointer(x, y, viewport(w, h, integer_));
    }
    void toggle_borderless() noexcept override {
        if (!borderless_) {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (!GetWindowPlacement(hwnd_, &placement_) ||
                !GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) return;
            style_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
            SetWindowLongPtrW(hwnd_, GWL_STYLE, style_ & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(hwnd_, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
                         monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
                         SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
        } else {
            SetWindowLongPtrW(hwnd_, GWL_STYLE, style_);
            SetWindowPlacement(hwnd_, &placement_);
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
        }
        borderless_ = !borderless_;
        activity_.request_repaint();
    }
    void shutdown() noexcept override {
        presence_.stop();
        native_cursor_.reset();
        native_cursor_ready_ = false;
        if (vk_.device) {
            vkDeviceWaitIdle(vk_.device);
            scene_.shutdown();
            swapchain_.shutdown();
            vkDestroyDevice(vk_.device, nullptr);
        }
        if (surface_ && instance_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
        if (instance_) vkDestroyInstance(instance_, nullptr);
        vk_ = {};
        surface_ = VK_NULL_HANDLE;
        instance_ = VK_NULL_HANDLE;
    }
};
}  // namespace

std::unique_ptr<full_game::Win32FrameOutput> make_vulkan_presenter() { return std::make_unique<VulkanPresenter>(); }
}  // namespace btb::enhanced
