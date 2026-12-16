#include "vulkan_scene.hpp"

#include "btb/bmp_decoder.hpp"
#include "btb/full_game_blt_clip.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace btb::enhanced {
namespace {
bool vk_ok(VkResult result, const char* step, std::string& error) {
    if (result == VK_SUCCESS) return true;
    error = std::string(step) + " failed (VkResult " + std::to_string(int(result)) + ")";
    return false;
}
constexpr VkImageSubresourceRange kRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers kLayers{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
constexpr VkDeviceSize kStagingBytes = 32u << 20;
constexpr VkDeviceSize kBlockBytes = 64u << 20;

struct BlitConstants { std::int32_t destination[4]; std::int32_t source[2]; std::int32_t keyed, pad; };
struct MovieConstants { std::int32_t destination[4]; };

bool read_file(const std::filesystem::path& path, std::vector<std::uint32_t>& words, std::string& error) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) { error = "missing shader " + path.string(); return false; }
    const auto size = static_cast<std::size_t>(in.tellg());
    if (!size || size % 4) { error = "invalid shader " + path.string(); return false; }
    words.resize(size / 4);
    in.seekg(0);
    in.read(reinterpret_cast<char*>(words.data()), static_cast<std::streamsize>(size));
    return bool(in);
}
}  // namespace

bool load_scene_shaders(const std::filesystem::path& directory, std::array<std::vector<std::uint32_t>, 4>& storage,
                        SceneShaders& out, std::string& error) {
    const char* names[4] = {"blitVS", "blitPS", "movieVS", "moviePS"};
    for (int i = 0; i < 4; ++i)
        if (!read_file(directory / (std::string(names[i]) + ".spv"), storage[std::size_t(i)], error)) return false;
    out = {storage[0], storage[1], storage[2], storage[3]};
    return true;
}

VulkanScene::~VulkanScene() { shutdown(); }

bool VulkanScene::memory_type(std::uint32_t allowed, VkMemoryPropertyFlags wanted, std::uint32_t& index) const {
    VkPhysicalDeviceMemoryProperties p{};
    vkGetPhysicalDeviceMemoryProperties(vk_.physical, &p);
    for (std::uint32_t i = 0; i < p.memoryTypeCount; ++i)
        if ((allowed & (1u << i)) && (p.memoryTypes[i].propertyFlags & wanted) == wanted) { index = i; return true; }
    return false;
}

bool VulkanScene::create_image(Image& out, std::uint32_t w, std::uint32_t h, VkFormat format,
                               VkImageUsageFlags usage, std::string& error) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {w, h, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!vk_ok(vkCreateImage(vk_.device, &info, nullptr, &out.image), "create image", error)) return false;
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(vk_.device, out.image, &req);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    if (!memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, alloc.memoryTypeIndex)) {
        error = "no device-local memory for an image"; return false;
    }
    if (!vk_ok(vkAllocateMemory(vk_.device, &alloc, nullptr, &out.memory), "allocate image", error) ||
        !vk_ok(vkBindImageMemory(vk_.device, out.image, out.memory, 0), "bind image", error)) return false;
    if (usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = out.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = kRange;
        if (!vk_ok(vkCreateImageView(vk_.device, &view, nullptr, &out.view), "create image view", error)) return false;
    }
    out.width = w;
    out.height = h;
    // Move from UNDEFINED to GENERAL once; images stay GENERAL.
    std::string ignored;
    if (!begin(error)) return false;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = out.image;
    b.subresourceRange = kRange;
    end_pass();
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    return true;
}

void VulkanScene::destroy(Image& image) noexcept {
    if (!vk_.device) return;
    if (image.view) vkDestroyImageView(vk_.device, image.view, nullptr);
    if (image.image) vkDestroyImage(vk_.device, image.image, nullptr);
    if (image.memory) vkFreeMemory(vk_.device, image.memory, nullptr);
    image = {};
}

bool VulkanScene::create_buffer(Buffer& out, VkDeviceSize size, VkBufferUsageFlags usage, std::string& error) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    if (!vk_ok(vkCreateBuffer(vk_.device, &info, nullptr, &out.buffer), "create buffer", error)) return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(vk_.device, out.buffer, &req);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    if (!memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     alloc.memoryTypeIndex)) {
        error = "no host-visible coherent memory"; return false;
    }
    if (!vk_ok(vkAllocateMemory(vk_.device, &alloc, nullptr, &out.memory), "allocate buffer", error) ||
        !vk_ok(vkBindBufferMemory(vk_.device, out.buffer, out.memory, 0), "bind buffer", error) ||
        !vk_ok(vkMapMemory(vk_.device, out.memory, 0, size, 0, &out.mapped), "map buffer", error)) return false;
    out.size = size;
    return true;
}

void VulkanScene::destroy(Buffer& buffer) noexcept {
    if (!vk_.device) return;
    if (buffer.buffer) vkDestroyBuffer(vk_.device, buffer.buffer, nullptr);
    if (buffer.memory) vkFreeMemory(vk_.device, buffer.memory, nullptr);
    buffer = {};
}

