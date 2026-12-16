#pragma once
// Native Vulkan FrameScene. Every game rendering operation becomes Vulkan
// work on a 640x480 image: bitmaps are textures drawn as quads, saved frames
// are image copies, native Bink frames are converted in a fragment shader.
// No CPU frame composition. Platform-neutral: the presenter supplies the
// device and queue, tests run it headless.
#include "btb/bmp_decoder.hpp"
#include "btb/frame_scene.hpp"

#include <vulkan/vulkan.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace btb::enhanced {

struct VulkanDevice {
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    std::uint32_t family{};
};

// SPIR-V for the four entry points of shaders/scene.slang.
struct SceneShaders {
    std::span<const std::uint32_t> blit_vs, blit_ps, movie_vs, movie_ps;
};
// Reads blitVS/blitPS/movieVS/moviePS.spv; `storage` keeps the words alive.
bool load_scene_shaders(const std::filesystem::path& directory, std::array<std::vector<std::uint32_t>, 4>& storage,
                        SceneShaders& out, std::string& error);

// Images are kept in VK_IMAGE_LAYOUT_GENERAL; operations are separated by
// full memory barriers. At 640x480 this costs nothing and keeps it simple.
class VulkanScene final : public full_game::FrameScene {
public:
    static constexpr VkFormat kFormat = VK_FORMAT_B8G8R8A8_UNORM;
    static constexpr std::uint32_t kWidth = 640, kHeight = 480;

    VulkanScene() = default;
    // Tests only: split bitmaps into tiles no larger than this (default: the
    // device's maxImageDimension2D) and keep at most this many texture bytes.
    void set_limits_for_testing(std::uint32_t max_tile, VkDeviceSize texture_budget) noexcept {
        tile_override_ = max_tile;
        texture_budget_ = texture_budget;
    }
    ~VulkanScene() override;
    VulkanScene(const VulkanScene&) = delete;
    VulkanScene& operator=(const VulkanScene&) = delete;

    bool initialize(const VulkanDevice& device, const SceneShaders& shaders, std::string& error);
    void shutdown() noexcept;

    // FrameScene
    bool clear(std::uint32_t color, std::string& error) override;
    bool draw(const full_game::ResolvedDraw& draw, std::string& error) override;
    bool write_pixels(const display::PackedFrameSnapshot& pixels, int x, int y,
                      std::string& error) override;
    bool write_yuva(const bink32_recovered::BinkNativeYuVaFrame& frame, std::string& error) override;
    Surface create_surface(int width, int height, std::string& error) override;
    Surface duplicate_surface(Surface source, std::string& error) override;
    bool write_surface(Surface surface, const bink32_recovered::BinkNativeYuVaFrame& frame,
                       std::string& error) override;
    bool draw_surface(Surface surface, int x, int y, std::string& error) override;
    void release_surface(Surface surface) noexcept override;
    void save(Slot slot) override;
    bool restore(Slot slot) override;
    void copy(Slot from, Slot to) override;
    void forget(Slot slot) override;
    [[nodiscard]] bool has(Slot slot) const override;
    bool read(display::PackedFrameSnapshot& out, std::string& error) override;
    void release_bitmaps() noexcept override;
    // Decodes the files on background threads; submit() uploads the results
    // a little at a time, so every bitmap is on the GPU before it is needed.
    void preload(std::vector<std::filesystem::path> files) override;
    [[nodiscard]] std::size_t preload_remaining() const;

    // Presentation. Overlay = a slot with one more bitmap drawn on top
    // (the late-sampled cursor); it never changes the frame or the slots.
    bool compose_overlay(Slot base, const full_game::ResolvedDraw& draw, std::string& error);
    bool read_overlay(display::PackedFrameSnapshot& out, std::string& error) { return read_image(overlay_, out, error); }
    // Submit everything recorded so far. The frame (and overlay) can then be
    // read by transfer commands submitted later to the same queue.
    bool submit(std::string& error);
    [[nodiscard]] VkImage frame_image() const noexcept { return frame_.image; }
    [[nodiscard]] VkImage overlay_image() const noexcept { return overlay_.image; }
    [[nodiscard]] VkImage image(Slot s) const noexcept { return slots_[static_cast<std::size_t>(s)].image; }
    [[nodiscard]] std::uint64_t submissions() const noexcept { return submissions_; }

private:
    struct Image {
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view{};
        std::uint32_t width{}, height{};
    };
    // Device-local memory shared by many bitmap textures (one allocation per
    // 64 MiB instead of one per bitmap). Space is reused once every texture
    // placed in a block is gone.
    struct Block {
        VkDeviceMemory memory{};
        VkDeviceSize size{}, used{};
        std::uint32_t type{}, live{};
    };
    struct Tile {
        Image image{};
        std::size_t block{static_cast<std::size_t>(-1)};  // set once bound
        VkDescriptorSet set{};
        std::int32_t x{}, y{};  // position in the bitmap
    };
    // A bitmap wider or taller than the GPU's image limit (some original
    // sprite strips are 14803 pixels wide) is stored as several tiles.
    struct Texture {
        std::vector<Tile> tiles{};
        std::int32_t width{}, height{};
        VkDeviceSize bytes{};
        std::uint64_t last_used{};
    };
    struct Buffer {
        VkBuffer buffer{};
        VkDeviceMemory memory{};
        void* mapped{};
        VkDeviceSize size{};
    };

