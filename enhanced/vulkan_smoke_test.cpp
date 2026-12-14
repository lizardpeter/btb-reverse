// Windows swapchain smoke test: render frames through the presenter's own
// Vulkan scene, present them, resize the window, and check that an idle
// present with nothing new submits no GPU work.
#include "vulkan_presenter.hpp"

#include <chrono>
#include <iostream>
#include <thread>

int main() {
    using namespace btb;
    SetEnvironmentVariableW(L"BTB_DISABLE_DISCORD", L"1");
    SetEnvironmentVariableW(L"BTB_CONTINUOUS_PRESENT", L"0");
    const auto hwnd = CreateWindowExW(0, L"STATIC", L"BTB Vulkan smoke", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                      CW_USEDEFAULT, 800, 600, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) { std::cerr << "No interactive Windows desktop\n"; return 77; }
    ShowWindow(hwnd, SW_SHOWNA);
    auto presenter = enhanced::make_vulkan_presenter();
    std::string error;
    if (!presenter->initialize(hwnd, error)) {
        presenter->shutdown();
        DestroyWindow(hwnd);
        std::cerr << error << '\n';
        if (error.starts_with("No Vulkan 1.3 GPU") || error.starts_with("Vulkan 1.3 is not available") ||
            error == "create Vulkan instance failed (VkResult -9)") {
            std::cout << "SKIP: no compatible Vulkan presentation driver\n";
            return 77;
        }
        return 1;
    }
    auto* scene = presenter->scene();
    std::uint32_t color = 0x204060;
    auto frame = [&] { return scene->clear(color, error) && presenter->present(nullptr, error); };
    auto run = [&](unsigned long long target) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < until) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            if (!(presenter->presented_frames() < target ? frame() : true)) return false;
            if (presenter->presented_frames() >= target) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        error = "Timed out without a successful Vulkan present";
        return false;
    };
    bool ok = run(1);
    if (ok) {
        // Nothing new: idle presents must not submit anything.
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        (void)presenter->idle_present(error);
        const auto previous = presenter->presented_frames();
        for (int i = 0; i < 20 && ok; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            ok = presenter->idle_present(error) && presenter->presented_frames() == previous;
        }
        if (!ok && error.empty()) error = "idle present without a new frame submitted GPU work";
    }
    if (ok) { color = 0x406080; ok = run(presenter->presented_frames() + 1); }
    if (ok) { SetWindowPos(hwnd, nullptr, 0, 0, 1024, 768, SWP_NOMOVE | SWP_NOZORDER); ok = run(presenter->presented_frames() + 1); }
    if (ok) { presenter->request_redraw(); ok = run(presenter->presented_frames() + 1); }
    presenter->shutdown();
    DestroyWindow(hwnd);
    if (!ok) { std::cerr << error << '\n'; return 3; }
    std::cout << "Vulkan scene presentation and resized swapchain passed\n";
    return 0;
}