bool VulkanScene::create_pipelines(const SceneShaders& shaders, std::string& error) {
    auto module = [&](const char* name, VkShaderModule& out) {
        const std::string n = name;
        const auto words = n == "blitVS" ? shaders.blit_vs : n == "blitPS" ? shaders.blit_ps
                         : n == "movieVS" ? shaders.movie_vs : shaders.movie_ps;
        if (words.empty()) { error = "missing shader " + n; return false; }
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = words.size() * 4;
        info.pCode = words.data();
        return vk_ok(vkCreateShaderModule(vk_.device, &info, nullptr, &out), name, error);
    };
    auto layout = [&](std::uint32_t images, VkDescriptorSetLayout& set, VkPipelineLayout& pipeline,
                      std::uint32_t push_bytes) {
        std::vector<VkDescriptorSetLayoutBinding> bindings(images);
        for (std::uint32_t i = 0; i < images; ++i)
            bindings[i] = {i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = images;
        info.pBindings = bindings.data();
        if (!vk_ok(vkCreateDescriptorSetLayout(vk_.device, &info, nullptr, &set), "descriptor layout", error))
            return false;
        VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, push_bytes};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &set;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &push;
        return vk_ok(vkCreatePipelineLayout(vk_.device, &pl, nullptr, &pipeline), "pipeline layout", error);
    };
    auto pipeline = [&](const char* vs_name, const char* fs_name, VkPipelineLayout pl, VkPipeline& out) {
        VkShaderModule vs{}, fs{};
        bool ok = module(vs_name, vs) && module(fs_name, fs);
        if (ok) {
            VkPipelineShaderStageCreateInfo stages[2]{};
            stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, vs_name};
            stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, fs_name};
            VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
            VkViewport viewport{0, 0, float(kWidth), float(kHeight), 0, 1};
            VkRect2D scissor{{0, 0}, {kWidth, kHeight}};
            (void)viewport;
            (void)scissor;
            VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            vp.viewportCount = 1;
            vp.scissorCount = 1;
            // The 640x480 viewport is set per pass; the scissor is the
            // target's size (movie surfaces are smaller than the frame).
            const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = 2;
            dynamic.pDynamicStates = dynamic_states;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.cullMode = VK_CULL_MODE_NONE;
            raster.lineWidth = 1;
            VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState attachment{};
            attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            blend.attachmentCount = 1;
            blend.pAttachments = &attachment;
            VkFormat format = kFormat;
            VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachmentFormats = &format;
            VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            info.pNext = &rendering;
            info.stageCount = 2;
            info.pStages = stages;
            info.pVertexInputState = &vertex;
            info.pInputAssemblyState = &assembly;
            info.pViewportState = &vp;
            info.pRasterizationState = &raster;
            info.pMultisampleState = &ms;
            info.pColorBlendState = &blend;
            info.pDynamicState = &dynamic;
            info.layout = pl;
            ok = vk_ok(vkCreateGraphicsPipelines(vk_.device, VK_NULL_HANDLE, 1, &info, nullptr, &out),
                       "create pipeline", error);
        }
        if (vs) vkDestroyShaderModule(vk_.device, vs, nullptr);
        if (fs) vkDestroyShaderModule(vk_.device, fs, nullptr);
        return ok;
    };
    if (!layout(1, blit_layout_, blit_pipeline_layout_, sizeof(BlitConstants)) ||
        !layout(5, movie_layout_, movie_pipeline_layout_, sizeof(MovieConstants)) ||
        !pipeline("blitVS", "blitPS", blit_pipeline_layout_, blit_pipeline_) ||
        !pipeline("movieVS", "moviePS", movie_pipeline_layout_, movie_pipeline_)) return false;

    auto pool = [&](std::uint32_t sets, std::uint32_t images, VkDescriptorPool& out) {
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, images};
        VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        info.maxSets = sets;
        info.poolSizeCount = 1;
        info.pPoolSizes = &size;
        return vk_ok(vkCreateDescriptorPool(vk_.device, &info, nullptr, &out), "descriptor pool", error);
    };
    return pool(4096, 4096, pool_descriptors_) && pool(1, 5, movie_descriptors_);
}