    bool create_image(Image& out, std::uint32_t w, std::uint32_t h, VkFormat format,
                      VkImageUsageFlags usage, std::string& error);
    void destroy(Image& image) noexcept;
    bool create_buffer(Buffer& out, VkDeviceSize size, VkBufferUsageFlags usage, std::string& error);
    void destroy(Buffer& buffer) noexcept;
    bool memory_type(std::uint32_t allowed, VkMemoryPropertyFlags wanted, std::uint32_t& index) const;
    bool create_pipelines(const SceneShaders& shaders, std::string& error);
    bool begin(std::string& error);
    void end_pass();
    void begin_pass(const Image& target);
    void barrier();
    // Copy bytes into the staging ring; returns its buffer offset.
    bool stage(const void* bytes, VkDeviceSize size, VkDeviceSize& offset, std::string& error);
    void upload(const Image& image, VkDeviceSize offset, std::uint32_t x, std::uint32_t y,
                std::uint32_t w, std::uint32_t h);
    void copy_image(const Image& from, const Image& to, std::uint32_t w = kWidth, std::uint32_t h = kHeight,
                    std::int32_t x = 0, std::int32_t y = 0);
    bool record_movie(const Image& target, const bink32_recovered::BinkNativeYuVaFrame& frame, std::string& error);
    bool create_surface_image(Image& out, std::uint32_t w, std::uint32_t h, std::string& error);
    bool texture(const full_game::ResolvedDraw& draw, Texture*& out, std::string& error);
    bool add_texture(const std::filesystem::path& path, display::DecodedBitmap& decoded, Texture*& out,
                     std::string& error);
    void upload_preloaded(VkDeviceSize byte_budget);
    void stop_preload() noexcept;
    static std::string preload_key(const std::filesystem::path& path);
    bool create_tile(Tile& tile, std::uint32_t w, std::uint32_t h, std::string& error);
    void retire(Texture& texture);
    void destroy_tile(Tile& tile) noexcept;
    void trim_textures(VkDeviceSize incoming);
    bool record_blit(const Image& target, const full_game::ResolvedDraw& draw, std::string& error);
    bool wait(std::string& error);
    bool read_image(const Image& image, display::PackedFrameSnapshot& out, std::string& error);
    Image& slot_image(Slot s) { return slots_[static_cast<std::size_t>(s)]; }

    VulkanDevice vk_{};
    VkCommandPool pool_{};
    VkCommandBuffer cmd_{};
    VkFence fence_{};
    bool recording_{}, in_flight_{};
    const Image* target_{};  // open render pass
    std::uint64_t submissions_{};

    Image frame_{}, overlay_{}, backdrop_{};
    std::array<Image, kSlots> slots_{};
    std::array<bool, kSlots> slot_valid_{};
    std::array<Image, 4> planes_{};  // Y, U, V, A at the largest movie size
    std::unordered_map<Surface, Image> surfaces_{};
    std::vector<Image> retired_images_{};
    Surface next_surface_{1};
    VkDescriptorSet movie_set_{};

    Buffer staging_{};
    VkDeviceSize staging_used_{};
    std::vector<Buffer> retired_staging_{};
    Buffer readback_{};

    VkDescriptorSetLayout blit_layout_{}, movie_layout_{};
    VkPipelineLayout blit_pipeline_layout_{}, movie_pipeline_layout_{};
    VkPipeline blit_pipeline_{}, movie_pipeline_{};
    VkDescriptorPool pool_descriptors_{};
    VkDescriptorPool movie_descriptors_{};
    // Textures belong to files (preload knows files, not game handles);
    // draws find theirs through by_bitmap_, indexed by BitmapRef id, so the
    // frame path never builds or hashes a path. Entries point into
    // textures_ (node-based: stable) and are cleared when one is evicted.
    std::unordered_map<std::string, Texture> textures_{};  // by preload_key()
    std::vector<Texture*> by_bitmap_{};
    std::vector<Tile> retired_tiles_{};
    std::vector<Block> blocks_{};
    VkDeviceSize texture_bytes_{};
    // All the original art is about 410 MiB decoded: it is preloaded and
    // stays on the GPU. Past this budget the least recently used goes first.
    VkDeviceSize texture_budget_{768ull << 20};
    std::uint32_t max_tile_{}, tile_override_{};
    std::uint64_t recording_id_{};

    // Preloading: workers take files from preload_queue_ and put decoded
    // bitmaps in preload_ready_ (keyed by lower-case path).
    mutable std::mutex preload_mutex_;
    std::condition_variable preload_wake_;
    std::vector<std::filesystem::path> preload_queue_;
    std::unordered_map<std::string, display::DecodedBitmap> preload_ready_;
    std::unordered_map<std::string, std::filesystem::path> preload_paths_;  // key -> real path
    std::vector<std::thread> preload_workers_;
    std::size_t preload_busy_{};
    bool preload_stop_{};
};

}  // namespace btb::enhanced
