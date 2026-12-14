#pragma once
// Shows a 640x480 picture (a VulkanScene image) in a window surface: letterbox
// clear, nearest or linear scaling, present. Platform-neutral; the Win32
// presenter supplies the surface and window size.
#include "presentation_policy.hpp"
#include "vulkan_scene.hpp"

#include <string>
#include <vector>

namespace btb::enhanced {

class VulkanSwapchain {
public:
    enum class Mode { Fifo, Mailbox, Immediate };
    enum class Result { Presented, Skipped, Failed };

    VulkanSwapchain() = default;
    ~VulkanSwapchain();
    VulkanSwapchain(const VulkanSwapchain&) = delete;
    VulkanSwapchain& operator=(const VulkanSwapchain&) = delete;

    bool initialize(const VulkanDevice& device, VkSurfaceKHR surface, std::string& error);
    void shutdown() noexcept;
    // Recreate for a new window size (0 x 0 = minimized: nothing to show).
    bool resize(std::uint32_t width, std::uint32_t height, Mode mode, std::string& error);
    [[nodiscard]] bool needs_resize(std::uint32_t width, std::uint32_t height) const noexcept {
        return dirty_ || requested_.width != width || requested_.height != height;
    }
    // Never waits: Skipped when the previous present is still running or no
    // image is free; the caller tries again later.
    Result present(VkImage picture, bool integer_scale, bool linear, std::string& error);
    [[nodiscard]] VkExtent2D extent() const noexcept { return extent_; }

private:
    void drop() noexcept;
    VulkanDevice vk_{};
    VkSurfaceKHR surface_{};
    VkCommandPool pool_{};
    VkCommandBuffer cmd_{};
    VkFence fence_{};
    VkSemaphore acquired_{};
    VkSwapchainKHR chain_{};
    VkExtent2D extent_{}, requested_{};
    VkFormat format_{VK_FORMAT_UNDEFINED};
    std::vector<VkImage> images_;
    std::vector<VkSemaphore> ready_;
    bool dirty_{true};
};

}  // namespace btb::enhanced