bool VulkanScene::initialize(const VulkanDevice& device, const SceneShaders& shaders, std::string& error) {
    shutdown();
    vk_ = device;
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(vk_.physical, &props);
    max_tile_ = props.limits.maxImageDimension2D;
    if (tile_override_) max_tile_ = std::min(max_tile_, tile_override_);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = vk_.family;
    if (!vk_ok(vkCreateCommandPool(vk_.device, &pi, nullptr, &pool_), "scene command pool", error)) return false;
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ca.commandPool = pool_;
    ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ca.commandBufferCount = 1;
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (!vk_ok(vkAllocateCommandBuffers(vk_.device, &ca, &cmd_), "scene command buffer", error) ||
        !vk_ok(vkCreateFence(vk_.device, &fi, nullptr, &fence_), "scene fence", error) ||
        !create_buffer(staging_, kStagingBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, error) ||
        !create_buffer(readback_, VkDeviceSize(kWidth) * kHeight * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, error) ||
        !create_pipelines(shaders, error)) return false;
    constexpr auto target = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!create_image(frame_, kWidth, kHeight, kFormat, target, error) ||
        !create_image(overlay_, kWidth, kHeight, kFormat, target, error) ||
        !create_image(backdrop_, kWidth, kHeight, kFormat,
                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, error)) return false;
    for (auto& slot : slots_)
        if (!create_image(slot, kWidth, kHeight, kFormat,
                          VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, error)) return false;
    // Bink planes at the largest movie size; smaller frames use the corner.
    const std::uint32_t dims[4][2] = {{kWidth, kHeight}, {kWidth / 2, kHeight / 2}, {kWidth / 2, kHeight / 2},
                                      {kWidth, kHeight}};
    for (int i = 0; i < 4; ++i)
        if (!create_image(planes_[i], dims[i][0], dims[i][1], VK_FORMAT_R8_UNORM,
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, error)) return false;
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = movie_descriptors_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &movie_layout_;
    if (!vk_ok(vkAllocateDescriptorSets(vk_.device, &alloc, &movie_set_), "movie descriptor", error)) return false;
    VkDescriptorImageInfo images[5]{};
    VkWriteDescriptorSet writes[5]{};
    for (std::uint32_t i = 0; i < 5; ++i) {
        images[i] = {VK_NULL_HANDLE, i < 4 ? planes_[i].view : backdrop_.view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstSet = movie_set_;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[i].pImageInfo = &images[i];
    }
    vkUpdateDescriptorSets(vk_.device, 5, writes, 0, nullptr);
    // A defined, black frame like the CPU scene's initial state.
    if (!clear(0, error)) return false;
    return submit(error) && wait(error);
}

void VulkanScene::shutdown() noexcept {
    if (!vk_.device) return;
    stop_preload();
    {
        std::lock_guard lock(preload_mutex_);
        preload_ready_.clear();
        preload_paths_.clear();
    }
    vkDeviceWaitIdle(vk_.device);
    for (auto& [path, t] : textures_)
        for (auto& tile : t.tiles) destroy_tile(tile);
    textures_.clear();
    by_bitmap_.clear();
    for (auto& tile : retired_tiles_) destroy_tile(tile);
    retired_tiles_.clear();
    texture_bytes_ = 0;
    for (auto& b : blocks_)
        if (b.memory) vkFreeMemory(vk_.device, b.memory, nullptr);
    blocks_.clear();
    for (auto& [id, image] : surfaces_) destroy(image);
    surfaces_.clear();
    for (auto& image : retired_images_) destroy(image);
    retired_images_.clear();
    for (auto& p : planes_) destroy(p);
    for (auto& s : slots_) destroy(s);
    slot_valid_ = {};
    destroy(frame_);
    destroy(overlay_);
    destroy(backdrop_);
    destroy(staging_);
    for (auto& b : retired_staging_) destroy(b);
    retired_staging_.clear();
    destroy(readback_);
    auto d = vk_.device;
    if (blit_pipeline_) vkDestroyPipeline(d, blit_pipeline_, nullptr);
    if (movie_pipeline_) vkDestroyPipeline(d, movie_pipeline_, nullptr);
    if (blit_pipeline_layout_) vkDestroyPipelineLayout(d, blit_pipeline_layout_, nullptr);
    if (movie_pipeline_layout_) vkDestroyPipelineLayout(d, movie_pipeline_layout_, nullptr);
    if (blit_layout_) vkDestroyDescriptorSetLayout(d, blit_layout_, nullptr);
    if (movie_layout_) vkDestroyDescriptorSetLayout(d, movie_layout_, nullptr);
    if (pool_descriptors_) vkDestroyDescriptorPool(d, pool_descriptors_, nullptr);
    if (movie_descriptors_) vkDestroyDescriptorPool(d, movie_descriptors_, nullptr);
    if (fence_) vkDestroyFence(d, fence_, nullptr);
    if (pool_) vkDestroyCommandPool(d, pool_, nullptr);
    blit_pipeline_ = movie_pipeline_ = VK_NULL_HANDLE;
    blit_pipeline_layout_ = movie_pipeline_layout_ = VK_NULL_HANDLE;
    blit_layout_ = movie_layout_ = VK_NULL_HANDLE;
    pool_descriptors_ = movie_descriptors_ = VK_NULL_HANDLE;
    movie_set_ = VK_NULL_HANDLE;
    fence_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    cmd_ = VK_NULL_HANDLE;
    recording_ = in_flight_ = false;
    target_ = nullptr;
    vk_ = {};
}

bool VulkanScene::wait(std::string& error) {
    if (in_flight_) {
        if (!vk_ok(vkWaitForFences(vk_.device, 1, &fence_, VK_TRUE, UINT64_MAX), "wait for frame", error))
            return false;
        vkResetFences(vk_.device, 1, &fence_);
        in_flight_ = false;
    }
    for (auto& b : retired_staging_) destroy(b);
    retired_staging_.clear();
    if (!recording_) {
        for (auto& image : retired_images_) destroy(image);
        retired_images_.clear();
        for (auto& tile : retired_tiles_) destroy_tile(tile);
        retired_tiles_.clear();
    }
    staging_used_ = 0;
    return true;
}

