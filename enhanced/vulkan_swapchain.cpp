#include "vulkan_swapchain.hpp"

#include <algorithm>

namespace btb::enhanced {
namespace {
bool vk_ok(VkResult result, const char* step, std::string& error) {
    if (result == VK_SUCCESS) return true;
    error = std::string(step) + " failed (VkResult " + std::to_string(int(result)) + ")";
    return false;
}
constexpr VkImageSubresourceRange kRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers kLayers{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
}  // namespace

VulkanSwapchain::~VulkanSwapchain() { shutdown(); }

bool VulkanSwapchain::initialize(const VulkanDevice& device, VkSurfaceKHR surface, std::string& error) {
    shutdown();
    vk_ = device;
    surface_ = surface;
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = vk_.family;
    if (!vk_ok(vkCreateCommandPool(vk_.device, &pi, nullptr, &pool_), "present command pool", error)) return false;
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ca.commandPool = pool_;
    ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ca.commandBufferCount = 1;
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VkSemaphoreCreateInfo se{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    return vk_ok(vkAllocateCommandBuffers(vk_.device, &ca, &cmd_), "present command buffer", error) &&
           vk_ok(vkCreateFence(vk_.device, &fi, nullptr, &fence_), "present fence", error) &&
           vk_ok(vkCreateSemaphore(vk_.device, &se, nullptr, &acquired_), "acquire semaphore", error);
}

void VulkanSwapchain::drop() noexcept {
    for (auto s : ready_) if (s) vkDestroySemaphore(vk_.device, s, nullptr);
    ready_.clear();
    images_.clear();
    if (chain_) vkDestroySwapchainKHR(vk_.device, chain_, nullptr);
    chain_ = VK_NULL_HANDLE;
    extent_ = {};
    dirty_ = true;
}

void VulkanSwapchain::shutdown() noexcept {
    if (!vk_.device) return;
    vkDeviceWaitIdle(vk_.device);
    drop();
    if (acquired_) vkDestroySemaphore(vk_.device, acquired_, nullptr);
    if (fence_) vkDestroyFence(vk_.device, fence_, nullptr);
    if (pool_) vkDestroyCommandPool(vk_.device, pool_, nullptr);
    acquired_ = VK_NULL_HANDLE;
    fence_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    cmd_ = VK_NULL_HANDLE;
    vk_ = {};
    surface_ = VK_NULL_HANDLE;
}

bool VulkanSwapchain::resize(std::uint32_t width, std::uint32_t height, Mode mode, std::string& error) {
    if (!vk_ok(vkDeviceWaitIdle(vk_.device), "idle before swapchain recreation", error)) return false;
    drop();
    requested_ = {width, height};
    if (!width || !height) return true;
    VkSurfaceCapabilitiesKHR caps{};
    if (!vk_ok(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk_.physical, surface_, &caps), "surface capabilities", error))
        return false;
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        error = "window surface cannot receive transfers"; return false;
    }
    std::uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk_.physical, surface_, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk_.physical, surface_, &count, formats.data());
    VkSurfaceFormatKHR chosen{};
    for (auto preferred : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM}) {
        for (auto f : formats)
            if (f.format == preferred) { chosen = f; break; }
        if (chosen.format != VK_FORMAT_UNDEFINED) break;
    }
    if (chosen.format == VK_FORMAT_UNDEFINED) { error = "no 8-bit UNORM window format"; return false; }
    format_ = chosen.format;
    extent_ = caps.currentExtent;
    if (extent_.width == UINT32_MAX) {
        extent_.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent_.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (!extent_.width || !extent_.height) return true;
    count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk_.physical, surface_, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(vk_.physical, surface_, &count, modes.data());
    const auto supports = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
    if (mode == Mode::Mailbox && supports(VK_PRESENT_MODE_MAILBOX_KHR)) present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
    if (mode == Mode::Immediate)
        present_mode = supports(VK_PRESENT_MODE_IMMEDIATE_KHR) ? VK_PRESENT_MODE_IMMEDIATE_KHR
                       : supports(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR
                                                               : VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainCreateInfoKHR sc{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sc.surface = surface_;
    sc.minImageCount = caps.minImageCount + 1;
    if (caps.maxImageCount) sc.minImageCount = std::min(sc.minImageCount, caps.maxImageCount);
    sc.imageFormat = format_;
    sc.imageColorSpace = chosen.colorSpace;
    sc.imageExtent = extent_;
    sc.imageArrayLayers = 1;
    sc.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    sc.preTransform = caps.currentTransform;
    sc.presentMode = present_mode;
    sc.clipped = VK_TRUE;
    for (auto alpha : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                       VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR})
        if (caps.supportedCompositeAlpha & alpha) { sc.compositeAlpha = alpha; break; }
    if (!vk_ok(vkCreateSwapchainKHR(vk_.device, &sc, nullptr, &chain_), "create swapchain", error)) return false;
    count = 0;
    vkGetSwapchainImagesKHR(vk_.device, chain_, &count, nullptr);
    images_.resize(count);
    vkGetSwapchainImagesKHR(vk_.device, chain_, &count, images_.data());
    ready_.assign(count, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& s : ready_)
        if (!vk_ok(vkCreateSemaphore(vk_.device, &si, nullptr, &s), "present semaphore", error)) return false;
    extent_ = sc.imageExtent;
    dirty_ = false;
    return true;
}

VulkanSwapchain::Result VulkanSwapchain::present(VkImage picture, bool integer_scale, bool linear, std::string& error) {
    error.clear();
    if (!chain_) return Result::Skipped;
    const auto status = vkGetFenceStatus(vk_.device, fence_);
    if (status == VK_NOT_READY) return Result::Skipped;
    if (!vk_ok(status, "check present fence", error)) return Result::Failed;
    std::uint32_t index = 0;
    auto result = vkAcquireNextImageKHR(vk_.device, chain_, 0, acquired_, VK_NULL_HANDLE, &index);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) { dirty_ = true; return Result::Skipped; }
    if (result == VK_NOT_READY || result == VK_TIMEOUT) return Result::Skipped;
    if (result == VK_SUBOPTIMAL_KHR) dirty_ = true;
    else if (!vk_ok(result, "acquire swapchain image", error)) return Result::Failed;

    auto barrier = [&](VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src, VkAccessFlags dst,
                       VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask = src;
        b.dstAccessMask = dst;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = kRange;
        vkCmdPipelineBarrier(cmd_, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
    };
    if (!vk_ok(vkResetCommandBuffer(cmd_, 0), "reset present commands", error)) return Result::Failed;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!vk_ok(vkBeginCommandBuffer(cmd_, &begin), "begin present commands", error)) return Result::Failed;
    // The scene's writes were submitted earlier to the same queue.
    VkMemoryBarrier scene{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    scene.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    scene.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &scene, 0,
                         nullptr, 0, nullptr);
    const auto target = images_[index];
    barrier(target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    const auto v = viewport(int(extent_.width), int(extent_.height), integer_scale);
    if (v.x || v.y || std::uint32_t(v.width) != extent_.width || std::uint32_t(v.height) != extent_.height) {
        VkClearColorValue black{};
        black.float32[3] = 1.f;
        vkCmdClearColorImage(cmd_, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &kRange);
        barrier(target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT);
    }
    if (v.width == 640 && v.height == 480 && format_ == VulkanScene::kFormat) {
        VkImageCopy copy{};
        copy.srcSubresource = copy.dstSubresource = kLayers;
        copy.dstOffset = {v.x, v.y, 0};
        copy.extent = {640, 480, 1};
        vkCmdCopyImage(cmd_, picture, VK_IMAGE_LAYOUT_GENERAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    } else {
        // Also converts BGRA to an RGBA swapchain.
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = kLayers;
        blit.srcOffsets[1] = {640, 480, 1};
        blit.dstOffsets[0] = {v.x, v.y, 0};
        blit.dstOffsets[1] = {v.x + v.width, v.y + v.height, 1};
        vkCmdBlitImage(cmd_, picture, VK_IMAGE_LAYOUT_GENERAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                       linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    }
    barrier(target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT,
            0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    if (!vk_ok(vkEndCommandBuffer(cmd_), "end present commands", error) ||
        !vk_ok(vkResetFences(vk_.device, 1, &fence_), "reset present fence", error)) return Result::Failed;
    const VkPipelineStageFlags wait = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &acquired_;
    submit.pWaitDstStageMask = &wait;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd_;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &ready_[index];
    if (!vk_ok(vkQueueSubmit(vk_.queue, 1, &submit, fence_), "submit present", error)) return Result::Failed;
    VkPresentInfoKHR p{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    p.waitSemaphoreCount = 1;
    p.pWaitSemaphores = &ready_[index];
    p.swapchainCount = 1;
    p.pSwapchains = &chain_;
    p.pImageIndices = &index;
    result = vkQueuePresentKHR(vk_.queue, &p);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) dirty_ = true;
    else if (!vk_ok(result, "present", error)) return Result::Failed;
    return Result::Presented;
}

}  // namespace btb::enhanced