bool VulkanScene::begin(std::string& error) {
    if (recording_) return true;
    if (!wait(error)) return false;
    vkResetCommandBuffer(cmd_, 0);
    VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!vk_ok(vkBeginCommandBuffer(cmd_, &info), "begin scene commands", error)) return false;
    recording_ = true;
    ++recording_id_;
    // Orders this frame after everything submitted earlier to the queue,
    // including the presenter's reads of the previous frame.
    barrier();
    return true;
}

void VulkanScene::barrier() {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 1, &b, 0, nullptr, 0, nullptr);
}

void VulkanScene::end_pass() {
    if (!target_) return;
    vkCmdEndRendering(cmd_);
    target_ = nullptr;
    barrier();
}

void VulkanScene::begin_pass(const Image& target) {
    if (target_ == &target) return;
    end_pass();
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = target.view;
    color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {target.width, target.height}};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    vkCmdBeginRendering(cmd_, &info);
    // Frame pixel coordinates map through a 640x480 viewport on every target.
    const VkViewport viewport{0, 0, float(kWidth), float(kHeight), 0, 1};
    const VkRect2D scissor{{0, 0}, {target.width, target.height}};
    vkCmdSetViewport(cmd_, 0, 1, &viewport);
    vkCmdSetScissor(cmd_, 0, 1, &scissor);
    target_ = &target;
}

bool VulkanScene::stage(const void* bytes, VkDeviceSize size, VkDeviceSize& offset, std::string& error) {
    const VkDeviceSize aligned = (staging_used_ + 15) & ~VkDeviceSize(15);
    if (aligned + size > staging_.size) {
        // Keep the full buffer alive until this submission completes.
        retired_staging_.push_back(staging_);
        staging_ = {};
        // Grow, so a big load does not allocate a new buffer every time.
        const auto grown = std::max({kStagingBytes, size, 2 * retired_staging_.back().size});
        if (!create_buffer(staging_, grown, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, error))
            return false;
        staging_used_ = 0;
        offset = 0;
    } else {
        offset = aligned;
    }
    std::memcpy(static_cast<std::uint8_t*>(staging_.mapped) + offset, bytes, size);
    staging_used_ = offset + size;
    return true;
}

void VulkanScene::upload(const Image& image, VkDeviceSize offset, std::uint32_t x, std::uint32_t y,
                         std::uint32_t w, std::uint32_t h) {
    end_pass();
    VkBufferImageCopy region{};
    region.bufferOffset = offset;
    region.imageSubresource = kLayers;
    region.imageOffset = {std::int32_t(x), std::int32_t(y), 0};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd_, staging_.buffer, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    barrier();
}

void VulkanScene::copy_image(const Image& from, const Image& to, std::uint32_t w, std::uint32_t h,
                             std::int32_t x, std::int32_t y) {
    end_pass();
    VkImageCopy region{};
    region.srcSubresource = region.dstSubresource = kLayers;
    region.dstOffset = {x, y, 0};
    region.extent = {w, h, 1};
    vkCmdCopyImage(cmd_, from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    barrier();
}

bool VulkanScene::clear(std::uint32_t color, std::string& error) {
    if (!begin(error)) return false;
    end_pass();
    // Same bytes CpuFrameScene stores: B, G, R, X of the little-endian color.
    VkClearColorValue value{};
    value.float32[0] = float((color >> 16) & 0xff) / 255.0f;
    value.float32[1] = float((color >> 8) & 0xff) / 255.0f;
    value.float32[2] = float(color & 0xff) / 255.0f;
    value.float32[3] = float(color >> 24) / 255.0f;
    vkCmdClearColorImage(cmd_, frame_.image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &kRange);
    barrier();
    return true;
}

void VulkanScene::destroy_tile(Tile& tile) noexcept {
    if (!vk_.device) return;
    if (tile.set) vkFreeDescriptorSets(vk_.device, pool_descriptors_, 1, &tile.set);
    if (tile.image.view) vkDestroyImageView(vk_.device, tile.image.view, nullptr);
    if (tile.image.image) vkDestroyImage(vk_.device, tile.image.image, nullptr);
    if (tile.block < blocks_.size() && tile.image.image) {
        auto& b = blocks_[tile.block];
        if (b.live && --b.live == 0) b.used = 0;  // the whole block is free again
    }
    tile = {};
}

void VulkanScene::retire(Texture& texture) {
    texture_bytes_ -= texture.bytes;
    for (auto& tile : texture.tiles) retired_tiles_.push_back(tile);
    texture.tiles.clear();
}

void VulkanScene::trim_textures(VkDeviceSize incoming) {
    // Evict least recently used bitmaps not drawn in the frame being recorded.
    while (texture_bytes_ + incoming > texture_budget_) {
        auto oldest = textures_.end();
        for (auto it = textures_.begin(); it != textures_.end(); ++it)
            if (it->second.last_used != recording_id_ &&
                (oldest == textures_.end() || it->second.last_used < oldest->second.last_used))
                oldest = it;
        if (oldest == textures_.end()) return;
        retire(oldest->second);
        std::replace(by_bitmap_.begin(), by_bitmap_.end(), &oldest->second, static_cast<Texture*>(nullptr));
        textures_.erase(oldest);
    }
}

bool VulkanScene::create_tile(Tile& tile, std::uint32_t w, std::uint32_t h, std::string& error) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = kFormat;
    info.extent = {w, h, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!vk_ok(vkCreateImage(vk_.device, &info, nullptr, &tile.image.image), "create bitmap texture", error)) return false;
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(vk_.device, tile.image.image, &req);
    std::uint32_t type = 0;
    if (!memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, type)) {
        error = "no device-local memory for a bitmap"; return false;
    }
    // Place it in a block with room, or start a new block.
    std::size_t index = blocks_.size();
    VkDeviceSize offset = 0;
    for (std::size_t i = 0; i < blocks_.size(); ++i) {
        auto& b = blocks_[i];
        const auto aligned = (b.used + req.alignment - 1) / req.alignment * req.alignment;
        if (b.type == type && b.memory && aligned + req.size <= b.size) { index = i; offset = aligned; break; }
    }
    if (index == blocks_.size()) {
        Block b{};
        b.size = std::max(kBlockBytes, req.size);
        b.type = type;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = b.size;
        alloc.memoryTypeIndex = type;
        if (!vk_ok(vkAllocateMemory(vk_.device, &alloc, nullptr, &b.memory), "allocate bitmap memory", error))
            return false;
        blocks_.push_back(b);
    }
    auto& block = blocks_[index];
    if (!vk_ok(vkBindImageMemory(vk_.device, tile.image.image, block.memory, offset), "bind bitmap memory", error))
        return false;
    block.used = offset + req.size;
    ++block.live;
    tile.block = index;
    tile.image.width = w;
    tile.image.height = h;
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = tile.image.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = kFormat;
    view.subresourceRange = kRange;
    if (!vk_ok(vkCreateImageView(vk_.device, &view, nullptr, &tile.image.view), "bitmap view", error)) return false;
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = pool_descriptors_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &blit_layout_;
    if (!vk_ok(vkAllocateDescriptorSets(vk_.device, &alloc, &tile.set), "bitmap descriptor", error)) return false;
    VkDescriptorImageInfo image{VK_NULL_HANDLE, tile.image.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = tile.set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(vk_.device, 1, &write, 0, nullptr);
    return true;
}

std::string VulkanScene::preload_key(const std::filesystem::path& path) {
    auto key = path.lexically_normal().generic_string();
    for (auto& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
    return key;
}

bool VulkanScene::texture(const full_game::ResolvedDraw& draw, Texture*& out, std::string& error) {
    if (!draw.source.found()) { error = "unresolved bitmap " + draw.original.bitmap.name(); return false; }
    const auto id = draw.original.bitmap.id();
    if (!id) { error = "draw has no bitmap"; return false; }
    if (by_bitmap_.size() < id) by_bitmap_.resize(id);
    auto& known = by_bitmap_[id - 1];
    if (known) {
        known->last_used = recording_id_;
        out = known;
        return true;
    }
    // First draw of this handle: find the file's texture (maybe preloaded).
    const auto key = preload_key(draw.source.absolute_path);
    if (auto it = textures_.find(key); it != textures_.end()) {
        it->second.last_used = recording_id_;
        out = known = &it->second;
        return true;
    }
    // Preloaded but not uploaded yet: take it. Not decoded yet: decode now.
    display::DecodedBitmap decoded;
    bool have = false;
    {
        std::lock_guard lock(preload_mutex_);
        if (auto it = preload_ready_.find(key); it != preload_ready_.end()) {
            decoded = std::move(it->second);
            preload_ready_.erase(it);
            have = true;
        }
        preload_paths_.erase(key);
    }
    if (!have && !display::decode_bmp_file(draw.source.absolute_path, decoded, error)) return false;
    if (!add_texture(draw.source.absolute_path, decoded, out, error)) return false;
    by_bitmap_[id - 1] = out;  // add_texture may evict: index again
    return true;
}

bool VulkanScene::add_texture(const std::filesystem::path& path, display::DecodedBitmap& decoded, Texture*& out,
                              std::string& error) {
    trim_textures(decoded.bgra.size());
    VkDeviceSize offset = 0;
    if (!stage(decoded.bgra.data(), decoded.bgra.size(), offset, error)) return false;
    Texture t{};
    t.width = std::int32_t(decoded.width);
    t.height = std::int32_t(decoded.height);
    t.bytes = decoded.bgra.size();
    t.last_used = recording_id_;
    end_pass();
    std::vector<VkImageMemoryBarrier> to_general;
    for (std::uint32_t y = 0; y < decoded.height; y += max_tile_)
        for (std::uint32_t x = 0; x < decoded.width; x += max_tile_) {
            Tile tile{};
            tile.x = std::int32_t(x);
            tile.y = std::int32_t(y);
            const auto w = std::min(max_tile_, decoded.width - x), h = std::min(max_tile_, decoded.height - y);
            if (!create_tile(tile, w, h, error)) {
                destroy_tile(tile);
                for (auto& done : t.tiles) destroy_tile(done);
                return false;
            }
            t.tiles.push_back(tile);
        }
    texture_bytes_ += t.bytes;
    for (const auto& tile : t.tiles) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = tile.image.image;
        b.subresourceRange = kRange;
        to_general.push_back(b);
    }
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, std::uint32_t(to_general.size()), to_general.data());
    for (const auto& tile : t.tiles) {
        VkBufferImageCopy region{};
        region.bufferOffset = offset + (VkDeviceSize(tile.y) * decoded.width + std::uint32_t(tile.x)) * 4;
        region.bufferRowLength = decoded.width;
        region.imageSubresource = kLayers;
        region.imageExtent = {tile.image.width, tile.image.height, 1};
        vkCmdCopyBufferToImage(cmd_, staging_.buffer, tile.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    }
    barrier();
    out = &textures_.emplace(preload_key(path), std::move(t)).first->second;
    return true;
}

void VulkanScene::preload(std::vector<std::filesystem::path> files) {
    if (!vk_.device) return;
    stop_preload();
    std::lock_guard lock(preload_mutex_);
    preload_stop_ = false;
    preload_queue_.clear();
    for (auto& f : files) {
        const auto key = preload_key(f);
        if (preload_paths_.contains(key)) continue;
        preload_paths_.emplace(key, f);
        preload_queue_.push_back(std::move(f));
    }
    // Largest first: they take longest and would otherwise finish last.
    std::error_code ec;
    std::sort(preload_queue_.begin(), preload_queue_.end(), [&](const auto& a, const auto& b) {
        return std::filesystem::file_size(a, ec) < std::filesystem::file_size(b, ec);
    });
    const unsigned threads = std::clamp(std::thread::hardware_concurrency(), 2u, 5u) - 1;
    for (unsigned i = 0; i < threads; ++i)
        preload_workers_.emplace_back([this] {
            std::unique_lock lock(preload_mutex_);
            while (!preload_stop_ && !preload_queue_.empty()) {
                auto file = std::move(preload_queue_.back());
                preload_queue_.pop_back();
                ++preload_busy_;
                lock.unlock();
                display::DecodedBitmap decoded;
                std::string ignored;  // a failure is reported when the game draws it
                const bool ok = display::decode_bmp_file(file, decoded, ignored);
                lock.lock();
                --preload_busy_;
                const auto key = preload_key(file);
                // Skip it if the game already loaded it itself meanwhile.
                if (ok && preload_paths_.contains(key)) preload_ready_.emplace(key, std::move(decoded));
            }
        });
}

std::size_t VulkanScene::preload_remaining() const {
    std::lock_guard lock(preload_mutex_);
    return preload_queue_.size() + preload_busy_ + preload_ready_.size();
}

void VulkanScene::stop_preload() noexcept {
    {
        std::lock_guard lock(preload_mutex_);
        preload_stop_ = true;
        preload_queue_.clear();
    }
    for (auto& t : preload_workers_)
        if (t.joinable()) t.join();
    preload_workers_.clear();
}

void VulkanScene::upload_preloaded(VkDeviceSize byte_budget) {
    // A few decoded bitmaps per frame: a bounded copy, never a hitch.
    VkDeviceSize sent = 0;
    while (sent < byte_budget && texture_bytes_ < texture_budget_) {
        std::filesystem::path path;
        display::DecodedBitmap decoded;
        {
            std::lock_guard lock(preload_mutex_);
            if (preload_ready_.empty()) return;
            auto it = preload_ready_.begin();
            const auto p = preload_paths_.find(it->first);
            if (p == preload_paths_.end()) { preload_ready_.erase(it); continue; }
            path = p->second;
            decoded = std::move(it->second);
            preload_paths_.erase(p);
            preload_ready_.erase(it);
        }
        if (textures_.contains(preload_key(path))) continue;
        sent += decoded.bgra.size();
        Texture* t = nullptr;
        std::string ignored;
        if (add_texture(path, decoded, t, ignored)) t->last_used = 0;  // not drawn yet: first to evict
    }
}

bool VulkanScene::record_blit(const Image& target, const full_game::ResolvedDraw& draw, std::string& error) {
    if (!begin(error)) return false;
    Texture* t = nullptr;
    if (!texture(draw, t, error)) return false;
    // Same validation and clipping as PackedScene::blit.
    const int w = t->width, h = t->height;
    const auto& d = draw.original;
    const auto src = d.source_rectangle.value_or(full_game::Rect{0, 0, w, h});
    if (src.left < 0 || src.top < 0 || src.right > w || src.bottom > h || src.right <= src.left ||
        src.bottom <= src.top) {
        error = "sprite rectangle invalid: " + d.bitmap.name(); return false;
    }
    const auto c = full_game::retail_clip_blt_to_rect(src, d.x, d.y,
                                                      d.destination_clip.value_or(full_game::Rect{0, 0, 640, 480}));
    if (!c.visible) return true;
    begin_pass(target);
    vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, blit_pipeline_);
    const int cw = c.destination.right - c.destination.left, ch = c.destination.bottom - c.destination.top;
    for (const auto& tile : t->tiles) {
        // The part of the clipped source rectangle inside this tile.
        const int l = std::max(c.source.left, tile.x), r = std::min(c.source.left + cw, tile.x + int(tile.image.width));
        const int tp = std::max(c.source.top, tile.y), b = std::min(c.source.top + ch, tile.y + int(tile.image.height));
        if (l >= r || tp >= b) continue;
        const int dx = c.destination.left + (l - c.source.left), dy = c.destination.top + (tp - c.source.top);
        BlitConstants k{{dx, dy, dx + (r - l), dy + (b - tp)}, {l - tile.x, tp - tile.y}, d.color_keyed ? 1 : 0, 0};
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, blit_pipeline_layout_, 0, 1, &tile.set, 0,
                                nullptr);
        vkCmdPushConstants(cmd_, blit_pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(k), &k);
        vkCmdDraw(cmd_, 4, 1, 0, 0);
    }
    return true;
}

bool VulkanScene::draw(const full_game::ResolvedDraw& draw, std::string& error) {
    return record_blit(frame_, draw, error);
}

bool VulkanScene::write_pixels(const display::PackedFrameSnapshot& p, int x, int y, std::string& error) {
    if (!p.valid() || x < 0 || y < 0 || x > 640 || y > 480 || p.width > std::size_t(640 - x) ||
        p.height > std::size_t(480 - y)) {
        error = "movie pixels outside the frame"; return false;
    }
    std::vector<std::uint8_t> bgra(p.width * p.height * 4);
    if (!display::restore_packed_frame(p, bgra, p.width * 4, FrameScene::kFormat)) {
        error = "movie pixel format unsupported"; return false;
    }
    VkDeviceSize offset = 0;
    if (!begin(error) || !stage(bgra.data(), bgra.size(), offset, error)) return false;
    upload(frame_, offset, std::uint32_t(x), std::uint32_t(y), std::uint32_t(p.width), std::uint32_t(p.height));
    return true;
}

bool VulkanScene::record_movie(const Image& target, const bink32_recovered::BinkNativeYuVaFrame& f,
                               std::string& error) {
    if (!f.width || !f.height || f.width > target.width || f.height > target.height) {
        error = "invalid native movie geometry"; return false;
    }
    const auto cw = (f.width + 1) / 2, ch = (f.height + 1) / 2;
    if (f.planes[0].size() != f.width * f.height || f.planes[3].size() != f.width * f.height ||
        f.planes[1].size() != cw * ch || f.planes[2].size() != cw * ch) {
        error = "native movie planes have the wrong size"; return false;
    }
    if (!begin(error)) return false;
    end_pass();
    const std::uint32_t widths[4] = {std::uint32_t(f.width), std::uint32_t(cw), std::uint32_t(cw), std::uint32_t(f.width)};
    const std::uint32_t heights[4] = {std::uint32_t(f.height), std::uint32_t(ch), std::uint32_t(ch), std::uint32_t(f.height)};
    for (int i = 0; i < 4; ++i) {
        VkDeviceSize offset = 0;
        if (!stage(f.planes[i].data(), f.planes[i].size(), offset, error)) return false;
        upload(planes_[i], offset, 0, 0, widths[i], heights[i]);
    }
    // The shader blends over the target as it was before this movie frame.
    copy_image(target, backdrop_, std::uint32_t(f.width), std::uint32_t(f.height));
    begin_pass(target);
    MovieConstants k{{0, 0, int(f.width), int(f.height)}};
    vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, movie_pipeline_);
    vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, movie_pipeline_layout_, 0, 1, &movie_set_, 0,
                            nullptr);
    vkCmdPushConstants(cmd_, movie_pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(k), &k);
    vkCmdDraw(cmd_, 4, 1, 0, 0);
    end_pass();
    return true;
}

bool VulkanScene::write_yuva(const bink32_recovered::BinkNativeYuVaFrame& f, std::string& error) {
    return record_movie(frame_, f, error);
}

bool VulkanScene::create_surface_image(Image& out, std::uint32_t w, std::uint32_t h, std::string& error) {
    return create_image(out, w, h, kFormat,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT, error);
}

full_game::FrameScene::Surface VulkanScene::create_surface(int width, int height, std::string& error) {
    if (width <= 0 || height <= 0 || width > int(kWidth) || height > int(kHeight)) {
        error = "invalid movie surface size"; return 0;
    }
    Image image{};
    if (!create_surface_image(image, std::uint32_t(width), std::uint32_t(height), error)) { destroy(image); return 0; }
    // Black, like a freshly allocated CPU movie surface.
    end_pass();
    const VkClearColorValue black{};
    vkCmdClearColorImage(cmd_, image.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &kRange);
    barrier();
    surfaces_.emplace(next_surface_, image);
    error.clear();
    return next_surface_++;
}

full_game::FrameScene::Surface VulkanScene::duplicate_surface(Surface source, std::string& error) {
    const auto it = surfaces_.find(source);
    if (it == surfaces_.end()) { error = "unknown movie surface"; return 0; }
    const auto w = it->second.width, h = it->second.height;
    Image image{};
    if (!create_surface_image(image, w, h, error)) { destroy(image); return 0; }
    copy_image(surfaces_.at(source), image, w, h);
    surfaces_.emplace(next_surface_, image);
    error.clear();
    return next_surface_++;
}

bool VulkanScene::write_surface(Surface surface, const bink32_recovered::BinkNativeYuVaFrame& f, std::string& error) {
    const auto it = surfaces_.find(surface);
    if (it == surfaces_.end()) { error = "unknown movie surface"; return false; }
    return record_movie(it->second, f, error);
}

bool VulkanScene::draw_surface(Surface surface, int x, int y, std::string& error) {
    const auto it = surfaces_.find(surface);
    if (it == surfaces_.end()) { error = "unknown movie surface"; return false; }
    const auto& image = it->second;
    if (x < 0 || y < 0 || x > 640 || y > 480 || image.width > std::uint32_t(640 - x) ||
        image.height > std::uint32_t(480 - y)) {
        error = "movie pixels outside the frame"; return false;
    }
    if (!begin(error)) return false;
    copy_image(image, frame_, image.width, image.height, x, y);
    return true;
}

void VulkanScene::release_surface(Surface surface) noexcept {
    const auto it = surfaces_.find(surface);
    if (it == surfaces_.end() || !vk_.device) return;
    // Recorded or in-flight commands may still use it: destroy it after the
    // next completed submission.
    retired_images_.push_back(it->second);
    surfaces_.erase(it);
}

void VulkanScene::save(Slot s) {
    std::string error;
    if (!begin(error)) return;
    copy_image(frame_, slot_image(s));
    slot_valid_[std::size_t(s)] = true;
}

bool VulkanScene::restore(Slot s) {
    std::string error;
    if (!has(s) || !begin(error)) return false;
    copy_image(slot_image(s), frame_);
    return true;
}

void VulkanScene::copy(Slot from, Slot to) {
    if (from == to) return;
    if (!has(from)) { forget(to); return; }
    std::string error;
    if (!begin(error)) return;
    copy_image(slot_image(from), slot_image(to));
    slot_valid_[std::size_t(to)] = true;
}

void VulkanScene::forget(Slot s) { slot_valid_[std::size_t(s)] = false; }
bool VulkanScene::has(Slot s) const { return slot_valid_[std::size_t(s)]; }

bool VulkanScene::compose_overlay(Slot base, const full_game::ResolvedDraw& draw, std::string& error) {
    if (!has(base)) { error = "overlay base frame missing"; return false; }
    if (!begin(error)) return false;
    copy_image(slot_image(base), overlay_);
    return record_blit(overlay_, draw, error);
}

bool VulkanScene::submit(std::string& error) {
    if (!recording_) return true;
    // About 8 MiB of preloaded bitmaps per frame (~1 ms of copying).
    upload_preloaded(8u << 20);
    end_pass();
    barrier();
    if (!vk_ok(vkEndCommandBuffer(cmd_), "end scene commands", error)) return false;
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    info.commandBufferCount = 1;
    info.pCommandBuffers = &cmd_;
    recording_ = false;
    if (!vk_ok(vkQueueSubmit(vk_.queue, 1, &info, fence_), "submit scene", error)) return false;
    in_flight_ = true;
    ++submissions_;
    return true;
}

bool VulkanScene::read(display::PackedFrameSnapshot& out, std::string& error) {
    return read_image(frame_, out, error);
}

bool VulkanScene::read_image(const Image& image, display::PackedFrameSnapshot& out, std::string& error) {
    if (!begin(error)) return false;
    end_pass();
    VkBufferImageCopy region{};
    region.imageSubresource = kLayers;
    region.imageExtent = {kWidth, kHeight, 1};
    vkCmdCopyImageToBuffer(cmd_, image.image, VK_IMAGE_LAYOUT_GENERAL, readback_.buffer, 1, &region);
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0,
                         nullptr, 0, nullptr);
    if (!submit(error) || !wait(error)) return false;
    out.format = FrameScene::kFormat;
    out.width = kWidth;
    out.height = kHeight;
    const auto* bytes = static_cast<const std::uint8_t*>(readback_.mapped);
    out.pixels.assign(bytes, bytes + std::size_t(kWidth) * kHeight * 4);
    error.clear();
    return true;
}

void VulkanScene::release_bitmaps() noexcept {
    // The game frees an activity's bitmaps when it leaves it. GPU copies stay
    // cached (bounded by texture_budget_) so going back is instant.
    if (vk_.device) trim_textures(0);
}

}  // namespace btb::enhanced
