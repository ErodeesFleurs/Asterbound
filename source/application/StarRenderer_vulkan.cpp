#include <vulkan/vulkan.h>
#include <shaderc/shaderc.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include "imgui.h"
#include "imgui_impl_vulkan.h"

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

import std;
import star.application;
import star.renderer_vulkan;
import star.vulkan_output_shader;
import star.renderer;
import star.render_graph;
import star.resource_budget;
import star.logging;
import star.format;
import star.file;
import star.io_device;
import star.byte_array;
import star.bytes;
import star.xx_hash;
import star.string;
import star.list;
import star.hash;
import star.map;
import star.set;
import star.rect;
import star.json;
import star.json_codec;
import star.json_extra;
import star.json_schema;
import star.image;
import star.texture_atlas;
import star.casting;
import star.ref_ptr;
import star.type_identity;
import star.vector;
import star.matrix3;
import star.math_common;
import star.bi_map;

namespace Star {
namespace {
template <typename T>
using Result = std::expected<T, StarException>;
struct SurfaceFormatUnavailableTag {
    static constexpr std::string_view name() {
        return "SurfaceFormatUnavailable";
    }
};
using SurfaceFormatUnavailable = StarError<SurfaceFormatUnavailableTag, RendererException>;
struct VulkanAllocationFailureTag {
    static constexpr std::string_view name() {
        return "VulkanAllocationFailure";
    }
};
using VulkanAllocationFailure = StarError<VulkanAllocationFailureTag, RendererException>;
std::unexpected<StarException> vkError(std::string_view operation, VkResult result) {
    if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
        return std::unexpected<StarException>(
            VulkanAllocationFailure::format("Vulkan {} failed ({})", operation,
                                            static_cast<int>(result)));
    return std::unexpected<StarException>(
        RendererException::format("Vulkan {} failed ({})", operation, static_cast<int>(result)));
}
#define VK_REQUIRE(expression)                                                                     \
    do {                                                                                           \
        auto vkResult = (expression);                                                              \
        if (vkResult != VK_SUCCESS)                                                                \
            return vkError(#expression, vkResult);                                                 \
    } while (false)
#define RENDER_REQUIRE(expression)                                                                 \
    do {                                                                                           \
        auto operationResult = (expression);                                                       \
        if (!operationResult)                                                                      \
            return std::unexpected(std::move(operationResult.error()));                            \
    } while (false)

// Only native handles cross this boundary, never an owner of Device. A final
// release can enqueue them only after all retained geometry and frame pins
// have gone away. Frame::reset releases pins only after GPU completion.
struct ImageStorage {
    VkImage handle = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageView sampledView = VK_NULL_HANDLE;
    VkImageView srgbView = VK_NULL_HANDLE;
    std::uint64_t textureBytes = 0;
    std::uint64_t atlasBytes = 0;
};
struct BufferStorage {
    VkBuffer handle;
    VmaAllocation allocation;
    bool mapped;
};
struct PipelineStorage {
    VkPipeline pipeline;
};
struct EffectStorage {
    VkPipelineLayout layout;
    VkDescriptorSetLayout descriptors;
    std::array<VkShaderModule, 6> shaders;
};
using RetiredStorage = std::variant<ImageStorage, BufferStorage, PipelineStorage, EffectStorage>;

struct Device {
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice logical = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkSemaphore timeline = VK_NULL_HANDLE;
    std::uint64_t lastSubmission = 0;
    bool const traceFrames = std::getenv("ASTERBOUND_VK_STATS") != nullptr;
    std::uint32_t family = 0;
    std::uint64_t timestampMask = 0;
    VkPhysicalDeviceProperties properties{};
    VkPipelineCache pipelineCache = VK_NULL_HANDLE;
    String pipelineCacheFile;
    std::optional<std::uint64_t> loadedCacheDigest;
    std::uint64_t pipelinesCreated = 0;
    std::uint64_t pipelineFeedbackCount = 0;
    std::uint64_t pipelineCacheHits = 0;
    VmaAllocator allocator = VK_NULL_HANDLE;
    bool sampleShading = false;
    bool computeQueue = false;
    bool bounceStorage = false;
    bool portability = false;
    bool swapchainColorspace = false;
    bool hdrMetadata = false;
    std::array<VkSampler, 4> samplers{};
    ResourceBudget budget;
    std::shared_ptr<ResourceLedger> ledger;
    std::uint64_t lightMapBytes = 0;
    std::uint64_t textureBytes = 0;
    std::uint64_t atlasBytes = 0;
    std::deque<RetiredStorage> pending;
    bool shuttingDown = false;

    ResourceUsage residency() const {
        return {.imageBytes = lightMapBytes,
                .textureBytes = textureBytes,
                .atlasBytes = atlasBytes,
                .pendingRetirements = pending.size()};
    }

    void charge(ImageStorage& image, std::uint64_t textures, std::uint64_t atlases) {
        image.textureBytes = textures;
        image.atlasBytes = atlases;
        textureBytes += textures;
        atlasBytes += atlases;
        if (ledger)
            ledger->add({.textureBytes = textures, .atlasBytes = atlases});
    }

    void destroy(ImageStorage const& image) {
        for (auto view : {image.sampledView, image.srgbView, image.view})
            if (view)
                vkDestroyImageView(logical, view, nullptr);
        vmaDestroyImage(allocator, image.handle, image.allocation);
        textureBytes -= image.textureBytes;
        atlasBytes -= image.atlasBytes;
        if (ledger && (image.textureBytes || image.atlasBytes))
            ledger->remove({.textureBytes = image.textureBytes, .atlasBytes = image.atlasBytes});
    }
    void destroy(BufferStorage const& buffer) {
        if (buffer.mapped)
            vmaUnmapMemory(allocator, buffer.allocation);
        vmaDestroyBuffer(allocator, buffer.handle, buffer.allocation);
    }
    void destroy(PipelineStorage const& pipeline) {
        vkDestroyPipeline(logical, pipeline.pipeline, nullptr);
    }
    void destroy(EffectStorage const& effect) {
        if (effect.layout)
            vkDestroyPipelineLayout(logical, effect.layout, nullptr);
        if (effect.descriptors)
            vkDestroyDescriptorSetLayout(logical, effect.descriptors, nullptr);
        for (auto shader : effect.shaders)
            if (shader)
                vkDestroyShaderModule(logical, shader, nullptr);
    }

    void defer(RetiredStorage storage) {
        // After the renderer drains, externally held textures can still own
        // this device. There will be no more frames to service their queue.
        if (shuttingDown) {
            std::visit([&](auto const& item) { destroy(item); }, storage);
            if (ledger)
                ledger->add({.retired = 1});
            return;
        }
        pending.push_back(storage);
        if (ledger)
            ledger->add({.pendingRetirements = 1});
    }

    void collect(std::size_t limit) {
        auto count = std::min(limit, pending.size());
        for (std::size_t i = 0; i < count; ++i) {
            std::visit([&](auto const& item) { destroy(item); }, pending.front());
            pending.pop_front();
        }
        if (ledger && count) {
            ledger->remove({.pendingRetirements = count});
            ledger->add({.retired = count});
        }
    }

    Result<VkSampler> sampler_for(TextureAddressing addressing, TextureFiltering filtering) {
        // Image creation, including atlas allocation, runs on the native renderer thread.
        bool linear = filtering == TextureFiltering::Linear;
        bool wrap = addressing == TextureAddressing::Wrap;
        auto& cached = samplers[2 * linear + wrap];
        if (!cached) {
            VkSamplerCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            info.magFilter = info.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            info.addressModeU = info.addressModeV = info.addressModeW =
                wrap ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            VkSampler sampler = VK_NULL_HANDLE;
            VK_REQUIRE(vkCreateSampler(logical, &info, nullptr, &sampler));
            cached = sampler;
        }
        return cached;
    }

    ~Device() {
        if (logical) {
            vkDeviceWaitIdle(logical);
            for (auto sampler : samplers)
                if (sampler)
                    vkDestroySampler(logical, sampler, nullptr);
            if (timeline)
                vkDestroySemaphore(logical, timeline, nullptr);
            if (pipelineCache)
                vkDestroyPipelineCache(logical, pipelineCache, nullptr);
            if (allocator)
                vmaDestroyAllocator(allocator);
            vkDestroyDevice(logical, nullptr);
        }
        if (surface)
            vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance)
            vkDestroyInstance(instance, nullptr);
    }
};

// The native envelope also rejects files from a different byte order. Vulkan's
// own header is always little-endian and does not include the driver version.
struct PipelineCacheHeader {
    std::uint32_t magic;
    std::uint32_t driverVersion;
    std::uint64_t digest;
};
static_assert(sizeof(PipelineCacheHeader) == 16);
constexpr std::uint32_t PIPELINE_CACHE_MAGIC = 0x314b5641;  // AVK1
constexpr std::size_t MAX_PIPELINE_CACHE_FILE = 64uz * 1024 * 1024;
constexpr std::size_t VULKAN_CACHE_HEADER_SIZE = 16 + VK_UUID_SIZE;

bool compatible_pipeline_cache(std::span<char const> data, VkPhysicalDeviceProperties const& gpu) {
    std::array<std::uint32_t, 4> fields{to_little_endian<std::uint32_t>(VULKAN_CACHE_HEADER_SIZE),
                                        to_little_endian<std::uint32_t>(
                                            VK_PIPELINE_CACHE_HEADER_VERSION_ONE),
                                        to_little_endian(gpu.vendorID),
                                        to_little_endian(gpu.deviceID)};
    return data.size() >= VULKAN_CACHE_HEADER_SIZE &&
           std::memcmp(data.data(), fields.data(), sizeof(fields)) == 0 &&
           std::memcmp(data.data() + sizeof(fields), gpu.pipelineCacheUUID, VK_UUID_SIZE) == 0;
}

ByteArray read_pipeline_cache(Device const& device) {
    auto file = File::open(device.pipelineCacheFile, IOMode::Read);
    if (!file)
        return {};
    auto size = (*file)->size();
    if (!size || std::cmp_less(*size, sizeof(PipelineCacheHeader) + VULKAN_CACHE_HEADER_SIZE) ||
        std::cmp_greater(*size, MAX_PIPELINE_CACHE_FILE))
        return {};
    auto bytes = (*file)->read_bytes(static_cast<std::size_t>(*size));
    if (!bytes || bytes->size() != static_cast<std::size_t>(*size))
        return {};
    PipelineCacheHeader header;
    std::memcpy(&header, bytes->span().data(), sizeof(header));
    std::span<char const> data = bytes->span().subspan(sizeof(header));
    if (header.magic != PIPELINE_CACHE_MAGIC ||
        header.driverVersion != device.properties.driverVersion ||
        !compatible_pipeline_cache(data, device.properties) || header.digest != xx_hash3(data))
        return {};
    return std::move(*bytes);
}

void initialize_pipeline_cache(Device& device, Logger& logger) {
    std::unique_ptr<char, decltype(&SDL_free)> directory{SDL_GetPrefPath("Asterbound", "cache"),
                                                         &SDL_free};
    VkPipelineCacheCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    VkPipelineCache cache;
    if (directory) {
        device.pipelineCacheFile =
            String(std::string_view(directory.get())) + "vulkan-pipelines.cache";
        if (File::is_regular_file(device.pipelineCacheFile).value_or(false)) {
            auto bytes = read_pipeline_cache(device);
            if (!bytes.empty()) {
                auto data = bytes.span().subspan(sizeof(PipelineCacheHeader));
                info.initialDataSize = data.size();
                info.pInitialData = data.data();
                auto result = vkCreatePipelineCache(device.logical, &info, nullptr, &cache);
                if (result == VK_SUCCESS) {
                    device.pipelineCache = cache;
                    PipelineCacheHeader header;
                    std::memcpy(&header, bytes.span().data(), sizeof(header));
                    device.loadedCacheDigest = header.digest;
                    (void)logger.info("Vulkan pipeline cache: loaded {} bytes", data.size());
                    return;
                }
                (void)logger.warn("Vulkan pipeline cache: driver rejected data ({})",
                                  static_cast<int>(result));
                info.initialDataSize = 0;
                info.pInitialData = nullptr;
            } else {
                (void)logger.warn("Vulkan pipeline cache: ignoring invalid or incompatible file");
            }
        }
    } else {
        (void)logger.warn("Vulkan pipeline cache: memory only ({})", SDL_GetError());
    }

    auto result = vkCreatePipelineCache(device.logical, &info, nullptr, &cache);
    if (result == VK_SUCCESS) {
        device.pipelineCache = cache;
        (void)logger.info("Vulkan pipeline cache: cold start");
    } else {
        (void)logger.warn("Vulkan pipeline cache: disabled ({})", static_cast<int>(result));
    }
}

void save_pipeline_cache(Device const& device, Logger& logger) {
    if (!device.pipelineCache)
        return;
    (void)logger.info("Vulkan pipeline cache: {} application hits, {} valid feedback reports, "
                      "{} renderer pipelines created",
                      device.pipelineCacheHits, device.pipelineFeedbackCount,
                      device.pipelinesCreated);
    if (device.pipelineCacheFile.empty())
        return;
    std::size_t size = 0;
    auto result = vkGetPipelineCacheData(device.logical, device.pipelineCache, &size, nullptr);
    if (result != VK_SUCCESS || size < VULKAN_CACHE_HEADER_SIZE ||
        size > MAX_PIPELINE_CACHE_FILE - sizeof(PipelineCacheHeader)) {
        (void)logger.warn("Vulkan pipeline cache: skipping export (result {}, {} bytes)",
                          static_cast<int>(result), size);
        return;
    }
    ByteArray bytes;
    bytes.resize(sizeof(PipelineCacheHeader) + size);
    auto data = bytes.span().subspan(sizeof(PipelineCacheHeader));
    result = vkGetPipelineCacheData(device.logical, device.pipelineCache, &size, data.data());
    if (result != VK_SUCCESS || size != data.size() ||
        !compatible_pipeline_cache(data, device.properties)) {
        (void)logger.warn("Vulkan pipeline cache: invalid export ({})", static_cast<int>(result));
        return;
    }
    PipelineCacheHeader header{PIPELINE_CACHE_MAGIC, device.properties.driverVersion,
                               xx_hash3(std::span<char const>(data))};
    if (device.loadedCacheDigest == header.digest)
        return;
    std::memcpy(bytes.span().data(), &header, sizeof(header));
    auto suffix = String(std::format(".{}.new", SDL_GetPerformanceCounter()));
    if (auto saved = File::overwrite_file_with_rename(bytes, device.pipelineCacheFile, suffix);
        saved)
        (void)logger.info("Vulkan pipeline cache: saved {} bytes", size);
    else
        (void)logger.warn("Vulkan pipeline cache: save failed ({})", saved.error().what());
}

struct Buffer {
    std::shared_ptr<Device> device;
    VkBuffer handle = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    // Mapped memory is an unavoidable Vulkan C ABI boundary, never a borrowed API.
    void* mapped = nullptr;
    ~Buffer() {
        if (allocation)
            device->defer(BufferStorage{handle, allocation, mapped != nullptr});
    }
};
Result<std::shared_ptr<Buffer>> make_buffer(std::shared_ptr<Device> const& device,
                                            VkDeviceSize size, VkBufferUsageFlags usage) {
    auto buffer = std::make_shared<Buffer>();
    buffer->device = device;
    buffer->size = std::max<VkDeviceSize>(size, 16);
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = buffer->size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    allocation.flags = (usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT)
                           ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                           : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
    // The upload and readback paths rely on coherent memory and existing synchronization.
    allocation.requiredFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VK_REQUIRE(vmaCreateBuffer(device->allocator, &info, &allocation, &buffer->handle,
                               &buffer->allocation, nullptr));
    VK_REQUIRE(vmaMapMemory(device->allocator, buffer->allocation, &buffer->mapped));
    return buffer;
}
struct Upload {
    Vec2U offset;
    Vec2U size;
    std::vector<std::uint8_t> bytes;
};
struct ImageUse {
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkAccessFlags access = 0;
};
constexpr ImageUse TRANSFER_WRITE{VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
constexpr ImageUse TRANSFER_READ{VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT};
constexpr ImageUse SAMPLE_TEXTURE{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                  VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                  VK_ACCESS_SHADER_READ_BIT};
constexpr ImageUse COMPUTE_WRITE{VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 VK_ACCESS_SHADER_WRITE_BIT};
constexpr VkImageUsageFlags IMAGE_USAGE =
    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
constexpr ImageUse COLOR_WRITE{VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
constexpr ImageUse COLOR_LOAD_STORE{COLOR_WRITE.layout, COLOR_WRITE.stage,
                                    VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | COLOR_WRITE.access};

// The acquired image is one physical resource with successive logical versions.
// Compile once per composition path; the initial layout belongs to the actual
// swapchain image and is only known after acquire.
struct PresentationPlan {
    std::array<ImageUse, 3> uses{};
    unsigned count = 0;

    static std::expected<PresentationPlan, std::string> compile(bool overlay) {
        RenderGraph graph;
        auto source = graph.resource("Presentation source", true);
        auto acquired = graph.resource("Acquired swap image", true);
        auto copied = graph.resource("Blitted swap image");
        auto composed = graph.resource("Composited swap image");
        auto blit = graph.pass("Display transfer");
        auto gui = graph.pass("Window overlay");
        auto release = graph.pass("Release to WSI", true);
        graph.read(blit, source);
        graph.read(blit, acquired);
        graph.write(blit, copied);
        graph.read(gui, copied);
        graph.write(gui, composed);
        graph.read(release, overlay ? composed : copied);
        auto plan = graph.compile();
        if (!plan)
            return std::unexpected(std::move(plan.error()));
        PresentationPlan result;
        for (auto pass : plan->order()) {
            auto& use = result.uses[result.count++];
            if (pass == blit)
                use = TRANSFER_WRITE;
            else if (pass == gui)
                use = COLOR_LOAD_STORE;
            else
                use = {VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0};
        }
        return result;
    }
};

void transition(VkCommandBuffer command, VkImage image, ImageUse previous, ImageUse next) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = previous.access;
    barrier.dstAccessMask = next.access;
    barrier.oldLayout = previous.layout;
    barrier.newLayout = next.layout;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(command, previous.stage, next.stage, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);
}

struct GpuImage : ImageStorage {
    std::shared_ptr<Device> device;
    bool opaque = false;
    VkSampler sampler = VK_NULL_HANDLE;
    Vec2U size;
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    bool storage = false;
    ImageUse use;
    TextureFiltering filtering = TextureFiltering::Nearest;
    TextureAddressing addressing = TextureAddressing::Clamp;
    std::vector<Upload> pending;
    // This physical image may be several publications behind the effect's current binding.
    // Only recorded RGB_F uploads have a shadow; pending replacements own their bytes instead.
    std::unique_ptr<std::uint8_t[]> lightMap;

    void retain_light_map(std::size_t bytes) {
        if (lightMap || !device->budget.textureBytes || !device->budget.imageBytes)
            return;
        auto limit = device->budget.imageBytes;
        auto used = device->ledger ? device->ledger->usage().imageBytes : device->lightMapBytes;
        if (used >= limit || bytes > limit - used)
            return;
        lightMap = std::make_unique_for_overwrite<std::uint8_t[]>(bytes);
        device->lightMapBytes += bytes;
        if (device->ledger)
            device->ledger->add({.imageBytes = bytes});
    }
    std::uint64_t forget_light_map() {
        if (!lightMap)
            return 0;
        auto bytes = std::uint64_t(size[0]) * size[1] * bytes_per_pixel(PixelFormat::RGB_F);
        lightMap.reset();
        device->lightMapBytes -= bytes;
        if (device->ledger)
            device->ledger->remove({.imageBytes = bytes});
        return bytes;
    }
    std::uint64_t payload_bytes() const {
        return std::uint64_t(size[0]) * size[1] *
               (format == VK_FORMAT_R32G32B32A32_SFLOAT ? 16 : 4);
    }
    ~GpuImage() {
        forget_light_map();
        if (allocation)
            device->defer(static_cast<ImageStorage const&>(*this));
    }
};
Result<std::shared_ptr<GpuImage>> make_image(std::shared_ptr<Device> const& device, Vec2U size,
                                             VkFormat format, VkSampleCountFlagBits samples,
                                             TextureAddressing addressing,
                                             TextureFiltering filtering, bool storage = false) {
    if (!size[0] || !size[1] || size[0] > device->properties.limits.maxImageDimension2D ||
        size[1] > device->properties.limits.maxImageDimension2D)
        return std::unexpected(
            RendererException("Vulkan image dimensions are zero or exceed device limits"));
    auto flags = format == VK_FORMAT_R8G8B8A8_UNORM ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT
                                                    : VkImageCreateFlags(0);
    VkImageFormatProperties supported{};
    auto usage = IMAGE_USAGE | (storage ? VK_IMAGE_USAGE_STORAGE_BIT : VkImageUsageFlags{});
    auto support =
        vkGetPhysicalDeviceImageFormatProperties(device->physical, format, VK_IMAGE_TYPE_2D,
                                                 VK_IMAGE_TILING_OPTIMAL, usage, flags, &supported);
    if (support != VK_SUCCESS || !(supported.sampleCounts & samples))
        return std::unexpected(
            RendererException::format("Vulkan format {} does not support {} samples",
                                      static_cast<int>(format), static_cast<unsigned>(samples)));
    VkFormatProperties features;
    vkGetPhysicalDeviceFormatProperties(device->physical, format, &features);
    if (filtering == TextureFiltering::Linear &&
        !(features.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
        return std::unexpected(
            RendererException::format("Vulkan format {} does not support linear texture filtering",
                                      static_cast<int>(format)));
    auto image = std::make_shared<GpuImage>();
    image->device = device;
    image->size = size;
    image->format = format;
    image->samples = samples;
    image->addressing = addressing;
    image->filtering = filtering;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.flags = flags;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {size[0], size[1], 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = samples;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    image->storage = storage;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    allocation.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    VK_REQUIRE(vmaCreateImage(device->allocator, &info, &allocation, &image->handle,
                              &image->allocation, nullptr));
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = image->handle;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_REQUIRE(vkCreateImageView(device->logical, &view, nullptr, &image->view));
    auto sampler = device->sampler_for(addressing, filtering);
    if (!sampler)
        return std::unexpected(std::move(sampler.error()));
    image->sampler = *sampler;
    return image;
}
constexpr auto RGB_FLOAT_BYTES = bytes_per_pixel(PixelFormat::RGB_F);

struct UploadRegion {
    Vec2U offset;
    Vec2U size;
};

UploadRegion changed_light_map(ImageView const& pixels, std::span<std::uint8_t const> previous) {
    // Compare representations, not floats: custom effects can observe even signed zero.
    auto width = pixels.size[0];
    auto rowBytes = std::size_t(width) * RGB_FLOAT_BYTES;
    auto equal = [&](unsigned y, unsigned x, unsigned count) {
        auto offset = std::size_t(y) * rowBytes + std::size_t(x) * RGB_FLOAT_BYTES;
        return std::memcmp(previous.subspan(offset).data(), pixels.data.subspan(offset).data(),
                           std::size_t(count) * RGB_FLOAT_BYTES) == 0;
    };
    unsigned bottom = 0, top = pixels.size[1];
    while (bottom < top && equal(bottom, 0, width))
        ++bottom;
    if (bottom == top)
        return {{0, 0}, {0, 0}};
    while (top > bottom + 1 && equal(top - 1, 0, width))
        --top;

    // Only the columns outside the growing box can expand it. Stop scanning as soon as
    // both edges are dirty (the common case when the whole view scrolls).
    unsigned left = width, right = 0;
    for (unsigned y = bottom; y < top && (left || right < width); ++y) {
        if (left && !equal(y, 0, left)) {
            left = 0;
            while (equal(y, left, 1))
                ++left;
        }
        if (right < width && !equal(y, right, width - right)) {
            right = width;
            while (equal(y, right - 1, 1))
                --right;
        }
    }
    return {{left, bottom}, {right - left, top - bottom}};
}

void expand_rgb_float(std::span<std::uint8_t const> source, std::span<std::uint8_t> destination) {
    auto count = source.size() / RGB_FLOAT_BYTES;
    for (std::size_t i = 0; i < count; ++i) {
        std::array<float, 4> pixel{0, 0, 0, 1};
        std::memcpy(pixel.data(), source.data() + i * RGB_FLOAT_BYTES, RGB_FLOAT_BYTES);
        std::memcpy(destination.data() + i * 16, pixel.data(), 16);
    }
}

Result<void> copy_pixels(ImageView const& source, std::span<std::uint8_t> destination) {
    bool floating = source.format == PixelFormat::RGB_F || source.format == PixelFormat::RGBA_F;
    bool rgb = source.format == PixelFormat::RGB24 || source.format == PixelFormat::BGR24 ||
               source.format == PixelFormat::RGB_F;
    bool bgr = source.format == PixelFormat::BGR24 || source.format == PixelFormat::BGRA32;
    auto count = std::size_t(source.size[0]) * source.size[1];
    auto sourceStride = bytes_per_pixel(source.format);
    if (count > std::numeric_limits<std::size_t>::max() / (floating ? 16 : 4) ||
        source.data.size() != count * sourceStride ||
        destination.size() != count * (floating ? 16 : 4))
        return std::unexpected(RendererException("Invalid Vulkan texture image byte count"));
    if ((!rgb && !bgr) || (floating && !rgb)) {
        std::memcpy(destination.data(), source.data.data(), destination.size());
        return {};
    }
    if (floating) {
        expand_rgb_float(source.data, destination);
        return {};
    }
    for (std::size_t i = 0; i < count; ++i) {
        auto input = source.data.subspan(i * sourceStride, sourceStride);
        auto output = destination.subspan(i * 4, 4);
        output[0] = input[bgr ? 2 : 0];
        output[1] = input[1];
        output[2] = input[bgr ? 0 : 2];
        output[3] = rgb ? 255 : input[3];
    }
    return {};
}
Result<Upload> pack_pixels(ImageView const& source, Vec2U offset = Vec2U(0, 0)) {
    auto count = std::size_t(source.size[0]) * source.size[1];
    auto stride =
        source.format == PixelFormat::RGB_F || source.format == PixelFormat::RGBA_F ? 16u : 4u;
    if (count > std::numeric_limits<std::size_t>::max() / stride)
        return std::unexpected(RendererException("Vulkan texture byte count overflow"));
    if (source.format == PixelFormat::RGBA32 || source.format == PixelFormat::RGBA_F) {
        if (source.data.size() != count * stride)
            return std::unexpected(RendererException("Invalid Vulkan texture image byte count"));
        return Upload{offset, source.size, {source.data.begin(), source.data.end()}};
    }
    Upload upload{offset, source.size, std::vector<std::uint8_t>(count * stride)};
    RENDER_REQUIRE(copy_pixels(source, upload.bytes));
    return upload;
}
Result<std::shared_ptr<GpuImage>> image_from_pixels(std::shared_ptr<Device> const& device,
                                                    ImageView const& pixels,
                                                    TextureAddressing addressing,
                                                    TextureFiltering filtering) {
    Vec2U size = pixels.empty() ? Vec2U(1, 1) : pixels.size;
    auto format = pixels.format == PixelFormat::RGB_F || pixels.format == PixelFormat::RGBA_F
                      ? VK_FORMAT_R32G32B32A32_SFLOAT
                      : VK_FORMAT_R8G8B8A8_UNORM;
    auto image = make_image(device, size, format, VK_SAMPLE_COUNT_1_BIT, addressing, filtering);
    if (!image)
        return image;
    if (!pixels.empty()) {
        auto upload = pack_pixels(pixels);
        if (!upload)
            return std::unexpected(std::move(upload.error()));
        (*image)->pending.push_back(std::move(*upload));
    } else {
        (*image)->pending.push_back(
            {Vec2U(0, 0), size,
             std::vector<std::uint8_t>(format == VK_FORMAT_R32G32B32A32_SFLOAT ? 16 : 4, 0)});
    }
    return image;
}
struct Atlas;
struct VkTexture : Texture {
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<VkTexture, Texture>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<VkTexture>();
    }
    Vec2U dimensions;
    Vec2U offset{0, 0};
    std::shared_ptr<GpuImage> image;
    // The atlas allocation is released only after retained geometry and GPU frames
    // release this texture. Coordinates cannot move while packed vertices exist.
    std::shared_ptr<Atlas> atlas;
    TextureAtlasSet<std::shared_ptr<GpuImage>>::TextureHandle allocation;
    ~VkTexture() override;
    Vec2U size() const override {
        return dimensions;
    }
    TextureFiltering filtering() const override {
        return image->filtering;
    }
    TextureAddressing addressing() const override {
        return image->addressing;
    }
};
struct Atlas final : TextureAtlasSet<std::shared_ptr<GpuImage>> {
    Atlas(std::shared_ptr<Device> owner, unsigned cells, TextureFiltering filtering)
        : TextureAtlasSet(16, cells),
          device(std::move(owner)),
          filter(filtering) {}
    ~Atlas() override {
        reset();
    }
    std::shared_ptr<Device> device;
    TextureFiltering filter;
    Result<TextureHandle> allocate(Image const& image) {
        if (!fits_texture(image.size()))
            return TextureHandle{};
        auto side = atlas_texture_size()[0];
        auto bytes = std::uint64_t(side) * side * 4;
        auto limit = device->budget.atlasBytes;
        auto used = device->ledger ? device->ledger->usage().atlasBytes : device->atlasBytes;
        if (used > limit)
            return TextureHandle{};
        bool grow = bytes <= limit - used;
        return place_texture(image, true, Placement::Fixed, grow);
    }
    Result<std::shared_ptr<GpuImage>> create_atlas_texture(Vec2U const& size,
                                                           PixelFormat format) override {
        auto gpuFormat = format == PixelFormat::RGB_F || format == PixelFormat::RGBA_F
                             ? VK_FORMAT_R32G32B32A32_SFLOAT
                             : VK_FORMAT_R8G8B8A8_UNORM;
        auto image = make_image(device, size, gpuFormat, VK_SAMPLE_COUNT_1_BIT,
                                TextureAddressing::Clamp, filter);
        if (image)
            device->charge(**image, 0, (*image)->payload_bytes());
        return image;
    }
    // The atlas container erases its owning handle after this callback. The
    // image's destructor releases Vulkan storage once GPU frame pins retire.
    void destroy_atlas_texture(std::shared_ptr<GpuImage> const&) override {}
    Result<void> copy_atlas_pixels(std::shared_ptr<GpuImage> const& image, Vec2U const& offset,
                                   Image const& pixels) override {
        auto upload = pack_pixels(ImageView(pixels), offset);
        if (!upload)
            return std::unexpected(std::move(upload.error()));
        image->pending.push_back(std::move(*upload));
        return {};
    }
};
VkTexture::~VkTexture() {
    if (allocation) {
        // Fixed allocations have a one-pixel border.
        // Cancel an unsubmitted upload before freeing its cells for another texture;
        // otherwise reused cells can receive overlapping, unordered transfer writes.
        // Draw/frame texture pins keep submitted allocations alive until completion.
        auto uploadOffset = offset - Vec2U(1, 1);
        std::erase_if(image->pending,
                      [&](Upload const& upload) { return upload.offset == uploadOffset; });
        auto freed = atlas->free_texture(allocation);
        if (!freed)
            EmergencyLog::error("Vulkan atlas release: {}", freed.error().what());
        atlas->release_empty_atlases();
    }
}
struct VkTextureGroup final : TextureGroup {
    std::shared_ptr<Atlas> atlas;
    TextureFiltering filtering() const override {
        return atlas->filter;
    }
    Result<TexturePtr> create(Image const& pixels) override {
        auto texture = make_ref<VkTexture>();
        texture->dimensions = pixels.size();
        auto allocation = atlas->allocate(pixels);
        if (!allocation)
            return std::unexpected(std::move(allocation.error()));
        // A full page budget must not drop the draw or displace a pinned cell.
        // The logical payload is already charged by the owning texture cache.
        if (!*allocation) {
            auto image = image_from_pixels(atlas->device, ImageView(pixels),
                                           TextureAddressing::Clamp, filtering());
            if (!image)
                return std::unexpected(std::move(image.error()));
            texture->image = std::move(*image);
        } else {
            texture->image = (*allocation)->atlas_texture();
            texture->offset = (*allocation)->atlas_texture_coordinates().min();
            texture->atlas = atlas;
            texture->allocation = std::move(*allocation);
        }
        return TexturePtr(std::move(texture));
    }
};
struct Vertex {
    Vec2F position;
    Vec2F uv;
    Vec4B color;
    std::uint32_t flags;
};
// Four corners in A,B,C,D order with shared tint and lighting flags. A strip
// B,C,A,D uses the same AC diagonal as the expanded ABC,ACD pair.
struct Sprite {
    Vec2F a, c, uvA, uvC;
    Vec4B color;
    std::uint32_t flags;
};
struct Batch {
    std::array<std::shared_ptr<GpuImage>, 4> images;
    std::size_t textureCount = 0;
    std::uint32_t first = 0, count = 0;
};
struct Geometry {
    std::vector<Vertex> vertices;
    std::vector<Sprite> sprites;
    std::vector<Batch> batches;
    HashSet<TexturePtr> pins;
    std::shared_ptr<Buffer> buffer;
    bool dirty = true;

    // The effect promises its shaders cover every sample. Only accept a single
    // postprocess quad (centered on the window) or a target-space full rect.
    bool fullscreen_quad(Vec2U window, Vec2U target) const {
        auto covers = [&](Vec2F a, Vec2F c) {
            return (a == Vec2F(0, 0) && c == Vec2F(target)) || (a == Vec2F(window) / -2 && c == -a);
        };
        if (!sprites.empty())
            return sprites.size() == 1 && covers(sprites.front().a, sprites.front().c);
        if (vertices.size() != 6)
            return false;
        auto a = vertices[0].position, c = vertices[2].position;
        return covers(a, c) && vertices[1].position == Vec2F(c[0], a[1]) &&
               vertices[3].position == a && vertices[4].position == c &&
               vertices[5].position == Vec2F(a[0], c[1]);
    }

    void expand() {
        if (sprites.empty())
            return;
        vertices.reserve(sprites.size() * 6);
        for (auto const& s : sprites) {
            Vertex a{s.a, s.uvA, s.color, s.flags};
            Vertex b{{s.c[0], s.a[1]}, {s.uvC[0], s.uvA[1]}, s.color, s.flags};
            Vertex c{s.c, s.uvC, s.color, s.flags};
            Vertex d{{s.a[0], s.c[1]}, {s.uvA[0], s.uvC[1]}, s.color, s.flags};
            vertices.insert(vertices.end(), {a, b, c, a, c, d});
        }
        sprites.clear();
    }

    // Group texture-compatible packets without a global material sort.
    // A,B,A can become A,A,B only if no fragment of the last packet can
    // cover a fragment of B. Bound both the overlap test and the data moved.
    void group_sprites() {
        if (batches.size() < 3)
            return;
        auto compatible = [](Batch const& a, Batch const& b) {
            return a.textureCount == b.textureCount && a.images == b.images;
        };
        auto disjoint = [&](Batch const& a, Batch const& b) {
            if (a.count + std::uint64_t(b.count) > 32uz * 6)
                return false;
            auto bounds = [&](Batch const& packet) {
                auto min = Vec2F::filled(std::numeric_limits<float>::max());
                auto max = -min;
                for (auto const& sprite :
                     std::span(sprites).subspan(packet.first / 6, packet.count / 6)) {
                    for (unsigned axis = 0; axis < 2; ++axis) {
                        min[axis] = std::min({min[axis], sprite.a[axis], sprite.c[axis]});
                        max[axis] = std::max({max[axis], sprite.a[axis], sprite.c[axis]});
                    }
                }
                return std::pair{min, max};
            };
            auto [lo, hi] = bounds(a);
            auto [otherLo, otherHi] = bounds(b);
            for (unsigned axis = 0; axis < 2; ++axis)
                if (hi[axis] <= otherLo[axis] || otherHi[axis] <= lo[axis])
                    return true;
            return false;
        };
        std::size_t used = 0;
        for (auto& packet : batches) {
            if (used && compatible(batches[used - 1], packet)) {
                batches[used - 1].count += packet.count;
                continue;
            }
            if (used >= 2 && compatible(batches[used - 2], packet) &&
                disjoint(batches[used - 1], packet)) {
                auto& middle = batches[used - 1];
                std::rotate(sprites.begin() + middle.first / 6, sprites.begin() + packet.first / 6,
                            sprites.begin() + (packet.first + packet.count) / 6);
                batches[used - 2].count += packet.count;
                middle.first += packet.count;
                continue;
            }
            if (&packet != &batches[used])
                batches[used] = std::move(packet);
            ++used;
        }
        batches.resize(used);
    }
};
struct VkRenderBuffer final : RenderBuffer {
    void query_type(TypeQuery& query) const noexcept override {
        query_type_of<VkRenderBuffer, RenderBuffer>(*this, query);
    }
    std::string_view dynamic_type_name() const noexcept override {
        return Star::type_name<VkRenderBuffer>();
    }
    std::shared_ptr<Device> device;
    TexturePtr white;
    bool multi = true;
    bool compact = false;
    std::shared_ptr<Geometry> geometry = std::make_shared<Geometry>();
    std::vector<std::shared_ptr<Geometry>> reusable;
    template <typename Input>
    Result<void> replace(Input const& input) {
        std::shared_ptr<Geometry> replacement;
        auto available = std::find_if(reusable.begin(), reusable.end(),
                                      [](auto const& value) { return value.use_count() == 1; });
        if (available != reusable.end()) {
            replacement = std::move(*available);
            reusable.erase(available);
            replacement->vertices.clear();
            replacement->batches.clear();
            replacement->pins.clear();
        } else {
            replacement = std::make_shared<Geometry>();
        }
        replacement->dirty = true;
        auto previous = std::exchange(geometry, std::move(replacement));
        auto result = append(input);
        if (!result) {
            reusable.push_back(std::exchange(geometry, std::move(previous)));
            return std::unexpected(std::move(result.error()));
        }
        // Rebinding a palette/atlas page can leave the entire vertex stream
        // unchanged. Keep its immutable GPU generation, never stale image pins.
        if (previous->buffer && previous->vertices.size() == geometry->vertices.size() &&
            !geometry->vertices.empty() &&
            std::memcmp(previous->vertices.data(), geometry->vertices.data(),
                        geometry->vertices.size() * sizeof(Vertex)) == 0) {
            previous->batches.swap(geometry->batches);
            std::swap(previous->pins, geometry->pins);
            previous.swap(geometry);
        }
        // Submitted draws own image/texture pins independently. Pool only CPU
        // capacity and the buffer generation, which stays fenced by its frames.
        previous->vertices.clear();
        previous->batches.clear();
        previous->pins.clear();
        reusable.push_back(std::move(previous));
        return {};
    }
    template <typename At>
    Result<void> append(std::uint8_t kind, std::size_t count, TexturePtr const& input,
                        At const& at) {
        if (kind == 2 && count < 3)
            return {};
        auto texture = input ? input : white;
        auto typed = as_ref<VkTexture>(*texture);
        if (!typed || typed->get().image->device != device)
            return std::unexpected(
                RendererException("Vulkan primitive uses a texture from another renderer"));
        auto& g = *geometry;
        auto first = g.vertices.size() + g.sprites.size() * 6;
        if (g.batches.empty())
            g.batches.emplace_back();
        auto indexOf = [&](Batch const& batch) {
            std::size_t i = 0;
            while (i < batch.textureCount && batch.images[i] != typed->get().image)
                ++i;
            return i;
        };
        auto index = indexOf(g.batches.back());
        if (index == g.batches.back().textureCount && index >= (multi ? 4u : 1u)) {
            g.batches.emplace_back();
            g.batches.back().first = first;
            index = 0;
        }
        auto outputCount = kind == 0 ? 3 : kind == 1 ? 6 : (count - 2) * 3;
        if (outputCount > std::numeric_limits<std::uint32_t>::max() - first)
            return std::unexpected(
                RendererException("Vulkan geometry exceeds the draw vertex range"));
        auto& batch = g.batches.back();
        if (index == batch.textureCount)
            batch.images[batch.textureCount++] = typed->get().image;
        g.pins.add(texture);
        auto vertex = [&](std::size_t i, std::size_t previous, std::size_t next) {
            auto const& v = at(i);
            auto rX =
                std::min(std::abs(v.screenCoordinate[0] - at(previous).screenCoordinate[0]),
                         std::abs(v.screenCoordinate[0] - at(next).screenCoordinate[0])) < 0.001f;
            auto rY =
                std::min(std::abs(v.screenCoordinate[1] - at(previous).screenCoordinate[1]),
                         std::abs(v.screenCoordinate[1] - at(next).screenCoordinate[1])) < 0.001f;
            return Vertex{v.screenCoordinate, v.textureCoordinate + Vec2F(typed->get().offset),
                          v.color,
                          static_cast<std::uint32_t>(index) | (std::uint32_t(v.param1 > 0) << 2) |
                              (std::uint32_t(rX) << 3) | (std::uint32_t(rY) << 4) |
                              (std::uint32_t(std::abs(v.param1) == RenderVertex::EMISSIVE_MAGNITUDE)
                               << 5)};
        };
        if (compact && kind == 1 && g.vertices.empty()) {
            auto const& a = at(0);
            auto const& b = at(1);
            auto const& c = at(2);
            auto const& d = at(3);
            auto aligned = [](Vec2F const& a, Vec2F const& b, Vec2F const& c, Vec2F const& d) {
                return a[1] == b[1] && b[0] == c[0] && c[1] == d[1] && d[0] == a[0];
            };
            if (aligned(a.screenCoordinate, b.screenCoordinate, c.screenCoordinate,
                        d.screenCoordinate) &&
                aligned(a.textureCoordinate, b.textureCoordinate, c.textureCoordinate,
                        d.textureCoordinate) &&
                a.color == b.color && a.color == c.color && a.color == d.color &&
                a.param1 == b.param1 && a.param1 == c.param1 && a.param1 == d.param1) {
                auto v = vertex(0, 3, 1);
                g.sprites.push_back({v.position, c.screenCoordinate, v.uv,
                                     c.textureCoordinate + Vec2F(typed->get().offset), v.color,
                                     v.flags});
                batch.count += 6;
                return {};
            }
        }
        // Mixed geometry must not split a previously contiguous batch.
        g.expand();
        if (kind == 0) {
            g.vertices.push_back(vertex(0, 2, 1));
            g.vertices.push_back(vertex(1, 0, 2));
            g.vertices.push_back(vertex(2, 1, 0));
        } else if (kind == 1) {
            auto a = vertex(0, 3, 1), b = vertex(1, 0, 2), c = vertex(2, 1, 3), d = vertex(3, 2, 0);
            g.vertices.insert(g.vertices.end(), {a, b, c, a, c, d});
        } else {
            for (std::size_t i = 1; i + 1 < count; ++i) {
                g.vertices.push_back(vertex(0, i + 1, i));
                g.vertices.push_back(vertex(i, 0, i + 1));
                g.vertices.push_back(vertex(i + 1, i, 0));
            }
        }
        batch.count += outputCount;
        return {};
    }
    Result<void> append(List<RenderPrimitive> const& primitives) {
        for (auto const& primitive : primitives) {
            if (auto result = std::visit(
                    [&](auto const& shape) -> Result<void> {
                        using T = std::remove_cvref_t<decltype(shape)>;
                        if constexpr (std::same_as<T, RenderPoly>) {
                            return append(2, shape.vertexes.size(), shape.texture,
                                          [&](std::size_t i) -> RenderVertex const& {
                                              return shape.vertexes[i];
                                          });
                        } else {
                            constexpr bool QUAD = std::same_as<T, RenderQuad>;
                            return append(QUAD ? 1 : 0, QUAD ? 4 : 3, shape.texture,
                                          [&](std::size_t i) -> RenderVertex const& {
                                              if (!i)
                                                  return shape.a;
                                              if (i == 1)
                                                  return shape.b;
                                              if constexpr (QUAD)
                                                  if (i == 3)
                                                      return shape.d;
                                              return shape.c;
                                          });
                        }
                    },
                    primitive);
                !result)
                return result;
        }
        return {};
    }
    Result<void> append(DetachedRenderGeometry const& input) {
        for (auto const& primitive : input.primitives) {
            if (primitive.kind > 2 || (primitive.kind == 0 && primitive.count != 3) ||
                (primitive.kind == 1 && primitive.count != 4))
                return std::unexpected(RendererException("Invalid detached Vulkan primitive"));
            if (primitive.kind == 2 && primitive.count < 3)
                continue;
            if (primitive.first > input.vertices.size() ||
                primitive.count > input.vertices.size() - primitive.first)
                return std::unexpected(
                    RendererException("Detached Vulkan vertex range is invalid"));
            auto texture = std::cref(white);
            if (primitive.texture) {
                auto found = input.textures.find(primitive.texture);
                if (found == input.textures.end() || !found->second)
                    return std::unexpected(RendererException("Unknown detached Vulkan texture"));
                texture = std::cref(found->second);
            }
            RENDER_REQUIRE(append(primitive.kind, primitive.count, texture.get(),
                                  [&](std::size_t i) -> RenderVertex const& {
                                      return input.vertices[primitive.first + i];
                                  }));
        }
        return {};
    }
    Result<void> set(List<RenderPrimitive>& input) override {
        return replace(input);
    }
};
struct Parameter {
    std::uint8_t type = 0;
    std::uint32_t offset = 0;
    String uniform;
    std::optional<RenderEffectParameter> value;
    bool scriptable = false;
};
struct TextureStorage {
    TextureAddressing addressing = TextureAddressing::Clamp;
    TextureFiltering filtering = TextureFiltering::Nearest;
    std::shared_ptr<GpuImage> image;
    std::vector<std::shared_ptr<GpuImage>> reusable;
};
struct SharedTexture : TextureStorage {
    Vec2U initialSize{};
};
struct EffectTexture {
    std::uint32_t binding = 0, sizeOffset = 0;
    String uniform, sizeUniform;
    // Share the logical binding, never an extra reference to its current physical image.
    TextureStorage local;
    std::shared_ptr<SharedTexture> shared;

    TextureStorage& storage() {
        return shared ? *shared : local;
    }
    auto const& image() const {
        return shared ? shared->image : local.image;
    }
};
struct PipelineKey {
    VkFormat format;
    VkSampleCountFlagBits samples;
    bool alpha;
    bool blend = true;
    bool worldEmission = false;
    bool instanced = false;
    auto operator<=>(PipelineKey const&) const = default;
};
using TimingGroup = double GpuTimings::*;
struct Effect {
    std::shared_ptr<Device> device;
    TimingGroup timingGroup = &GpuTimings::other;
    Json config;
    VkShaderModule vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE;
    VkShaderModule spriteVertex = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptors = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::map<PipelineKey, VkPipeline> pipelines;
    EffectStorage bounceLayout{};
    VkPipeline bouncePipeline = VK_NULL_HANDLE;
    std::map<String, Parameter> parameters;
    std::map<String, EffectTexture> textures;
    std::optional<String> output, blit;
    std::vector<std::pair<String, String>> inputs;
    std::uint32_t uniformSize = 128;
    bool includeTextures = true, pingPong = false;
    bool fullOverwrite = false;
    struct SurfaceInput {
        std::uint32_t textureIndex, offsetUniform, scaleUniform;
    };
    std::optional<SurfaceInput> surfaceInput;
    struct WorldInputs {
        std::uint32_t offset;
        bool light, liquid, occlusion, shadow;
    };
    std::optional<WorldInputs> worldInputs;
    bool cacheableOutput = false;
    bool readsScrollingShadows = false;
    std::uint32_t outputOffset = 0;
    struct EmissionWriter {
        String vertexSource;
        String fragmentSource;
        std::string declarations;
        VkShaderModule vertex = VK_NULL_HANDLE;
        VkShaderModule fragment = VK_NULL_HANDLE;
        VkShaderModule spriteVertex = VK_NULL_HANDLE;
        bool enabled = false;
    };
    std::optional<EmissionWriter> emissionWriter;
    bool emissionReader = false;
    ~Effect() {
        if (bouncePipeline)
            device->defer(PipelineStorage{bouncePipeline});
        if (bounceLayout.descriptors)
            device->defer(bounceLayout);
        for (auto const& [key, pipeline] : pipelines)
            device->defer(PipelineStorage{pipeline});
        EffectStorage storage{layout, descriptors, {vertex, fragment}};
        storage.shaders[4] = spriteVertex;
        if (emissionWriter) {
            storage.shaders[2] = emissionWriter->vertex;
            storage.shaders[3] = emissionWriter->fragment;
            storage.shaders[5] = emissionWriter->spriteVertex;
        }
        if (layout || descriptors || vertex || fragment || emissionWriter)
            device->defer(storage);
    }
};
struct Target {
    std::shared_ptr<GpuImage> color;
    std::shared_ptr<GpuImage> resolve;
    // A transient allocation can be reused next frame, but its pixels cannot.
    bool stale = false;
    // Logical opaque black until sampled or first written as an attachment.
    bool pendingClear = false;
};
// Only detached render targets enter this cache. Frame pins survive until
// GPU completion and descriptor pool reset, including across resizes.
struct TargetPool {
    struct Entry {
        Target target;
        VkDeviceSize bytes;
    };
    static constexpr VkDeviceSize LIMIT = 64uz * 1024 * 1024;
    std::deque<Entry> entries;
    VkDeviceSize used = 0;

    void recycle(Target& target) {
        if (!target.color)
            return;
        auto allocationSize = [](GpuImage const& image) {
            VmaAllocationInfo info{};
            vmaGetAllocationInfo(image.device->allocator, image.allocation, &info);
            return info.size;
        };
        auto bytes = allocationSize(*target.color);
        if (target.resolve != target.color)
            bytes += allocationSize(*target.resolve);
        if (bytes > LIMIT)
            return;
        while (used + bytes > LIMIT || entries.size() >= 32) {
            used -= entries.front().bytes;
            entries.pop_front();
        }
        entries.push_back({std::move(target), bytes});
        used += bytes;
    }

    std::optional<Target> take(Vec2U size, VkFormat format, VkSampleCountFlagBits samples,
                               TextureAddressing addressing, TextureFiltering filtering, bool alpha,
                               bool storage) {
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            auto const& color = it->target.color;
            auto const& resolve = it->target.resolve;
            if (color->size != size || color->format != format || color->samples != samples ||
                color->addressing != addressing || color->filtering != filtering ||
                resolve->opaque == alpha || color->storage != storage)
                continue;
            if (color == resolve ? color.use_count() != 2
                                 : color.use_count() != 1 || resolve.use_count() != 1)
                continue;
            // A new logical target must be initialized even for clear:false.
            color->use = {};
            resolve->use = {};
            auto target = std::move(it->target);
            target.pendingClear = false;
            used -= it->bytes;
            entries.erase(it);
            return target;
        }
        return {};
    }
};

struct Framebuffer {
    Vec2U dimensions;
    VkFormat format;
    VkSampleCountFlagBits samples;
    TextureAddressing addressing;
    TextureFiltering filtering;
    bool windowSized = false, storage = false, transient = false;
    bool clear = true, alpha = false, doubleBuffered = false;
    std::array<Target, 2> targets;
    unsigned current = 0;
};
struct RingSlice {
    std::shared_ptr<Buffer> buffer;
    VkDeviceSize offset = 0;
};

// One queue, FIFO release. Logical cursors include alignment and wrap padding;
// an allocation must never straddle the end of the mapped Vulkan buffer.
struct UploadRing {
    static constexpr VkDeviceSize CAPACITY = 8uz * 1024 * 1024;
    static constexpr VkBufferUsageFlags USAGE =
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    std::shared_ptr<Buffer> buffer;
    VkDeviceSize head = 0, tail = 0;

    std::optional<VkDeviceSize> reserve(VkDeviceSize bytes, VkDeviceSize alignment) {
        if (bytes > CAPACITY)
            return {};
        auto begin = (head + alignment - 1) & ~(alignment - 1);
        if (begin % CAPACITY + bytes > CAPACITY)
            begin += CAPACITY - begin % CAPACITY;
        if (begin + bytes - tail > CAPACITY && head != tail)
            return {};
        if (head == tail)
            tail = begin;
        head = begin + bytes;
        return begin % CAPACITY;
    }
};
struct Frame {
    explicit Frame(UploadRing& uploads) : uploads(uploads) {}
    UploadRing& uploads;
    std::shared_ptr<Device> device;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    std::uint64_t submission = 0;
    VkDeviceSize uploadEnd = 0;
    VkQueryPool statsPool = VK_NULL_HANDLE;
    double acquireMs = 0;
    static constexpr std::uint32_t MAX_TIMESTAMPS = 128;
    VkQueryPool timestampPool = VK_NULL_HANDLE;
    std::array<TimingGroup, MAX_TIMESTAMPS> timingGroups;
    std::uint32_t timestampCount = 0;
    std::vector<VkDescriptorPool> descriptors;
    std::size_t descriptorPool = 0;
    // One-based collision chains. Indices survive vector growth; frame pins
    // and the ring keep the native handles alive until the pools are reset.
    struct DescriptorEntry {
        VkDescriptorSetLayout layout;
        VkDescriptorBufferInfo uniform;
        std::size_t firstImage, imageCount;
        VkDescriptorSet set;
        std::size_t next;
    };
    HashMap<std::size_t, std::size_t> descriptorHeads;
    std::vector<DescriptorEntry> descriptorSets;
    std::vector<VkDescriptorImageInfo> descriptorImages;
    std::uint64_t descriptorHits = 0;
    std::uint64_t descriptorMisses = 0;
    // Dynamic rendering boundaries preserve command buffer state. ImGui does not.
    struct Bindings {
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        std::uint32_t dynamicOffset = 0;
        VkExtent2D viewport{};
        VkRect2D scissor{};
    } bindings;
    // The ring or frame overflow owns the slice. Compare CPU bytes, never read
    // back from write-combined upload memory.
    std::vector<std::uint8_t> uniformScratch, uniformBytes;
    VkDescriptorBufferInfo uniformInfo{};
    std::uint32_t uniformOffset = 0;
    std::vector<std::shared_ptr<Buffer>> overflow;
    VkDeviceSize overflowUsed = 0;
    std::vector<std::shared_ptr<GpuImage>> imagePins;
    std::vector<TexturePtr> texturePins;
    std::vector<std::shared_ptr<Geometry>> geometryPins;
    std::vector<std::shared_ptr<Effect>> effectPins;
    std::shared_ptr<Buffer> capturePin;
    VkResult wait() const {
        if (!device->timeline)
            return vkWaitForFences(device->logical, 1, &fence, VK_TRUE, UINT64_MAX);
        VkSemaphoreWaitInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
        info.semaphoreCount = 1;
        info.pSemaphores = &device->timeline;
        info.pValues = &submission;
        return vkWaitSemaphores(device->logical, &info, UINT64_MAX);
    }

    ~Frame() {
        if (submission)
            wait();
        if (statsPool)
            vkDestroyQueryPool(device->logical, statsPool, nullptr);
        if (timestampPool)
            vkDestroyQueryPool(device->logical, timestampPool, nullptr);
        for (auto descriptor : descriptors)
            vkDestroyDescriptorPool(device->logical, descriptor, nullptr);
        if (acquired)
            vkDestroySemaphore(device->logical, acquired, nullptr);
        if (fence)
            vkDestroyFence(device->logical, fence, nullptr);
        if (pool)
            vkDestroyCommandPool(device->logical, pool, nullptr);
    }
    Result<void> begin_timing() {
        if (!timestampPool) {
            VkQueryPoolCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            info.queryType = VK_QUERY_TYPE_TIMESTAMP;
            info.queryCount = MAX_TIMESTAMPS;
            VkQueryPool queries;
            VK_REQUIRE(vkCreateQueryPool(device->logical, &info, nullptr, &queries));
            timestampPool = queries;
        }
        vkCmdResetQueryPool(command, timestampPool, 0, MAX_TIMESTAMPS);
        vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestampPool, 0);
        timingGroups[0] = &GpuTimings::other;
        timestampCount = 1;
        return {};
    }
    // Each boundary closes the previous interval and begins the next. Use
    // completion timestamps throughout, not one query per draw or batch.
    void time_group(TimingGroup next) {
        if (!timestampCount || timingGroups[timestampCount - 1] == next ||
            timestampCount == MAX_TIMESTAMPS)
            return;
        vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestampPool,
                            timestampCount);
        timingGroups[timestampCount++] = next;
    }
    void collect_timings(std::optional<GpuTimings>& latest) {
        auto count = std::exchange(timestampCount, 0);
        if (!count)
            return;
        // Only read after this slot completes. If a mod exceeded the query
        // budget the closing marker is absent; never publish a partial frame.
        std::array<std::uint64_t, MAX_TIMESTAMPS> ticks;
        if (timingGroups[count - 1] ||
            vkGetQueryPoolResults(device->logical, timestampPool, 0, count, sizeof(ticks),
                                  ticks.data(), sizeof(ticks[0]),
                                  VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) {
            latest.reset();
            return;
        }
        auto& sample = latest.emplace();
        double msPerTick = device->properties.limits.timestampPeriod * 1e-6;
        for (std::uint32_t i = 1; i < count; ++i) {
            auto elapsed = (ticks[i] - ticks[i - 1]) & device->timestampMask;
            double ms = static_cast<double>(elapsed) * msPerTick;
            sample.*timingGroups[i - 1] += ms;
            sample.total += ms;
        }
        if (device->traceFrames)
            std::println(stderr,
                         "vk-passes {} total={} world={} shadow={} bounce={} mask={} "
                         "reflection={} water={} post={} other={}",
                         submission, sample.total, sample.world, sample.terrainShadow,
                         sample.terrainBounce, sample.waterSpriteMask, sample.worldReflection,
                         sample.water, sample.postProcess, sample.other);
    }
    using Clock = std::chrono::steady_clock;
    static double elapsed(Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }

    void trace(double waitMs) const {
        std::array<std::uint64_t, 3> ticks{};
        double frontMs = -1, totalMs = -1;
        if (statsPool &&
            vkGetQueryPoolResults(device->logical, statsPool, 0, 3, sizeof(ticks), ticks.data(),
                                  sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            auto ms = device->properties.limits.timestampPeriod * 1e-6;
            frontMs = static_cast<double>((ticks[1] - ticks[0]) & device->timestampMask) * ms;
            totalMs = static_cast<double>((ticks[2] - ticks[0]) & device->timestampMask) * ms;
        }
        std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> heaps{};
        vmaGetHeapBudgets(device->allocator, heaps.data());
        VkDeviceSize blocks = 0, allocated = 0;
        for (auto const& heap : heaps) {
            blocks += heap.statistics.blockBytes;
            allocated += heap.statistics.allocationBytes;
        }
        std::println(stderr,
                     "vk-frame {} {} slot_ms={:.6f} acquire_ms={:.6f} gpu_front_ms={:.6f} "
                     "gpu_ms={:.6f} blocks={} allocated={} hits={} misses={} spills={}",
                     submission, device->timeline ? "timeline" : "fence", waitMs, acquireMs,
                     frontMs, totalMs, blocks, allocated, descriptorHits, descriptorMisses,
                     overflow.size());
    }

    Result<void> reset(std::optional<GpuTimings>& latest) {
        if (submission) {
            auto start = device->traceFrames ? Clock::now() : Clock::time_point{};
            VK_REQUIRE(wait());
            if (device->traceFrames)
                trace(elapsed(start));
            collect_timings(latest);
            uploads.tail = uploadEnd;
            submission = 0;
        } else {
            // A recording discarded before queue submission never changed GPU contents.
            for (auto const& image : imagePins)
                image->forget_light_map();
        }
        VK_REQUIRE(vkResetCommandPool(device->logical, pool, 0));
        bindings = {};
        uniformBytes.clear();
        descriptorHeads.clear();
        descriptorSets.clear();
        descriptorImages.clear();
        descriptorHits = descriptorMisses = 0;
        for (auto descriptor : descriptors)
            VK_REQUIRE(vkResetDescriptorPool(device->logical, descriptor, 0));
        descriptorPool = 0;
        overflow.clear();
        overflowUsed = 0;
        imagePins.clear();
        geometryPins.clear();
        effectPins.clear();
        texturePins.clear();
        capturePin.reset();
        return {};
    }
    Result<RingSlice> allocate(VkDeviceSize bytes, VkDeviceSize alignment) {
        if (auto offset = uploads.reserve(bytes, alignment)) {
            if (!uploads.buffer) {
                auto buffer = make_buffer(device, UploadRing::CAPACITY, UploadRing::USAGE);
                if (!buffer) {
                    uploads.head = uploads.tail = 0;
                    return std::unexpected(std::move(buffer.error()));
                }
                uploads.buffer = std::move(*buffer);
            }
            return RingSlice{uploads.buffer, *offset};
        }
        // Never wait for another slot mid-recording. Keep excess storage only
        // through this submission, not for the lifetime of the renderer.
        auto offset = (overflowUsed + alignment - 1) & ~(alignment - 1);
        if (!overflow.empty() && offset <= overflow.back()->size &&
            bytes <= overflow.back()->size - offset) {
            overflowUsed = offset + bytes;
            return RingSlice{overflow.back(), offset};
        }
        auto buffer =
            make_buffer(device, std::max<VkDeviceSize>(1024uz * 1024, bytes), UploadRing::USAGE);
        if (!buffer)
            return std::unexpected(std::move(buffer.error()));
        overflow.push_back(*buffer);
        overflowUsed = bytes;
        return RingSlice{std::move(*buffer), 0};
    }
    Result<VkDescriptorSet> descriptor(VkDescriptorSetLayout layout,
                                       VkDescriptorBufferInfo const& uniform,
                                       std::span<VkDescriptorImageInfo const> images) {
        auto hash = hash_of(layout, uniform.buffer, uniform.offset, uniform.range, images.size());
        for (auto const& image : images)
            hash_combine(hash, hash_of(image.sampler, image.imageView, image.imageLayout));
        auto& head = descriptorHeads[hash];
        for (auto index = head; index;) {
            auto const& entry = descriptorSets[index - 1];
            auto cached = std::span(descriptorImages).subspan(entry.firstImage, entry.imageCount);
            if (entry.layout == layout && entry.uniform.buffer == uniform.buffer &&
                entry.uniform.offset == uniform.offset && entry.uniform.range == uniform.range &&
                std::ranges::equal(cached, images, [](auto const& a, auto const& b) {
                    return a.sampler == b.sampler && a.imageView == b.imageView &&
                           a.imageLayout == b.imageLayout;
                })) {
                ++descriptorHits;
                return entry.set;
            }
            index = entry.next;
        }

        ++descriptorMisses;
        auto samplerCount = static_cast<std::uint32_t>(images.size());
        auto set = allocate_descriptor(layout, samplerCount);
        if (!set)
            return set;
        // Bindings 1..N are consecutive, with identical types and stage flags.
        // One Vulkan write can therefore populate all the image bindings.
        std::array<VkWriteDescriptorSet, 2> writes{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = *set;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        writes[0].pBufferInfo = &uniform;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = *set;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = samplerCount;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = images.data();
        vkUpdateDescriptorSets(device->logical, writes.size(), writes.data(), 0, nullptr);

        descriptorSets.push_back(
            {layout, uniform, descriptorImages.size(), images.size(), *set, head});
        descriptorImages.insert(descriptorImages.end(), images.begin(), images.end());
        head = descriptorSets.size();
        return set;
    }
    Result<VkDescriptorSet> allocate_descriptor(VkDescriptorSetLayout layout,
                                                std::uint32_t samplerCount) {
        for (;;) {
            if (descriptorPool == descriptors.size()) {
                std::array<VkDescriptorPoolSize, 4> sizes{
                    {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 512},
                     {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, std::max(8192u, samplerCount)},
                     {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 16},
                     {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 64}}};
                VkDescriptorPoolCreateInfo info{};
                info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
                info.maxSets = 512;
                info.poolSizeCount = sizes.size();
                info.pPoolSizes = sizes.data();
                VkDescriptorPool pool;
                VK_REQUIRE(vkCreateDescriptorPool(device->logical, &info, nullptr, &pool));
                descriptors.push_back(pool);
            }
            VkDescriptorSetAllocateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            info.descriptorPool = descriptors[descriptorPool];
            info.descriptorSetCount = 1;
            info.pSetLayouts = &layout;
            VkDescriptorSet set;
            auto result = vkAllocateDescriptorSets(device->logical, &info, &set);
            if (result == VK_SUCCESS)
                return set;
            if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL)
                return vkError("descriptor allocation", result);
            ++descriptorPool;
        }
    }
};
constexpr std::string_view BASIC_VERTEX = R"GLSL(#version 450
#ifndef STAR_QUAD_INSTANCE
layout(location=0) in vec2 vertexPosition;
layout(location=1) in vec2 vertexTextureCoordinate;
layout(location=2) in vec4 vertexColor;
layout(location=3) in int vertexData;
#endif
layout(location=0) out vec2 fragmentTextureCoordinate;
layout(location=1) flat out int fragmentTextureIndex;
layout(location=2) out vec4 fragmentColor;
void main() {
 vec2 p=(vertexTransform*vec3(vertexPosition,1)).xy;
 vec2 halfScreen = screenSize * 0.5;
 gl_Position = vec4((p - halfScreen) / halfScreen, 0, 1);
 int i=vertexData&3;
 vec2 s=i==3?textureSize3:i==2?textureSize2:i==1?textureSize1:textureSize0;
 fragmentTextureCoordinate=vertexTextureCoordinate/s;
 fragmentTextureIndex=i; fragmentColor=starVertexColor(vertexColor);
}
)GLSL";
constexpr std::string_view BASIC_FRAGMENT = R"GLSL(#version 450
// @asterbound:quad-instance-v1
layout(location=0) in vec2 fragmentTextureCoordinate;
layout(location=1) flat in int fragmentTextureIndex;
layout(location=2) in vec4 fragmentColor;
layout(location=0) out vec4 outColor;
void main() {
 vec4 c=fragmentTextureIndex==3?texture(texture3,fragmentTextureCoordinate):fragmentTextureIndex==2?texture(texture2,fragmentTextureCoordinate):fragmentTextureIndex==1?texture(texture1,fragmentTextureCoordinate):texture(texture0,fragmentTextureCoordinate);
 if(c.a<=0) discard;
 outColor=c*fragmentColor;
}
)GLSL";
constexpr std::string_view SPRITE_INPUT = R"GLSL(
#define STAR_QUAD_INSTANCE 1
layout(location=0) in vec4 starQuadBounds;
layout(location=1) in vec4 starQuadUV;
layout(location=2) in vec4 vertexColor;
layout(location=3) in int vertexData;
vec2 vertexPosition = vec2(gl_VertexIndex < 2 ? starQuadBounds.z : starQuadBounds.x,
                           (gl_VertexIndex & 1) == 0 ? starQuadBounds.y : starQuadBounds.w);
vec2 vertexTextureCoordinate = vec2(gl_VertexIndex < 2 ? starQuadUV.z : starQuadUV.x,
                                    (gl_VertexIndex & 1) == 0 ? starQuadUV.y : starQuadUV.w);
)GLSL";
constexpr std::string_view COPY_FRAGMENT = R"GLSL(#version 450
layout(location=0) in vec2 fragmentTextureCoordinate;
layout(location=0) out vec4 outColor;
void main() { outColor=texture(texture0,fragmentTextureCoordinate); }
)GLSL";
constexpr std::string_view SRGB_DECODE = R"GLSL(
vec3 starSrgbToLinear(vec3 c) {
  precise vec3 base = fma(c, vec3(1.0 / 1.055), vec3(0.055 / 1.055));
  return mix(c / 12.92, pow(base, vec3(2.4)), greaterThan(c, vec3(0.04045)));
}
)GLSL";
constexpr std::string_view GUI_HDR_VERTEX = R"GLSL(#version 450
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUV;
layout(location=2) in vec4 aColor;
layout(push_constant) uniform uPushConstant { vec2 uScale; vec2 uTranslate; } pc;
out gl_PerVertex { vec4 gl_Position; };
layout(location=0) out struct { vec4 Color; vec2 UV; } Out;
void main() {
 Out.Color=vec4(starSrgbToLinear(aColor.rgb),aColor.a); Out.UV=aUV;
 precise vec2 pos = fma(aPos, pc.uScale, pc.uTranslate);
 gl_Position=vec4(pos,0,1);
}
)GLSL";
constexpr std::string_view GUI_HDR_FRAGMENT = R"GLSL(#version 450
layout(location=0) out vec4 fColor;
layout(set=0,binding=0) uniform texture2D _Texture;
layout(set=1,binding=0) uniform sampler _Sampler;
layout(location=0) in struct { vec4 Color; vec2 UV; } In;
void main() {
 vec4 t=texture(sampler2D(_Texture,_Sampler),In.UV.st);
 fColor=vec4(In.Color.rgb*starSrgbToLinear(t.rgb),In.Color.a*t.a);
}
)GLSL";
Result<VkShaderModule>
compile_shader(std::shared_ptr<Device> const&, String const&, String const&, std::string_view,
               shaderc_shader_kind,
               std::optional<std::reference_wrapper<std::vector<std::uint32_t>>> = {});
thread_local VkResult gGuiResult = VK_SUCCESS;
void check_gui_result(VkResult result) {
    if (result < 0 && gGuiResult == VK_SUCCESS)
        gGuiResult = result;
}
}  // namespace

struct VulkanRenderer::State {
    Logger& logger;
    SDL_Window& window;
    std::shared_ptr<Device> device = std::make_shared<Device>();
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    std::vector<VkImage> swapImages;
    std::vector<VkImageView> swapViews;
    std::vector<VkSemaphore> presentSemaphores;
    std::vector<VkImageLayout> swapLayouts;
    UploadRing uploads;
    std::array<std::unique_ptr<Frame>, 2> frames;
    EffectStorage emberLayout{};
    VkPipeline emberPipeline = VK_NULL_HANDLE;
    std::shared_ptr<Geometry> emberGeometry;
    Result<void> prepare_embers();
    bool gpuTimingEnabled = false;
    std::optional<GpuTimings> gpuTimings;
    std::optional<Frame::Clock::time_point> previousFrame;
    float frameSeconds = 0;
    std::size_t frameIndex = 0;
    std::uint32_t imageIndex = 0;
    std::optional<std::reference_wrapper<Frame>> active;
    VkImageView renderingColor = VK_NULL_HANDLE, renderingEmission = VK_NULL_HANDLE;
    bool vsync = true, dirtySwapchain = true, gui = false, frameOpen = false;
    bool sizeLimit = false, multi = true, hdr = true;
    unsigned samples = 0;
    RenderOutputSettings outputSettings;
    VkFormat guiFormat = VK_FORMAT_UNDEFINED;
    std::vector<std::uint32_t> guiHdrShader;
    std::vector<std::uint32_t> guiHdrVertexShader;
    Target guiComposition, encodedOutput;
    Vec4F outputTransform{0, 0, 0, 0};
    bool transforming = false;
    Vec2U size{0, 0};
    Json config = JsonObject();
    std::map<String, std::shared_ptr<SharedTexture>> sharedTextures;
    std::map<String, std::shared_ptr<Effect>> effects;
    std::map<String, std::map<String, RenderEffectParameter>> retainedValues;
    std::map<String, Framebuffer> framebuffers;
    TargetPool targetPool;
    std::uint64_t surfaceRevision = 0;
    String currentEffect = "internal";
    std::optional<String> output;
    Target screen;
    Target worldEmission;
    bool worldEmissionReady = false;
    struct WorldSurface {
        std::shared_ptr<GpuImage> foreground;
        std::optional<Vec2F> offset, scale;
    } worldSurface;
    struct WorldFrame {
        Vec4F sun{}, sky{}, view{};
        bool water = false;
    } worldFrame;
    struct WorldUniforms {
        Vec4F sun, sky, view, lightTransform, liquidTransform, availability, shadowScroll;
    };
    WorldUniforms bind_world_inputs(Effect::WorldInputs const& inputs,
                                    std::shared_ptr<GpuImage> const& whiteImage);
    std::optional<std::reference_wrapper<Target>> copyTarget;
    bool copying = false;
    TexturePtr white;
    VkRenderBuffer immediate;
    std::shared_ptr<Geometry> copyGeometry = std::make_shared<Geometry>();
    std::vector<std::shared_ptr<GpuImage>> sampledImages;
    std::vector<VkDescriptorImageInfo> imageInfos;
    List<RenderPrimitive> primitives;
    std::optional<RectI> scissor;
    State(Logger& log, SDL_Window& win, bool sync) : logger(log), window(win), vsync(sync) {}
    ~State();
    Result<void> initialize();
    Result<void> recreate_swapchain();
    void update_hdr_metadata();
    Result<std::map<String, Framebuffer>> create_targets(Json const&);
    Result<void> allocate_target(Framebuffer&, unsigned index);
    void install_targets(Json const&, std::map<String, Framebuffer>);
    void reset_framebuffer_inputs();
    void retire_transients();
    Result<void> rebuild_targets(Json const&);
    Result<Target> make_target(Vec2U, VkFormat, VkSampleCountFlagBits, TextureAddressing,
                               TextureFiltering, bool alpha = true, bool storage = false);
    Result<void> initialize_gui(VkFormat = VK_FORMAT_UNDEFINED, bool hdrOutput = false);
    Result<void> load_effect(String const&, Json const&, StringMap<String> const&);
    Result<void> upload(std::shared_ptr<GpuImage> const&);
    Result<void> initialize_texture(SharedTexture&);
    Result<void> set_pixels(TextureStorage&, ImageView const&, bool lightMap);
    Result<void> replace_pixels(std::shared_ptr<GpuImage> const&, ImageView const&, bool lightMap);
    void barrier(GpuImage&, ImageUse);
    void end_rendering();
    void begin_rendering(Target&, std::optional<std::reference_wrapper<Target>> emission = {},
                         bool overwrite = false);
    void materialize_clear(Target&);
    void clear_targets();
    Result<void> blit(Target&, Target&, bool flip = false);
    Result<void> transform(Target&, Target&, Vec4F const&, bool flip = false);
    Result<void> draw(std::shared_ptr<Geometry> const&, Mat3F const&, bool retained,
                      std::optional<RingSlice> generated = {});
    Result<VkPipeline> pipeline(Effect&, PipelineKey);
    Result<std::reference_wrapper<Target>> target();
    void prepare_immediate() {
        if (!immediate.geometry->batches.empty())
            return;
        auto const& effect = *effects.at(currentEffect);
        immediate.compact = effect.spriteVertex != VK_NULL_HANDLE;
    }
    Result<void> flush(Mat3F const& = Mat3F::identity());
    Result<void> choose_effect(String const&);
};

struct VulkanRenderer::FrameCapture {
    Vec2U size;
    std::shared_ptr<Buffer> buffer;
};

VulkanRenderer::State::~State() {
    if (device->logical)
        vkDeviceWaitIdle(device->logical);
    device->shuttingDown = true;
    device->collect(device->pending.size());
    if (gui)
        ImGui_ImplVulkan_Shutdown();
    // No more pipeline creators. Texture owners can keep Device alive past the logger.
    save_pipeline_cache(*device, logger);
    active.reset();
    for (auto& frame : frames)
        frame.reset();
    if (emberPipeline)
        device->destroy(PipelineStorage{emberPipeline});
    if (emberLayout.descriptors)
        device->destroy(emberLayout);
    effects.clear();
    sharedTextures.clear();
    framebuffers.clear();
    screen = {};
    immediate.geometry.reset();
    immediate.white.reset();
    white.reset();
    for (auto view : swapViews)
        vkDestroyImageView(device->logical, view, nullptr);
    for (auto semaphore : presentSemaphores)
        vkDestroySemaphore(device->logical, semaphore, nullptr);
    if (swapchain)
        vkDestroySwapchainKHR(device->logical, swapchain, nullptr);
    if (device->surface) {
        vkDestroySurfaceKHR(device->instance, device->surface, nullptr);
        device->surface = VK_NULL_HANDLE;
    }
}

Result<void> VulkanRenderer::State::initialize() {
    std::uint32_t extensionCount = 0;
    auto extensions = SDL_Vulkan_GetInstanceExtensions(&extensionCount);
    if (!extensions)
        return std::unexpected(
            RendererException::format("SDL Vulkan extensions: {}", SDL_GetError()));
    std::vector<char const*> instanceExtensions(extensions, extensions + extensionCount);
    std::uint32_t availableCount = 0;
    VK_REQUIRE(vkEnumerateInstanceExtensionProperties(nullptr, &availableCount, nullptr));
    std::vector<VkExtensionProperties> availableExtensions(availableCount);
    VK_REQUIRE(vkEnumerateInstanceExtensionProperties(nullptr, &availableCount,
                                                      availableExtensions.data()));
    bool enumeratePortability = std::ranges::any_of(availableExtensions, [](auto const& extension) {
        return std::string_view(extension.extensionName) ==
               VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
    });
    if (enumeratePortability)
        instanceExtensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    device->swapchainColorspace =
        std::ranges::any_of(availableExtensions, [](auto const& extension) {
            return std::string_view(extension.extensionName) ==
                   VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME;
        });
    if (device->swapchainColorspace)
        instanceExtensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    VkApplicationInfo application{};
    application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application.pApplicationName = "Asterbound";
    application.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo instance{};
    instance.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance.pApplicationInfo = &application;
    instance.enabledExtensionCount = instanceExtensions.size();
    instance.ppEnabledExtensionNames = instanceExtensions.data();
    if (enumeratePortability)
        instance.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    VK_REQUIRE(vkCreateInstance(&instance, nullptr, &device->instance));
    if (!SDL_Vulkan_CreateSurface(&window, device->instance, nullptr, &device->surface))
        return std::unexpected(RendererException::format("SDL Vulkan surface: {}", SDL_GetError()));
    std::uint32_t count = 0;
    VK_REQUIRE(vkEnumeratePhysicalDevices(device->instance, &count, nullptr));
    std::vector<VkPhysicalDevice> physicalDevices(count);
    VK_REQUIRE(vkEnumeratePhysicalDevices(device->instance, &count, physicalDevices.data()));
    int bestScore = -1;
    VkPhysicalDeviceVulkan12Features enabled12{};
    enabled12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    for (auto physical : physicalDevices) {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(physical, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3)
            continue;
        VkPhysicalDeviceVulkan13Features features13{};
        features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        VkPhysicalDeviceVulkan12Features features12{};
        features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        features13.pNext = &features12;
        VkPhysicalDeviceFeatures2 features{};
        features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features.pNext = &features13;
        vkGetPhysicalDeviceFeatures2(physical, &features);
        if (!features13.dynamicRendering)
            continue;
        std::uint32_t extensionCount = 0;
        VK_REQUIRE(
            vkEnumerateDeviceExtensionProperties(physical, nullptr, &extensionCount, nullptr));
        std::vector<VkExtensionProperties> available(extensionCount);
        VK_REQUIRE(vkEnumerateDeviceExtensionProperties(physical, nullptr, &extensionCount,
                                                        available.data()));
        auto has = [&](std::string_view name) {
            return std::ranges::any_of(available, [&](auto const& extension) {
                return name == extension.extensionName;
            });
        };
        if (!has(VK_KHR_SWAPCHAIN_EXTENSION_NAME) || !has(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME))
            continue;
        std::uint32_t families = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &families, nullptr);
        std::vector<VkQueueFamilyProperties> queues(families);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &families, queues.data());
        for (std::uint32_t family = 0; family < families; ++family) {
            VkBool32 present = false;
            VK_REQUIRE(
                vkGetPhysicalDeviceSurfaceSupportKHR(physical, family, device->surface, &present));
            if (!(queues[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present)
                continue;
            int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
                        : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                                                                          : 1;
            if (score > bestScore) {
                bestScore = score;
                device->physical = physical;
                device->family = family;
                // timestampComputeAndGraphics need not be true if this
                // particular graphics queue family supports timestamps.
                auto bits = queues[family].timestampValidBits;
                device->timestampMask = bits && properties.limits.timestampPeriod > 0
                                            ? ~std::uint64_t{0} >> (64 - bits)
                                            : 0;
                device->properties = properties;
                enabled12.timelineSemaphore = features12.timelineSemaphore;
                device->sampleShading = features.features.sampleRateShading;
                device->computeQueue = queues[family].queueFlags & VK_QUEUE_COMPUTE_BIT;
                device->portability = has("VK_KHR_portability_subset");
                device->hdrMetadata = has(VK_EXT_HDR_METADATA_EXTENSION_NAME);
            }
        }
    }
    if (!device->physical)
        return std::unexpected(RendererException("Vulkan requires a Vulkan 1.3 device with dynamic "
                                                 "rendering and a graphics/present queue"));
    // Compute is optional. Keep the graphics-only path for portability devices
    // and formats that cannot combine attachment, sampling and storage uses.
    VkImageFormatProperties bounce{};
    device->bounceStorage =
        device->computeQueue &&
        vkGetPhysicalDeviceImageFormatProperties(device->physical, VK_FORMAT_R16G16B16A16_SFLOAT,
                                                 VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                 IMAGE_USAGE | VK_IMAGE_USAGE_STORAGE_BIT, 0,
                                                 &bounce) == VK_SUCCESS &&
        bounce.maxExtent.width >= 96 && bounce.maxExtent.height >= 384;
    float priority = 1;
    VkDeviceQueueCreateInfo queue{};
    queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue.queueFamilyIndex = device->family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features enabled13{};
    enabled13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    enabled13.dynamicRendering = VK_TRUE;
    enabled13.pNext = &enabled12;
    VkPhysicalDeviceFeatures enabled{};
    enabled.sampleRateShading = device->sampleShading;
    std::vector<char const*> deviceExtensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME,
                                              VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME};
    if (device->portability)
        deviceExtensions.push_back("VK_KHR_portability_subset");
    if (device->hdrMetadata)
        deviceExtensions.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
    VkDeviceCreateInfo logical{};
    logical.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    logical.pNext = &enabled13;
    logical.queueCreateInfoCount = 1;
    logical.pQueueCreateInfos = &queue;
    logical.enabledExtensionCount = deviceExtensions.size();
    logical.ppEnabledExtensionNames = deviceExtensions.data();
    logical.pEnabledFeatures = &enabled;
    VK_REQUIRE(vkCreateDevice(device->physical, &logical, nullptr, &device->logical));
    vkGetDeviceQueue(device->logical, device->family, 0, &device->queue);
    VmaAllocatorCreateInfo allocator{};
    allocator.instance = device->instance;
    allocator.physicalDevice = device->physical;
    allocator.device = device->logical;
    allocator.vulkanApiVersion = application.apiVersion;
    VK_REQUIRE(vmaCreateAllocator(&allocator, &device->allocator));
    RENDER_REQUIRE(logger.info("Vulkan device: '{}' API {}.{}.{}", device->properties.deviceName,
                               VK_API_VERSION_MAJOR(device->properties.apiVersion),
                               VK_API_VERSION_MINOR(device->properties.apiVersion),
                               VK_API_VERSION_PATCH(device->properties.apiVersion)));
    initialize_pipeline_cache(*device, logger);
    if (enabled12.timelineSemaphore) {
        VkSemaphoreTypeCreateInfo type{};
        type.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        info.pNext = &type;
        VK_REQUIRE(vkCreateSemaphore(device->logical, &info, nullptr, &device->timeline));
    }
    for (auto& slot : frames) {
        slot = std::make_unique<Frame>(uploads);
        slot->device = device;
        VkCommandPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = device->family;
        VK_REQUIRE(vkCreateCommandPool(device->logical, &pool, nullptr, &slot->pool));
        VkCommandBufferAllocateInfo command{};
        command.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command.commandPool = slot->pool;
        command.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command.commandBufferCount = 1;
        VK_REQUIRE(vkAllocateCommandBuffers(device->logical, &command, &slot->command));
        if (!device->timeline) {
            VkFenceCreateInfo fence{};
            fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            VK_REQUIRE(vkCreateFence(device->logical, &fence, nullptr, &slot->fence));
        }
        if (device->traceFrames && device->timestampMask) {
            VkQueryPoolCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            info.queryType = VK_QUERY_TYPE_TIMESTAMP;
            info.queryCount = 3;
            VK_REQUIRE(vkCreateQueryPool(device->logical, &info, nullptr, &slot->statsPool));
        }
        VkSemaphoreCreateInfo semaphore{};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VK_REQUIRE(vkCreateSemaphore(device->logical, &semaphore, nullptr, &slot->acquired));
    }
    auto texture = make_ref<VkTexture>();
    texture->dimensions = Vec2U(1, 1);
    auto image = image_from_pixels(device,
                                   ImageView(Image::filled({1, 1}, Vec4B(255, 255, 255, 255),
                                                           PixelFormat::RGBA32)),
                                   TextureAddressing::Clamp, TextureFiltering::Nearest);
    if (!image)
        return std::unexpected(std::move(image.error()));
    texture->image = std::move(*image);
    white = TexturePtr(std::move(texture));
    immediate.device = device;
    immediate.white = white;
    RENDER_REQUIRE(
        load_effect("internal", JsonObject(),
                    {{"vertex", String(BASIC_VERTEX)}, {"fragment", String(BASIC_FRAGMENT)}}));
    RENDER_REQUIRE(
        load_effect("internalCopy", JsonObject(),
                    {{"vertex", String(BASIC_VERTEX)}, {"fragment", String(COPY_FRAGMENT)}}));
    RENDER_REQUIRE(load_effect("internalOutput", JsonObject(),
                               {{"vertex", String(BASIC_VERTEX)},
                                {"fragment", String(vulkan_shaders::OUTPUT_FRAGMENT)}}));
    currentEffect = "internal";
    int width = 0, height = 0;
    if (!SDL_GetWindowSizeInPixels(&window, &width, &height))
        return std::unexpected(
            RendererException::format("SDL Vulkan drawable size: {}", SDL_GetError()));
    size = Vec2U(std::max(width, 0), std::max(height, 0));
    return recreate_swapchain();
}

Result<Target> VulkanRenderer::State::make_target(Vec2U dimensions, VkFormat format,
                                                  VkSampleCountFlagBits sampleCount,
                                                  TextureAddressing addressing,
                                                  TextureFiltering filtering, bool alpha,
                                                  bool storage) {
    if (dimensions[0] > device->properties.limits.maxViewportDimensions[0] ||
        dimensions[1] > device->properties.limits.maxViewportDimensions[1])
        return std::unexpected(
            RendererException("Vulkan framebuffer dimensions exceed device viewport limits"));
    VkFormatProperties properties;
    vkGetPhysicalDeviceFormatProperties(device->physical, format, &properties);
    if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT))
        return std::unexpected(
            SurfaceFormatUnavailable::
                format("Vulkan framebuffer format {} does not support alpha blending",
                       static_cast<int>(format)));
    if (auto cached =
            targetPool.take(dimensions, format, sampleCount, addressing, filtering, alpha, storage))
        return std::move(*cached);
    auto color =
        make_image(device, dimensions, format, sampleCount, addressing, filtering, storage);
    if (!color)
        return std::unexpected(std::move(color.error()));
    Target target{*color, *color};
    if (sampleCount != VK_SAMPLE_COUNT_1_BIT) {
        auto resolve =
            make_image(device, dimensions, format, VK_SAMPLE_COUNT_1_BIT, addressing, filtering);
        if (!resolve)
            return std::unexpected(std::move(resolve.error()));
        target.resolve = std::move(*resolve);
    }
    if (!alpha) {
        auto& image = *target.resolve;
        image.opaque = true;
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = image.handle;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = image.format;
        view.components.a = VK_COMPONENT_SWIZZLE_ONE;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_REQUIRE(vkCreateImageView(device->logical, &view, nullptr, &image.sampledView));
    }
    return target;
}

Result<void> VulkanRenderer::State::recreate_swapchain() {
    if (active)
        return std::unexpected(
            RendererException("Cannot recreate Vulkan swapchain inside a frame"));
    if (!size[0] || !size[1])
        return {};
    VK_REQUIRE(vkDeviceWaitIdle(device->logical));
    VkSurfaceCapabilitiesKHR capabilities;
    VK_REQUIRE(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device->physical, device->surface,
                                                         &capabilities));
    VkExtent2D newExtent = capabilities.currentExtent;
    if (newExtent.width == UINT32_MAX) {
        newExtent.width = std::clamp(size[0], capabilities.minImageExtent.width,
                                     capabilities.maxImageExtent.width);
        newExtent.height = std::clamp(size[1], capabilities.minImageExtent.height,
                                      capabilities.maxImageExtent.height);
    }
    if (!newExtent.width || !newExtent.height)
        return std::unexpected(RendererException("Vulkan surface has no drawable extent; restore "
                                                 "the window before changing output settings"));
    if ((capabilities.supportedUsageFlags &
         (VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) !=
        (VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
        return std::unexpected(RendererException(
            "Vulkan surface does not support color attachment presentation image transfers"));
    std::uint32_t count = 0;
    VK_REQUIRE(
        vkGetPhysicalDeviceSurfaceFormatsKHR(device->physical, device->surface, &count, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(count);
    VK_REQUIRE(vkGetPhysicalDeviceSurfaceFormatsKHR(device->physical, device->surface, &count,
                                                    formats.data()));
    if (formats.size() == 1 && formats[0].format == VK_FORMAT_UNDEFINED)
        formats[0].format = VK_FORMAT_B8G8R8A8_UNORM;
    bool hdrOutput = outputSettings.mode == RenderOutputMode::Hdr10;
    if (hdrOutput && !device->swapchainColorspace)
        return std::unexpected(
            SurfaceFormatUnavailable("HDR10 requires VK_EXT_swapchain_colorspace; use SDR or a "
                                     "Vulkan driver/window system exposing HDR output"));
    auto chosen = std::find_if(formats.begin(), formats.end(), [hdrOutput](auto const& format) {
        if (hdrOutput)
            return (format.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
                    format.format == VK_FORMAT_A2R10G10B10_UNORM_PACK32) &&
                   format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT;
        return (format.format == VK_FORMAT_B8G8R8A8_UNORM ||
                format.format == VK_FORMAT_R8G8B8A8_UNORM) &&
               format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    if (chosen == formats.end())
        return std::unexpected(SurfaceFormatUnavailable(
            hdrOutput
                ? "HDR10 unavailable: this Vulkan surface does not advertise HDR10 ST2084 with a "
                  "10-bit UNORM format; enable HDR in a capable display/compositor or select SDR"
                : "Vulkan surface has no non-sRGB RGBA8/BGRA8 presentation format"));
    VkFormatProperties formatSupport;
    vkGetPhysicalDeviceFormatProperties(device->physical, chosen->format, &formatSupport);
    if (!(formatSupport.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT))
        return std::unexpected(
            SurfaceFormatUnavailable("Vulkan presentation format cannot receive a color blit"));
    VK_REQUIRE(vkGetPhysicalDeviceSurfacePresentModesKHR(device->physical, device->surface, &count,
                                                         nullptr));
    std::vector<VkPresentModeKHR> modes(count);
    VK_REQUIRE(vkGetPhysicalDeviceSurfacePresentModesKHR(device->physical, device->surface, &count,
                                                         modes.data()));
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync) {
        if (std::ranges::find(modes, VK_PRESENT_MODE_IMMEDIATE_KHR) != modes.end())
            mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
        else if (std::ranges::find(modes, VK_PRESENT_MODE_MAILBOX_KHR) != modes.end())
            mode = VK_PRESENT_MODE_MAILBOX_KHR;
        else
            return std::unexpected(RendererException(
                "Vulkan surface cannot disable VSync: no immediate or mailbox presentation mode"));
    }
    auto imageCount = std::max(2u, capabilities.minImageCount + 1);
    if (capabilities.maxImageCount)
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    if (imageCount < 2)
        return std::unexpected(
            RendererException("Vulkan ImGui requires at least two swapchain images"));
    VkCompositeAlphaFlagBitsKHR composite = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    for (auto candidate :
         {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
          VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR})
        if (capabilities.supportedCompositeAlpha & candidate) {
            composite = candidate;
            break;
        }
    auto dimensions = Vec2U(newExtent.width, newExtent.height);
    auto screenTarget =
        make_target(dimensions,
                    hdrOutput ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM,
                    VK_SAMPLE_COUNT_1_BIT, TextureAddressing::Clamp, TextureFiltering::Nearest);
    if (!screenTarget)
        return std::unexpected(std::move(screenTarget.error()));
    Target compositionTarget, encodedTarget;
    if (hdrOutput) {
        auto composition =
            make_target(dimensions, VK_FORMAT_R16G16B16A16_SFLOAT, VK_SAMPLE_COUNT_1_BIT,
                        TextureAddressing::Clamp, TextureFiltering::Nearest);
        if (!composition)
            return std::unexpected(std::move(composition.error()));
        compositionTarget = std::move(*composition);
        auto encoded = make_target(dimensions, chosen->format, VK_SAMPLE_COUNT_1_BIT,
                                   TextureAddressing::Clamp, TextureFiltering::Nearest);
        if (!encoded)
            return std::unexpected(std::move(encoded.error()));
        encodedTarget = std::move(*encoded);
    }
    auto targets = create_targets(config);
    if (!targets)
        return std::unexpected(std::move(targets.error()));
    if (outputSettings.mode != RenderOutputMode::Legacy) {
        auto mapped = pipeline(*effects.at("internalOutput"),
                               {screenTarget->color->format, VK_SAMPLE_COUNT_1_BIT, true, false});
        if (!mapped)
            return std::unexpected(std::move(mapped.error()));
        if (hdrOutput) {
            auto encoded = pipeline(*effects.at("internalOutput"),
                                    {chosen->format, VK_SAMPLE_COUNT_1_BIT, true, false});
            if (!encoded)
                return std::unexpected(std::move(encoded.error()));
        }
    }
    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = device->surface;
    info.minImageCount = imageCount;
    info.imageFormat = chosen->format;
    info.imageColorSpace = chosen->colorSpace;
    info.imageExtent = newExtent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = capabilities.currentTransform;
    info.compositeAlpha = composite;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = swapchain;
    // Passing oldSwapchain retires it even if creation fails. Prepare independent
    // resources first, then remove the old generation from acquire/present state.
    struct SwapchainGuard {
        VkDevice device;
        VkSwapchainKHR swapchain;
        std::vector<VkImageView> views;
        std::vector<VkSemaphore> semaphores;
        ~SwapchainGuard() {
            for (auto view : views)
                vkDestroyImageView(device, view, nullptr);
            for (auto semaphore : semaphores)
                vkDestroySemaphore(device, semaphore, nullptr);
            if (swapchain)
                vkDestroySwapchainKHR(device, swapchain, nullptr);
        }
    };
    SwapchainGuard retired{device->logical, std::exchange(swapchain, VK_NULL_HANDLE),
                           std::move(swapViews), std::move(presentSemaphores)};
    swapImages.clear();
    swapLayouts.clear();
    dirtySwapchain = true;
    SwapchainGuard guard{device->logical, VK_NULL_HANDLE, {}, {}};
    VK_REQUIRE(vkCreateSwapchainKHR(device->logical, &info, nullptr, &guard.swapchain));
    VK_REQUIRE(vkGetSwapchainImagesKHR(device->logical, guard.swapchain, &count, nullptr));
    if (device->traceFrames)
        std::println(stderr, "vk-swapchain mode={} images={} width={} height={}",
                     static_cast<int>(mode), count, newExtent.width, newExtent.height);
    std::vector<VkImage> images(count);
    VK_REQUIRE(vkGetSwapchainImagesKHR(device->logical, guard.swapchain, &count, images.data()));
    for (auto image : images) {
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = chosen->format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView handle;
        VK_REQUIRE(vkCreateImageView(device->logical, &view, nullptr, &handle));
        guard.views.push_back(handle);
        VkSemaphoreCreateInfo semaphore{};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkSemaphore ready;
        VK_REQUIRE(vkCreateSemaphore(device->logical, &semaphore, nullptr, &ready));
        guard.semaphores.push_back(ready);
    }
    auto newGuiFormat = hdrOutput ? VK_FORMAT_R16G16B16A16_SFLOAT : chosen->format;
    if (gui && newGuiFormat != guiFormat) {
        auto oldFormat = guiFormat;
        ImGui_ImplVulkan_Shutdown();
        gui = false;
        auto initialized = initialize_gui(newGuiFormat, hdrOutput);
        if (!initialized) {
            if (gui) {
                ImGui_ImplVulkan_Shutdown();
                gui = false;
            }
            auto restored = initialize_gui(oldFormat, oldFormat == VK_FORMAT_R16G16B16A16_SFLOAT);
            if (!restored)
                return std::unexpected(
                    RendererException::
                        format("Vulkan output change failed: {}; restoring ImGui also failed: {}",
                               initialized.error().what(), restored.error().what()));
            return std::unexpected(std::move(initialized.error()));
        }
    }
    swapchain = std::exchange(guard.swapchain, VK_NULL_HANDLE);
    swapViews = std::move(guard.views);
    presentSemaphores = std::move(guard.semaphores);
    swapImages = std::move(images);
    swapLayouts.assign(swapImages.size(), VK_IMAGE_LAYOUT_UNDEFINED);
    swapFormat = chosen->format;
    extent = newExtent;
    screen = std::move(*screenTarget);
    guiComposition = std::move(compositionTarget);
    encodedOutput = std::move(encodedTarget);
    install_targets(config, std::move(*targets));
    dirtySwapchain = false;
    update_hdr_metadata();
    return {};
}

void VulkanRenderer::State::update_hdr_metadata() {
    if (outputSettings.mode == RenderOutputMode::Hdr10 && device->hdrMetadata) {
        auto setMetadata = reinterpret_cast<PFN_vkSetHdrMetadataEXT>(
            vkGetDeviceProcAddr(device->logical, "vkSetHdrMetadataEXT"));
        if (setMetadata) {
            VkHdrMetadataEXT metadata{};
            metadata.sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT;
            metadata.displayPrimaryRed = {0.708f, 0.292f};
            metadata.displayPrimaryGreen = {0.170f, 0.797f};
            metadata.displayPrimaryBlue = {0.131f, 0.046f};
            metadata.whitePoint = {0.3127f, 0.3290f};
            metadata.maxLuminance = outputSettings.peakNits;
            metadata.minLuminance = 0;
            metadata.maxContentLightLevel = outputSettings.peakNits;
            // No measured MaxFALL is available. Zero leaves it unspecified rather
            // than claiming that paper-white or peak is a measured frame average.
            metadata.maxFrameAverageLightLevel = 0;
            setMetadata(device->logical, 1, &swapchain, &metadata);
        }
    }
}

Result<void> VulkanRenderer::State::initialize_gui(VkFormat format, bool hdrOutput) {
    if (gui)
        return {};
    if (format == VK_FORMAT_UNDEFINED) {
        hdrOutput = outputSettings.mode == RenderOutputMode::Hdr10;
        format = hdrOutput ? VK_FORMAT_R16G16B16A16_SFLOAT : swapFormat;
    }
    if (format == VK_FORMAT_UNDEFINED)
        format = VK_FORMAT_B8G8R8A8_UNORM;
    if (hdrOutput && guiHdrShader.empty()) {
        auto shader = compile_shader(device, "internalImGuiHdr", String(GUI_HDR_FRAGMENT),
                                     SRGB_DECODE, shaderc_fragment_shader, std::ref(guiHdrShader));
        if (!shader)
            return std::unexpected(std::move(shader.error()));
        vkDestroyShaderModule(device->logical, *shader, nullptr);
        auto vertex =
            compile_shader(device, "internalImGuiHdrVertex", String(GUI_HDR_VERTEX), SRGB_DECODE,
                           shaderc_vertex_shader, std::ref(guiHdrVertexShader));
        if (!vertex) {
            guiHdrShader.clear();
            return std::unexpected(std::move(vertex.error()));
        }
        vkDestroyShaderModule(device->logical, *vertex, nullptr);
    }
    guiFormat = format;
    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = device->instance;
    info.PhysicalDevice = device->physical;
    info.Device = device->logical;
    info.QueueFamily = device->family;
    info.Queue = device->queue;
    info.PipelineCache = device->pipelineCache;
    info.DescriptorPoolSize = 1024;
    info.MinImageCount = 2;
    info.ImageCount = std::max<std::size_t>(2, swapImages.size());
    info.UseDynamicRendering = true;
    info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    auto& renderingInfo = info.PipelineInfoMain.PipelineRenderingCreateInfo;
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &guiFormat;
    if (hdrOutput) {
        info.CustomShaderFragCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.CustomShaderFragCreateInfo.codeSize = guiHdrShader.size() * sizeof(std::uint32_t);
        info.CustomShaderFragCreateInfo.pCode = guiHdrShader.data();
        info.CustomShaderVertCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.CustomShaderVertCreateInfo.codeSize =
            guiHdrVertexShader.size() * sizeof(std::uint32_t);
        info.CustomShaderVertCreateInfo.pCode = guiHdrVertexShader.data();
    }
    info.MinAllocationSize = 1024uz * 1024;
    gGuiResult = VK_SUCCESS;
    info.CheckVkResultFn = check_gui_result;
    if (!ImGui_ImplVulkan_Init(&info))
        return std::unexpected(RendererException("Could not initialize ImGui Vulkan renderer"));
    gui = true;
    if (gGuiResult != VK_SUCCESS)
        return vkError("ImGui initialization", gGuiResult);
    return {};
}

namespace {
bool shader_identifier(String const& name) {
    std::string_view text = name.utf8();
    if (text.empty() || !(text[0] == '_' || (text[0] >= 'A' && text[0] <= 'Z') ||
                          (text[0] >= 'a' && text[0] <= 'z')))
        return false;
    return std::ranges::all_of(text, [](char c) {
        return c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               (c >= '0' && c <= '9');
    });
}
Result<RenderEffectParameter> parse_parameter(String const& type, Json const& value) {
    if (type == "bool") {
        return value.as<bool>().transform(
            [](auto const& parsed) { return RenderEffectParameter(parsed); });
    } else if (type == "int") {
        auto parsed = value.as<std::int64_t>();
        if (!parsed)
            return std::unexpected(std::move(parsed.error()));
        if (*parsed < std::numeric_limits<int>::min() || *parsed > std::numeric_limits<int>::max())
            return std::unexpected(
                RendererException("Vulkan integer effect parameter is outside int32 range"));
        return RenderEffectParameter(static_cast<int>(*parsed));
    } else if (type == "float") {
        return value.as<float>().transform(
            [](auto const& parsed) { return RenderEffectParameter(parsed); });
    } else if (type == "vec2") {
        return value.as<Vec2F>().transform(
            [](auto const& parsed) { return RenderEffectParameter(parsed); });
    } else if (type == "vec3") {
        return value.as<Vec3F>().transform(
            [](auto const& parsed) { return RenderEffectParameter(parsed); });
    } else if (type == "vec4") {
        return value.as<Vec4F>().transform(
            [](auto const& parsed) { return RenderEffectParameter(parsed); });
    }
    return std::unexpected(
        RendererException::format("Unknown Vulkan effect parameter type '{}'", type));
}
Result<VkShaderModule>
compile_shader(std::shared_ptr<Device> const& device, String const& name, String const& source,
               std::string_view declarations, shaderc_shader_kind kind,
               std::optional<std::reference_wrapper<std::vector<std::uint32_t>>> retainedWords) {
    std::string_view text = source.utf8();
    auto lineEnd = text.find('\n');
    if (!text.starts_with("#version 450") || lineEnd == std::string_view::npos)
        return std::unexpected(
            ShaderIncompatible::format("Vulkan shader '{}' must start with #version 450", name));
    auto insertion = lineEnd + 1;
    unsigned originalLine = 2;
    bool inComment = false;
    while (insertion < text.size()) {
        auto end = text.find('\n', insertion);
        if (end == std::string_view::npos)
            break;
        auto line = text.substr(insertion, end - insertion);
        for (;;) {
            if (inComment) {
                auto close = line.find("*/");
                if (close == std::string_view::npos) {
                    line = {};
                    break;
                }
                line.remove_prefix(close + 2);
                inComment = false;
            }
            auto first = line.find_first_not_of(" \t\r");
            line = first == std::string_view::npos ? std::string_view{} : line.substr(first);
            if (!line.starts_with("/*"))
                break;
            line.remove_prefix(2);
            inComment = true;
        }
        if (!line.empty() && !line.starts_with("//") && !line.starts_with("#extension") &&
            !line.starts_with("#define") && !line.starts_with("#pragma")) {
            // Include a closing leading block-comment delimiter before declarations,
            // even when the first GLSL token follows it on the same source line.
            insertion = static_cast<std::size_t>(line.data() - text.data());
            break;
        }
        insertion = end + 1;
        ++originalLine;
    }
    std::string expanded;
    expanded.reserve(text.size() + declarations.size() + 32);
    expanded.append(text.substr(0, insertion));
    expanded.append(declarations);
    expanded += std::format("\n#line {}\n", originalLine);
    expanded.append(text.substr(insertion));
    struct Compiler {
        shaderc_compiler_t compiler = shaderc_compiler_initialize();
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compilation_result_t result = nullptr;
        ~Compiler() {
            if (result)
                shaderc_result_release(result);
            if (options)
                shaderc_compile_options_release(options);
            if (compiler)
                shaderc_compiler_release(compiler);
        }
    } compiler;
    if (!compiler.compiler || !compiler.options)
        return std::unexpected(RendererException("Could not allocate shaderc compiler"));
    // Dynamic rendering requires the 1.3 API, not optional 1.3 shader features.
    // Keep discard as OpKill instead of requiring shaderDemoteToHelperInvocation.
    shaderc_compile_options_set_target_env(compiler.options, shaderc_target_env_vulkan,
                                           shaderc_env_version_vulkan_1_2);
    shaderc_compile_options_set_target_spirv(compiler.options, shaderc_spirv_version_1_5);
    shaderc_compile_options_set_source_language(compiler.options, shaderc_source_language_glsl);
    compiler.result = shaderc_compile_into_spv(compiler.compiler, expanded.data(), expanded.size(),
                                               kind, name.utf8().c_str(), "main", compiler.options);
    if (!compiler.result)
        return std::unexpected(
            RendererException::format("shaderc returned no result for '{}'", name));
    auto status = shaderc_result_get_compilation_status(compiler.result);
    if (status == shaderc_compilation_status_compilation_error)
        return std::unexpected(
            ShaderIncompatible::format("Vulkan shader '{}': {}", name,
                                       shaderc_result_get_error_message(compiler.result)));
    if (status != shaderc_compilation_status_success)
        return std::unexpected(
            RendererException::format("Vulkan shader '{}': {}", name,
                                      shaderc_result_get_error_message(compiler.result)));
    auto bytes = shaderc_result_get_length(compiler.result);
    if (bytes % sizeof(std::uint32_t))
        return std::unexpected(RendererException("shaderc returned unaligned SPIR-V"));
    std::vector<std::uint32_t> words(bytes / sizeof(std::uint32_t));
    std::memcpy(words.data(), shaderc_result_get_bytes(compiler.result), bytes);
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = bytes;
    info.pCode = words.data();
    VkShaderModule module;
    VK_REQUIRE(vkCreateShaderModule(device->logical, &info, nullptr, &module));
    if (retainedWords)
        retainedWords->get() = std::move(words);
    return module;
}

struct BounceDispatch {
    float worldWidth;
    std::int32_t emitters;
    std::uint32_t patches = 0;
};

Result<void> prepare_bounce_compute(Effect& effect, String const& source) {
    auto& device = *effect.device;
    auto& layout = effect.bounceLayout;
    std::array<VkDescriptorSetLayoutBinding, 4> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    for (unsigned i = 1; i < bindings.size(); ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT,
                       nullptr};
    VkDescriptorSetLayoutCreateInfo descriptors{};
    descriptors.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptors.bindingCount = bindings.size();
    descriptors.pBindings = bindings.data();
    VK_REQUIRE(
        vkCreateDescriptorSetLayout(device.logical, &descriptors, nullptr, &layout.descriptors));
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(BounceDispatch)};
    VkPipelineLayoutCreateInfo pipelineLayout{};
    pipelineLayout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayout.setLayoutCount = 1;
    pipelineLayout.pSetLayouts = &layout.descriptors;
    pipelineLayout.pushConstantRangeCount = 1;
    pipelineLayout.pPushConstantRanges = &range;
    VK_REQUIRE(vkCreatePipelineLayout(device.logical, &pipelineLayout, nullptr, &layout.layout));
    auto shader = compile_shader(effect.device, "terrainBounce.compute", source,
                                 "#define STAR_BOUNCE_COMPUTE 1\n", shaderc_compute_shader);
    if (!shader)
        return std::unexpected(std::move(shader.error()));
    layout.shaders[0] = *shader;
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = *shader;
    info.stage.pName = "main";
    info.layout = layout.layout;
    VK_REQUIRE(vkCreateComputePipelines(device.logical, device.pipelineCache, 1, &info, nullptr,
                                        &effect.bouncePipeline));
    ++device.pipelinesCreated;
    return {};
}
}  // namespace

#define JSON_REQUIRE(name, expression)                                                             \
    auto name = (expression);                                                                      \
    if (!name)                                                                                     \
    return std::unexpected(std::move(name.error()))

static Result<void> read_sampler(auto& texture, Json const& value) {
    struct SamplerNames {
        String addressing, filtering;
    } names;
    constexpr auto SAMPLER =
        json_read_schema(json_fields::read_defaulted("textureAddressing", &SamplerNames::addressing,
                                                     std::string_view("clamp")),
                         json_fields::read_defaulted("textureFiltering", &SamplerNames::filtering,
                                                     std::string_view("nearest")));
    RENDER_REQUIRE(SAMPLER.read_into(value, names));
    JSON_REQUIRE(addressing, enum_value<TEXTURE_ADDRESSING_NAMES>(names.addressing));
    JSON_REQUIRE(filtering, enum_value<TEXTURE_FILTERING_NAMES>(names.filtering));
    texture.addressing = *addressing;
    texture.filtering = *filtering;
    return {};
}

Result<void> VulkanRenderer::State::load_effect(String const& name, Json const& definition,
                                                StringMap<String> const& shaders) {
    auto vertexSource = shaders.find_ref("vertex"), fragmentSource = shaders.find_ref("fragment");
    if (!vertexSource || !fragmentSource)
        return std::unexpected(
            ShaderIncompatible::format("Vulkan effect '{}' requires explicit vertex and fragment "
                                       "shaders in effectShadersVulkan",
                                       name));
    auto effect = std::make_shared<Effect>();
    effect->device = device;
    using namespace json_fields;
    struct EffectFlags {
        bool postProcess, fullOverwrite, surfaceInput;
    } flags;
    constexpr auto FLAGS =
        json_read_schema(read_defaulted("postProcess", &EffectFlags::postProcess),
                         read_defaulted("fullOverwrite", &EffectFlags::fullOverwrite),
                         read_defaulted("worldSurfaceInput", &EffectFlags::surfaceInput));
    RENDER_REQUIRE(FLAGS.read_into(definition, flags));
    effect->fullOverwrite = flags.fullOverwrite;
    if (flags.postProcess)
        effect->timingGroup = &GpuTimings::postProcess;
    else if (name == "terrainShadow")
        effect->timingGroup = &GpuTimings::terrainShadow;
    else if (name == "terrainBounce")
        effect->timingGroup = &GpuTimings::terrainBounce;
    else if (name == "world")
        effect->timingGroup = &GpuTimings::world;
    else if (name == "worldReflection")
        effect->timingGroup = &GpuTimings::worldReflection;
    else if (name == "waterSpriteMask")
        effect->timingGroup = &GpuTimings::waterSpriteMask;
    else if (name == "water")
        effect->timingGroup = &GpuTimings::water;
    effect->config = definition;
    constexpr auto BINDINGS =
        json_read_schema(read_defaulted("includeVBTextures", &Effect::includeTextures, true),
                         read_optional("frameBuffer", &Effect::output),
                         read_optional("blitFrameBuffer", &Effect::blit));
    RENDER_REQUIRE(BINDINGS.read_into(definition, *effect));
    effect->pingPong = effect->output && effect->blit && *effect->output == *effect->blit;
    struct Emission {
        bool output;
        std::optional<String> input;
    } emission;
    constexpr auto EMISSION =
        json_read_schema(read_defaulted("worldEmissionOutput", &Emission::output),
                         read_optional("worldEmissionTexture", &Emission::input));
    RENDER_REQUIRE(EMISSION.read_into(definition, emission));
    // Other effects (notably worldReflection) can load the same shader and
    // config, but never write into the visible world's emission attachment.
    bool writeEmission = name == "world" && effect->output == String("main") && emission.output;
    if (writeEmission && emission.input)
        return std::unexpected(
            RendererException("The Vulkan world effect cannot read its own emission attachment"));
    JSON_REQUIRE(inputs, definition.get<JsonArray>("frameBufferTextures", {}));
    for (auto const& input : *inputs) {
        JSON_REQUIRE(framebuffer, input.opt<String>("framebuffer"));
        if (!*framebuffer)
            continue;
        JSON_REQUIRE(texture, input.get<String>("texture"));
        effect->inputs.emplace_back(*texture, **framebuffer);
        if (effect->output && **framebuffer == *effect->output)
            effect->pingPong = true;
    }
    std::string declarations =
        "#define STAR_FRAME_TIME 1\n"
        "layout(std140,set=0,binding=0) uniform StarUniforms {\n"
        "layout(offset=0) vec2 screenSize;\nlayout(offset=16) mat3 vertexTransform;\n"
        "layout(offset=64) vec2 textureSize0;\nlayout(offset=80) vec2 textureSize1;\n"
        "layout(offset=96) vec2 textureSize2;\nlayout(offset=112) vec2 textureSize3;\n";
    std::set<String> uniformNames{"screenSize",   "vertexTransform", "textureSize0",
                                  "textureSize1", "textureSize2",    "textureSize3",
                                  "texture0",     "texture1",        "texture2",
                                  "texture3",     "starColorState",  "starOutput"};
    JSON_REQUIRE(parameters, definition.get<JsonObject>("effectParameters", {}));
    // Sort public names so the descriptor/uniform ABI does not depend on hash-map
    // insertion order or JSON object serialization order.
    for (auto const& [parameterName, value] : *parameters)
        effect->parameters.emplace(parameterName, Parameter{});
    for (auto& [parameterName, parameter] : effect->parameters) {
        auto found = parameters->find_ref(parameterName);
        auto const& value = found->get();
        struct ParameterConfig {
            String uniform, type;
            bool scriptable;
        } config;
        constexpr auto PARAMETER =
            json_read_schema(read_required("uniform", &ParameterConfig::uniform),
                             read_required("type", &ParameterConfig::type),
                             read_defaulted("scriptable", &ParameterConfig::scriptable));
        RENDER_REQUIRE(PARAMETER.read_into(value, config));
        if (!shader_identifier(config.uniform) || !uniformNames.insert(config.uniform).second)
            return std::unexpected(
                ShaderIncompatible::format("Invalid or duplicate Vulkan uniform '{}'",
                                           config.uniform));
        parameter.uniform = std::move(config.uniform);
        parameter.scriptable = config.scriptable;
        parameter.offset = effect->uniformSize;
        auto const& type = config.type;
        if (type == "bool")
            parameter.type = 5;
        else if (type == "int")
            parameter.type = 1;
        else if (type == "float")
            parameter.type = 0;
        else if (type == "vec2")
            parameter.type = 4;
        else if (type == "vec3")
            parameter.type = 3;
        else if (type == "vec4")
            parameter.type = 2;
        else
            return std::unexpected(
                ShaderIncompatible::format("Unrecognized Vulkan effect parameter type '{}'", type));
        declarations += std::format("layout(offset={}) {} {};\n", effect->uniformSize, type.utf8(),
                                    parameter.uniform.utf8());
        effect->uniformSize += 16;
        JSON_REQUIRE(defaultValue, value.get("default", {}));
        if (!defaultValue->is_null()) {
            auto parsed = parse_parameter(type, *defaultValue);
            if (!parsed)
                return std::unexpected(std::move(parsed.error()));
            parameter.value = *parsed;
        }
    }
    JSON_REQUIRE(textures, definition.get<JsonObject>("effectTextures", {}));
    for (auto const& [textureName, value] : *textures)
        effect->textures.emplace(textureName, EffectTexture{});
    std::uint32_t binding = 5;
    for (auto& [textureName, texture] : effect->textures) {
        auto const& value = textures->find_ref(textureName)->get();
        struct TextureUniforms {
            String uniform;
            std::optional<String> sizeUniform;
        } names;
        constexpr auto UNIFORMS =
            json_read_schema(read_required("textureUniform", &TextureUniforms::uniform),
                             read_optional("textureSizeUniform", &TextureUniforms::sizeUniform));
        RENDER_REQUIRE(UNIFORMS.read_into(value, names));
        auto shared = sharedTextures.find(textureName);
        if (shared != sharedTextures.end() &&
            !(flags.postProcess && flags.surfaceInput && textureName == "terrain") &&
            std::ranges::none_of(effect->inputs,
                                 [&](auto const& input) { return input.first == textureName; }))
            texture.shared = shared->second;
        else
            RENDER_REQUIRE(read_sampler(texture.local, value));
        if (!shader_identifier(names.uniform) || !uniformNames.insert(names.uniform).second)
            return std::unexpected(
                ShaderIncompatible::format("Invalid or duplicate Vulkan texture uniform '{}'",
                                           names.uniform));
        texture.uniform = std::move(names.uniform);
        texture.binding = binding++;
        if (names.sizeUniform) {
            auto& sizeUniform = *names.sizeUniform;
            if (!shader_identifier(sizeUniform) || !uniformNames.insert(sizeUniform).second)
                return std::unexpected(
                    ShaderIncompatible::
                        format("Invalid or duplicate Vulkan texture size uniform '{}'",
                               sizeUniform));
            texture.sizeUniform = std::move(sizeUniform);
            texture.sizeOffset = effect->uniformSize;
            declarations += std::format("layout(offset={}) vec2 {};\n", effect->uniformSize,
                                        texture.sizeUniform.utf8());
            effect->uniformSize += 16;
        }
    }
    if (flags.postProcess && flags.surfaceInput) {
        auto terrain = effect->textures.find("terrain");
        auto offset = effect->parameters.find("terrainOffset");
        auto scale = effect->parameters.find("terrainScale");
        if (terrain == effect->textures.end() || offset == effect->parameters.end() ||
            scale == effect->parameters.end() || offset->second.type != 4 ||
            scale->second.type != 4)
            return std::unexpected(
                ShaderIncompatible::format("Vulkan effect '{}' worldSurfaceInput requires a "
                                           "terrain texture and vec2 "
                                           "terrainOffset and terrainScale parameters",
                                           name));
        effect->surfaceInput = Effect::SurfaceInput{terrain->second.binding - 1,
                                                    offset->second.offset, scale->second.offset};
    }
    if (flags.postProcess) {
        struct WorldFlags {
            bool environment, light, liquid, occlusion, shadow;
        } world;
        constexpr auto WORLD =
            json_read_schema(read_defaulted("worldEnvironmentInput", &WorldFlags::environment),
                             read_defaulted("worldLightInput", &WorldFlags::light),
                             read_defaulted("worldLiquidInput", &WorldFlags::liquid),
                             read_defaulted("worldOcclusionInput", &WorldFlags::occlusion),
                             read_defaulted("worldShadowInput", &WorldFlags::shadow));
        RENDER_REQUIRE(WORLD.read_into(definition, world));
        if (world.environment || world.light || world.liquid || world.occlusion || world.shadow) {
            effect->worldInputs = Effect::WorldInputs{effect->uniformSize, world.light,
                                                      world.liquid, world.occlusion, world.shadow};
            static_assert(sizeof(WorldUniforms) == 7uz * 16);
            declarations += "#define STAR_WORLD_ENVIRONMENT 1\n";
            for (auto field : {"starSun", "starSky", "starView", "starLightTransform",
                               "starLiquidTransform", "starWorldInputs", "starShadowScroll"}) {
                if (!uniformNames.emplace(std::string_view(field)).second)
                    return std::unexpected(
                        ShaderIncompatible::format("Duplicate Vulkan world uniform '{}'", field));
                declarations +=
                    std::format("layout(offset={}) vec4 {};\n", effect->uniformSize, field);
                effect->uniformSize += 16;
            }
        }
    }
    effect->outputOffset = effect->uniformSize;
    declarations += std::
        format("layout(offset={}) vec4 starColorState;\nlayout(offset={}) vec4 starOutput;\n}};\n",
               effect->uniformSize, effect->uniformSize + 16);
    effect->uniformSize += 32;
    declarations += SRGB_DECODE;
    declarations += R"GLSL(
vec3 starLinearToSrgb(vec3 c) {
  precise vec3 high = fma(vec3(1.055), pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)), vec3(-0.055));
  return mix(c * 12.92, high, greaterThan(c, vec3(0.0031308)));
}
vec4 starVertexColor(vec4 c) { return vec4(starColorState.x!=0.0?starSrgbToLinear(c.rgb):c.rgb,c.a); }
)GLSL";
    for (unsigned i = 0; i < 4; ++i)
        declarations +=
            std::format("layout(set=0,binding={}) uniform sampler2D texture{};\n", i + 1, i);
    for (auto const& [textureName, texture] : effect->textures)
        declarations += std::format("layout(set=0,binding={}) uniform sampler2D {};\n",
                                    texture.binding, texture.uniform.utf8());
    if (emission.input) {
        auto const& uniform = *emission.input;
        if (!shader_identifier(uniform) || !uniformNames.insert(uniform).second)
            return std::unexpected(
                RendererException::format("Invalid or duplicate Vulkan texture uniform '{}'",
                                          uniform));
        declarations += std::format("layout(set=0,binding={}) uniform sampler2D {};\n"
                                    "#define STAR_WORLD_EMISSION_INPUT 1\n",
                                    binding++, uniform.utf8());
        effect->emissionReader = true;
    }
    if (auto const& inputs = effect->worldInputs) {
        // Keep in descriptor order with bind_world_inputs. Optional maps do not
        // require framebuffer declarations (or force a surface pass to run).
        for (auto [enabled, sampler] : {std::pair{inputs->light, "starLightMap"},
                                        {inputs->liquid, "starLiquidMap"},
                                        {inputs->liquid, "starLiquidOptics"},
                                        {inputs->liquid, "starLiquidGeometry"},
                                        {inputs->occlusion, "starOcclusionMap"},
                                        {inputs->shadow, "starShadowMap"}}) {
            if (!enabled)
                continue;
            if (!uniformNames.emplace(std::string_view(sampler)).second)
                return std::unexpected(
                    ShaderIncompatible::format("Duplicate Vulkan world sampler '{}'", sampler));
            declarations +=
                std::format("layout(set=0,binding={}) uniform sampler2D {};\n", binding++, sampler);
        }
    }
    if (effect->uniformSize > device->properties.limits.maxUniformBufferRange ||
        binding - 1 > device->properties.limits.maxPerStageDescriptorSamplers)
        return std::unexpected(
            RendererException::format("Vulkan effect '{}' exceeds device uniform/sampler limits",
                                      name));
    for (auto const& [texture, framebuffer] : effect->inputs)
        if (!effect->textures.contains(texture))
            return std::unexpected(
                ShaderIncompatible::
                    format("Vulkan effect '{}' framebuffer input '{}' has no effectTextures entry",
                           name, texture));
    auto vertex = compile_shader(device, name + ".vertex", vertexSource->get(), declarations,
                                 shaderc_vertex_shader);
    if (!vertex)
        return std::unexpected(std::move(vertex.error()));
    effect->vertex = *vertex;
    auto fragment = compile_shader(device, name + ".fragment", fragmentSource->get(), declarations,
                                   shaderc_fragment_shader);
    if (!fragment)
        return std::unexpected(std::move(fragment.error()));
    effect->fragment = *fragment;
    // A mod may replace any stage, the shared receiver or the binding ABI
    // independently. Only the complete patch contract bypasses rasterization.
    if (name == "terrainBounce" && device->bounceStorage && effect->output == name &&
        !effect->blit && !effect->includeTextures && effect->inputs.empty() &&
        !effect->emissionReader &&
        vertexSource->get().utf8().contains("// @asterbound:bounce-compute-v1") &&
        fragmentSource->get().utf8().contains("// @asterbound:bounce-compute-v1") &&
        fragmentSource->get().utf8().contains("// @asterbound:surface-receiver-culling-v1") &&
        effect->textures.size() == 3 && effect->textures.contains("materialForeground") &&
        effect->textures.contains("materialResponse") &&
        effect->textures.contains("waterEmitters") && effect->parameters.size() == 2 &&
        effect->parameters.contains("surfaceWorldWidth") &&
        effect->parameters.contains("waterEmitterCount") &&
        effect->parameters.at("surfaceWorldWidth").type == 0 &&
        effect->parameters.at("waterEmitterCount").type == 1 &&
        std::ranges::all_of(effect->textures,
                            [](auto const& item) { return item.first == item.second.uniform; }) &&
        std::ranges::all_of(effect->parameters, [](auto const& item) {
            return !item.second.scriptable && item.first == item.second.uniform;
        }))
        RENDER_REQUIRE(prepare_bounce_compute(*effect, fragmentSource->get()));
    if (effect->includeTextures &&
        vertexSource->get().utf8().contains("#ifndef STAR_QUAD_INSTANCE") &&
        fragmentSource->get().utf8().contains("// @asterbound:quad-instance-v1")) {
        auto instance =
            compile_shader(device, name + ".sprite.vertex", vertexSource->get(),
                           declarations + std::string(SPRITE_INPUT), shaderc_vertex_shader);
        if (!instance)
            return std::unexpected(std::move(instance.error()));
        effect->spriteVertex = *instance;
    }
    if (writeEmission) {
        declarations += "#define STAR_WORLD_EMISSION_OUTPUT 1\n";
        effect->emissionWriter.emplace(Effect::EmissionWriter{vertexSource->get(),
                                                              fragmentSource->get(),
                                                              std::move(declarations)});
    }
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    bindings.push_back({0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
                        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    for (std::uint32_t i = 1; i < binding; ++i)
        bindings.push_back({i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo descriptors{};
    descriptors.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptors.bindingCount = bindings.size();
    descriptors.pBindings = bindings.data();
    VK_REQUIRE(
        vkCreateDescriptorSetLayout(device->logical, &descriptors, nullptr, &effect->descriptors));
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &effect->descriptors;
    VK_REQUIRE(vkCreatePipelineLayout(device->logical, &layout, nullptr, &effect->layout));
    RENDER_REQUIRE(flush());
    end_rendering();
    if (name == "world") {
        worldEmission = {};
        worldEmissionReady = false;
        worldSurface = {};
        worldFrame = {};
    }
    if (name == "water")
        worldFrame.water = false;
    if (auto saved = retainedValues.extract(name)) {
        for (auto& [key, value] : saved.mapped()) {
            auto param = effect->parameters.find(key);
            if (param != effect->parameters.end() && param->second.scriptable &&
                param->second.type == value.index())
                param->second.value = value;
        }
    }
    effects[name] = std::move(effect);
    currentEffect = name;
    output = effects[name]->output;
    return {};
}

Result<void> VulkanRenderer::State::allocate_target(Framebuffer& buffer, unsigned index) {
    auto target = make_target(buffer.dimensions, buffer.format, buffer.samples, buffer.addressing,
                              buffer.filtering, buffer.alpha, buffer.storage);
    if (!target)
        return std::unexpected(std::move(target.error()));
    buffer.targets[index] = std::move(*target);
    return {};
}

Result<std::map<String, Framebuffer>>
VulkanRenderer::State::create_targets(Json const& definition) {
    JSON_REQUIRE(definitions, definition.get<JsonObject>("frameBuffers", {}));
    std::map<String, Framebuffer> replacements;
    for (auto const& [name, value] : *definitions) {
        Framebuffer framebuffer;
        using namespace json_fields;
        struct TargetConfig {
            bool transient, singleChannel, clear, alpha, doubleBuffered;
            std::uint64_t divisor;
        } config;
        constexpr auto TARGET =
            json_read_schema(read_defaulted("transient", &TargetConfig::transient),
                             read_defaulted("singleChannel", &TargetConfig::singleChannel),
                             read_defaulted("clear", &TargetConfig::clear, true),
                             read_defaulted("alpha", &TargetConfig::alpha),
                             read_defaulted("double", &TargetConfig::doubleBuffered),
                             read_defaulted("sizeDiv", &TargetConfig::divisor, 1u));
        RENDER_REQUIRE(TARGET.read_into(value, config));
        framebuffer.transient = config.transient;
        framebuffer.clear = config.clear;
        framebuffer.alpha = config.alpha;
        framebuffer.doubleBuffered = config.doubleBuffered;
        if (!config.divisor || config.divisor > std::numeric_limits<unsigned>::max())
            return std::unexpected(RendererException(
                "Vulkan framebuffer sizeDiv must be a positive unsigned integer"));
        JSON_REQUIRE(fixedSize, value.opt<JsonArray>("size"));
        framebuffer.windowSized = !*fixedSize && config.divisor == 1;
        if (*fixedSize) {
            JSON_REQUIRE(parsedSize, json_decode<Vec2U>(**fixedSize));
            if (!(*parsedSize)[0] || !(*parsedSize)[1])
                return std::unexpected(
                    RendererException("Vulkan fixed framebuffer dimensions must be positive"));
            framebuffer.dimensions = *parsedSize;
        } else {
            auto div = static_cast<unsigned>(config.divisor);
            framebuffer.dimensions =
                Vec2U(std::max(1u, size[0] / div), std::max(1u, size[1] / div));
        }
        JSON_REQUIRE(hdrName, value.get<String>("hdr", "Disabled"));
        JSON_REQUIRE(hdrMode, hdrName->to_lower());
        bool floating = false;
        if (*hdrMode == "enabled")
            floating = true;
        else if (*hdrMode == "fromsetting")
            floating = hdr;
        else if (*hdrMode != "disabled")
            return std::unexpected(
                RendererException::format("Unknown Vulkan framebuffer HDR mode '{}'", *hdrName));
        // Every scene/postprocessing target must preserve super-white values,
        // including targets whose legacy configuration explicitly disabled floats.
        floating |= outputSettings.mode != RenderOutputMode::Legacy;
        JSON_REQUIRE(sampleCount, value.get<std::uint64_t>("multisample", samples));
        if (*sampleCount > 64 || (*sampleCount && (*sampleCount & (*sampleCount - 1))))
            return std::unexpected(RendererException(
                "Vulkan framebuffer multisample must be 0 or a power of two up to 64"));
        if (*sampleCount > 1 && !device->sampleShading)
            return std::unexpected(
                RendererException("Vulkan device does not support per-sample shading"));
        auto sampleBits =
            static_cast<VkSampleCountFlagBits>(std::max<std::uint64_t>(*sampleCount, 1));
        RENDER_REQUIRE(read_sampler(framebuffer, value));
        framebuffer.samples = sampleBits;
        framebuffer.format = floating || config.singleChannel ? VK_FORMAT_R16G16B16A16_SFLOAT
                                                              : VK_FORMAT_R8G8B8A8_UNORM;
        if (config.singleChannel) {
            // Probe the complete usage (including resolve and sampler) before
            // allocating. Never treat an allocation failure as a format fallback.
            VkFormatProperties features;
            vkGetPhysicalDeviceFormatProperties(device->physical, VK_FORMAT_R16_SFLOAT, &features);
            VkFormatFeatureFlags required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
            if (framebuffer.filtering == TextureFiltering::Linear)
                required |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
            VkImageFormatProperties support{};
            VkSampleCountFlags counts = sampleBits | VK_SAMPLE_COUNT_1_BIT;
            if ((features.optimalTilingFeatures & required) == required &&
                vkGetPhysicalDeviceImageFormatProperties(device->physical, VK_FORMAT_R16_SFLOAT,
                                                         VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                         IMAGE_USAGE, 0, &support) == VK_SUCCESS &&
                (support.sampleCounts & counts) == counts &&
                framebuffer.dimensions[0] <= support.maxExtent.width &&
                framebuffer.dimensions[1] <= support.maxExtent.height)
                framebuffer.format = VK_FORMAT_R16_SFLOAT;
        }
        framebuffer.storage = device->bounceStorage && name == "terrainBounce" && floating &&
                              !config.singleChannel && !framebuffer.transient &&
                              sampleBits == VK_SAMPLE_COUNT_1_BIT && !framebuffer.doubleBuffered &&
                              framebuffer.dimensions == Vec2U(96, 384);
        if (!framebuffer.transient)
            for (unsigned i = 0; i < (framebuffer.doubleBuffered ? 2u : 1u); ++i)
                RENDER_REQUIRE(allocate_target(framebuffer, i));
        replacements.emplace(name, std::move(framebuffer));
    }
    return replacements;
}

void VulkanRenderer::State::install_targets(Json const& definition,
                                            std::map<String, Framebuffer> replacements) {
    end_rendering();
    for (auto& [name, framebuffer] : framebuffers)
        if (!framebuffer.transient)
            for (auto& target : framebuffer.targets)
                targetPool.recycle(target);
    targetPool.recycle(worldEmission);
    framebuffers = std::move(replacements);
    ++surfaceRevision;
    worldEmission = {};
    worldEmissionReady = false;
    worldSurface = {};
    worldFrame = {};
    reset_framebuffer_inputs();
    config = definition;
    currentEffect = "internal";
    output.reset();
}

void VulkanRenderer::State::reset_framebuffer_inputs() {
    // Effect selections retain concrete image generations, independently of
    // the pins protecting already submitted descriptor sets.
    for (auto& [name, effect] : effects)
        for (auto const& [texture, framebuffer] : effect->inputs)
            effect->textures.at(texture).local.image.reset();
}

void VulkanRenderer::State::retire_transients() {
    bool released = false;
    for (auto& [name, framebuffer] : framebuffers) {
        if (!framebuffer.transient)
            continue;
        for (auto& target : framebuffer.targets) {
            if (!target.color)
                continue;
            if (target.stale) {
                target = {};
                released = true;
            } else {
                target.stale = true;
                target.pendingClear = false;
            }
        }
    }
    if (released)
        reset_framebuffer_inputs();
}

Result<void> VulkanRenderer::State::rebuild_targets(Json const& definition) {
    auto replacements = create_targets(definition);
    if (!replacements)
        return std::unexpected(std::move(replacements.error()));
    install_targets(definition, std::move(*replacements));
    // A reload or MSAA/HDR change can follow start_frame. Even disabled
    // producers can have their output bound as a sampled image before a draw.
    if (active)
        clear_targets();
    return {};
}

void VulkanRenderer::State::end_rendering() {
    if (renderingColor) {
        vkCmdEndRendering(active->get().command);
        renderingColor = renderingEmission = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::State::barrier(GpuImage& image, ImageUse next) {
    // Repeated sampling is read-only. Attachment loads and stores still
    // depend on the preceding rendering instance even without a layout change.
    if (next.layout == SAMPLE_TEXTURE.layout) {
        if (image.use.layout == next.layout)
            return;
        // The same upload can feed both stages without another layout change.
        if (device->bounceStorage)
            next.stage |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    }
    end_rendering();
    transition(active->get().command, image.handle, image.use, next);
    image.use = next;
}

Result<void> VulkanRenderer::State::initialize_texture(SharedTexture& texture) {
    auto image = make_image(device, texture.initialSize, VK_FORMAT_R8G8B8A8_UNORM,
                            VK_SAMPLE_COUNT_1_BIT, texture.addressing, texture.filtering);
    if (!image)
        return std::unexpected(std::move(image.error()));
    device->charge(**image, (*image)->payload_bytes(), 0);
    texture.image = std::move(*image);
    auto& frame = active->get();
    frame.imagePins.push_back(texture.image);
    barrier(*texture.image, TRANSFER_WRITE);
    VkClearColorValue clear{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(frame.command, texture.image->handle, TRANSFER_WRITE.layout, &clear, 1,
                         &range);
    return {};
}

Result<void> VulkanRenderer::State::upload(std::shared_ptr<GpuImage> const& image) {
    auto& frame = active->get();
    if (!image->pending.empty()) {
        barrier(*image, TRANSFER_WRITE);
        for (auto const& patch : image->pending) {
            auto slice = frame.allocate(patch.bytes.size(), 16);
            if (!slice)
                return std::unexpected(std::move(slice.error()));
            std::memcpy(static_cast<std::uint8_t*>(slice->buffer->mapped) + slice->offset,
                        patch.bytes.data(), patch.bytes.size());
            VkBufferImageCopy copy{};
            copy.bufferOffset = slice->offset;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageOffset = {static_cast<std::int32_t>(patch.offset[0]),
                                static_cast<std::int32_t>(patch.offset[1]), 0};
            copy.imageExtent = {patch.size[0], patch.size[1], 1};
            vkCmdCopyBufferToImage(frame.command, slice->buffer->handle, image->handle,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        }
        image->pending.clear();
    }
    barrier(*image, SAMPLE_TEXTURE);
    frame.imagePins.push_back(image);
    return {};
}

Result<void> VulkanRenderer::State::replace_pixels(std::shared_ptr<GpuImage> const& image,
                                                   ImageView const& pixels, bool lightMap) {
    auto stride = image->format == VK_FORMAT_R32G32B32A32_SFLOAT ? 16u : 4u;
    UploadRegion region{{0, 0}, image->size};
    if (active && lightMap && image->lightMap) {
        region = changed_light_map(pixels, {image->lightMap.get(), pixels.data.size()});
        if (!region.size[0])
            return {};
    }
    auto bytes = std::size_t(region.size[0]) * region.size[1] * stride;
    if (!active) {
        // Skipped frames may replace the same unrecorded upload repeatedly. Never use
        // their bytes as the base for a partial copy into an older physical image.
        if (lightMap && !image->pending.empty())
            return copy_pixels(pixels, image->pending.front().bytes);
        Upload replacement;
        if (pixels.empty())
            replacement = {Vec2U(0, 0), image->size, std::vector<std::uint8_t>(bytes, 0)};
        else {
            auto packed = pack_pixels(pixels);
            if (!packed)
                return std::unexpected(std::move(packed.error()));
            replacement = std::move(*packed);
        }
        image->forget_light_map();
        image->pending.clear();
        image->pending.push_back(std::move(replacement));
        return {};
    }
    auto& frame = active->get();
    auto slice = frame.allocate(bytes, 16);
    if (!slice)
        return std::unexpected(std::move(slice.error()));
    auto storage =
        std::span(static_cast<std::uint8_t*>(slice->buffer->mapped) + slice->offset, bytes);
    if (lightMap) {
        // The frame pins this image through completion. A replacement can only write
        // it again after slot reset, and no fallible operation follows the shadow update.
        image->retain_light_map(pixels.data.size());
        auto width = std::size_t(region.size[0]);
        auto rows = region.size[1];
        if (width == pixels.size[0]) {
            width *= rows;
            rows = 1;
        }
        auto sourceOffset =
            (std::size_t(region.offset[1]) * pixels.size[0] + region.offset[0]) * RGB_FLOAT_BYTES;
        for (unsigned y = 0; y < rows; ++y) {
            auto row = pixels.data.subspan(sourceOffset, width * RGB_FLOAT_BYTES);
            expand_rgb_float(row, storage.subspan(y * width * stride, width * stride));
            if (image->lightMap) {
                auto shadow = std::span(image->lightMap.get(), pixels.data.size());
                std::ranges::copy(row, shadow.subspan(sourceOffset, row.size()).begin());
            }
            sourceOffset += std::size_t(pixels.size[0]) * RGB_FLOAT_BYTES;
        }
    } else {
        if (pixels.empty())
            std::ranges::fill(storage, 0);
        else
            RENDER_REQUIRE(copy_pixels(pixels, storage));
        image->forget_light_map();
    }
    image->pending.clear();
    barrier(*image, TRANSFER_WRITE);
    VkBufferImageCopy copy{};
    copy.bufferOffset = slice->offset;
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {static_cast<std::int32_t>(region.offset[0]),
                        static_cast<std::int32_t>(region.offset[1]), 0};
    copy.imageExtent = {region.size[0], region.size[1], 1};
    vkCmdCopyBufferToImage(frame.command, slice->buffer->handle, image->handle,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    frame.imagePins.push_back(image);
    return {};
}

Result<std::reference_wrapper<Target>> VulkanRenderer::State::target() {
    if (copyTarget)
        return *copyTarget;
    if (!output)
        return std::ref(screen);
    auto found = framebuffers.find(*output);
    if (found == framebuffers.end())
        return std::unexpected(
            RendererException::format("Vulkan framebuffer '{}' does not exist", *output));
    auto& framebuffer = found->second;
    auto& target = framebuffer.targets[framebuffer.current];
    if (!target.color)
        RENDER_REQUIRE(allocate_target(framebuffer, framebuffer.current));
    return std::ref(target);
}

void VulkanRenderer::State::materialize_clear(Target& target) {
    if (!target.pendingClear)
        return;
    begin_rendering(target);
    end_rendering();
}

void VulkanRenderer::State::clear_targets() {
    for (auto& [name, framebuffer] : framebuffers) {
        if (framebuffer.transient)
            continue;
        for (unsigned i = 0; i < (framebuffer.doubleBuffered ? 2u : 1u); ++i) {
            auto& target = framebuffer.targets[i];
            // A clear copied into persistent history may still be unconsumed.
            if (framebuffer.clear || target.color->use.layout == VK_IMAGE_LAYOUT_UNDEFINED)
                target.pendingClear = true;
        }
    }
}

void VulkanRenderer::State::begin_rendering(Target& target,
                                            std::optional<std::reference_wrapper<Target>> emission,
                                            bool overwrite) {
    // Uploads, layout transitions and effect changes already end rendering.
    // Keep consecutive draws on the same attachments in rasterization order
    // without another store, MSAA resolve, barrier and reload per batch.
    auto emissionView = emission ? emission->get().color->view : VK_NULL_HANDLE;
    if (renderingColor == target.color->view && renderingEmission == emissionView)
        return;
    auto attachment = [&](Target& image) {
        bool clear = image.pendingClear || image.stale ||
                     image.color->use.layout == VK_IMAGE_LAYOUT_UNDEFINED;
        image.pendingClear = image.stale = false;
        barrier(*image.color, overwrite || clear ? COLOR_WRITE : COLOR_LOAD_STORE);
        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = image.color->view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = overwrite ? VK_ATTACHMENT_LOAD_OP_DONT_CARE
                       : clear   ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                 : VK_ATTACHMENT_LOAD_OP_LOAD;
        color.clearValue.color.float32[3] = 1;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (image.color != image.resolve) {
            barrier(*image.resolve, COLOR_WRITE);
            color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            color.resolveImageView = image.resolve->view;
            color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        active->get().imagePins.push_back(image.color);
        active->get().imagePins.push_back(image.resolve);
        return color;
    };
    std::array<VkRenderingAttachmentInfo, 2> colors{attachment(target)};
    if (emission)
        colors[1] = attachment(emission->get());
    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea.extent = {target.color->size[0], target.color->size[1]};
    info.layerCount = 1;
    info.colorAttachmentCount = emission ? 2 : 1;
    info.pColorAttachments = colors.data();
    vkCmdBeginRendering(active->get().command, &info);
    renderingColor = target.color->view;
    renderingEmission = emissionView;
}

Result<VkPipeline> VulkanRenderer::State::pipeline(Effect& effect, PipelineKey key) {
    if (auto found = effect.pipelines.find(key); found != effect.pipelines.end())
        return found->second;
    std::array<VkPipelineShaderStageCreateInfo, 2> shaders{};
    shaders[0].sType = shaders[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaders[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    if (key.worldEmission) {
        auto const& writer = *effect.emissionWriter;
        shaders[0].module = key.instanced ? writer.spriteVertex : writer.vertex;
    } else {
        shaders[0].module = key.instanced ? effect.spriteVertex : effect.vertex;
    }
    shaders[0].pName = "main";
    shaders[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    shaders[1].module = key.worldEmission ? effect.emissionWriter->fragment : effect.fragment;
    shaders[1].pName = "main";
    VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    std::array<VkVertexInputAttributeDescription, 4> attributes{
        {{0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, position)},
         {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
         {2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Vertex, color)},
         {3, 0, VK_FORMAT_R32_SINT, offsetof(Vertex, flags)}}};
    if (key.instanced) {
        binding = {0, sizeof(Sprite), VK_VERTEX_INPUT_RATE_INSTANCE};
        attributes[0] = {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Sprite, a)};
        attributes[1] = {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Sprite, uvA)};
        attributes[2].offset = offsetof(Sprite, color);
        attributes[3].offset = offsetof(Sprite, flags);
    }
    VkPipelineVertexInputStateCreateInfo vertex{};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex.vertexBindingDescriptionCount = 1;
    vertex.pVertexBindingDescriptions = &binding;
    vertex.vertexAttributeDescriptionCount = attributes.size();
    vertex.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology =
        key.instanced ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = key.samples;
    multisample.sampleShadingEnable = key.samples != VK_SAMPLE_COUNT_1_BIT;
    multisample.minSampleShading = 1;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.blendEnable = key.blend;
    attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor =
        VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    attachment.colorBlendOp = attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                VK_COLOR_COMPONENT_B_BIT |
                                (key.alpha ? VK_COLOR_COMPONENT_A_BIT : 0);
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    // Identical blend state for both attachments; independentBlend is not required.
    std::array attachments{attachment, attachment};
    blend.attachmentCount = key.worldEmission ? 2 : 1;
    blend.pAttachments = attachments.data();
    std::array<VkDynamicState, 2> states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = states.size();
    dynamic.pDynamicStates = states.data();
    VkPipelineCreationFeedback feedback{};
    VkPipelineCreationFeedbackCreateInfo report{};
    report.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO;
    report.pPipelineCreationFeedback = &feedback;
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.pNext = &report;
    std::array formats{key.format, key.format};
    rendering.colorAttachmentCount = blend.attachmentCount;
    rendering.pColorAttachmentFormats = formats.data();
    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &rendering;
    info.stageCount = shaders.size();
    info.pStages = shaders.data();
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = effect.layout;
    VkPipeline handle;
    VK_REQUIRE(vkCreateGraphicsPipelines(device->logical, device->pipelineCache, 1, &info, nullptr,
                                         &handle));
    ++device->pipelinesCreated;
    if (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) {
        ++device->pipelineFeedbackCount;
        if (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)
            ++device->pipelineCacheHits;
    }
    effect.pipelines.emplace(key, handle);
    return handle;
}

VulkanRenderer::State::WorldUniforms
VulkanRenderer::State::bind_world_inputs(Effect::WorldInputs const& inputs,
                                         std::shared_ptr<GpuImage> const& whiteImage) {
    WorldUniforms data{worldFrame.sun, worldFrame.sky, worldFrame.view, {}, {}, {}, {}};
    if (!inputs.light && !inputs.liquid && !inputs.occlusion && !inputs.shadow)
        return data;
    auto source = [&](String const& name, bool valid) -> Effect const* {
        if (!valid)
            return nullptr;
        auto it = effects.find(name);
        return it == effects.end() ? nullptr : it->second.get();
    };
    // Read the primary pass's live bindings, not just this frame's uploads:
    // unchanged lightmaps and shadow cache generations can span many frames.
    auto world = source("world", worldFrame.sky.w() > 0);
    auto water = source("water", worldFrame.water);
    auto parameter = []<typename T>(Effect const* pass, String const& name, T fallback) {
        if (pass) {
            auto it = pass->parameters.find(name);
            if (it != pass->parameters.end() && it->second.value)
                if (auto p = std::get_if<T>(&*it->second.value))
                    return *p;
        }
        return fallback;
    };
    auto bind = [&](Effect const* pass, String const& name) {
        if (pass) {
            auto it = pass->textures.find(name);
            if (it != pass->textures.end() && it->second.image()) {
                sampledImages.push_back(it->second.image());
                return true;
            }
        }
        sampledImages.push_back(whiteImage);
        return false;
    };
    auto geometry = [&](Effect const* pass, String const& offset, String const& scale) {
        auto p = parameter(pass, offset, Vec2F{});
        auto s = parameter(pass, scale, Vec2F{});
        return Vec4F(p.x(), p.y(), s.x(), s.y());
    };
    if (inputs.light) {
        auto pass = parameter(world, "lightMapEnabled", false) ? world : nullptr;
        data.lightTransform = geometry(pass, "lightMapOffset", "lightMapScale");
        if (bind(pass, "lightMap") && data.lightTransform.z() > 0 && data.lightTransform.w() > 0)
            data.availability[0] = parameter(pass, "lightMapMultiplier", 1.0f);
    }
    if (inputs.liquid) {
        data.liquidTransform = geometry(water, "surfaceMapOffset", "surfaceMapScale");
        bool liquid = bind(water, "liquidMap");
        bool optics = bind(water, "liquidOptics");
        bool shape = bind(water, "occlusionMap");
        if (liquid && optics && shape && data.liquidTransform.z() > 0 &&
            data.liquidTransform.w() > 0)
            data.availability[1] = 1;
    }
    if (inputs.occlusion) {
        auto pass = worldSurface.foreground ? world : water;
        if (bind(parameter(pass, "spriteOcclusionEnabled", false) ? pass : nullptr,
                 "spriteOcclusionMap"))
            data.availability[2] = 1;
    }
    if (inputs.shadow) {
        bool ready = worldSurface.foreground && parameter(world, "terrainShadowEnabled", false);
        if (bind(ready ? world : nullptr, "shadowMap")) {
            auto scroll = parameter(world, "shadowScroll", Vec2F{});
            data.shadowScroll = Vec4F(scroll.x(), scroll.y(), 0, 0);
            data.availability[3] = 1;
        }
    }
    return data;
}

Result<void> VulkanRenderer::State::draw(std::shared_ptr<Geometry> const& geometry,
                                         Mat3F const& transform, bool retained,
                                         std::optional<RingSlice> generated) {
    if ((!generated && geometry->vertices.empty() && geometry->sprites.empty()) || !active)
        return {};
    auto effect = effects.at(transforming ? String("internalOutput")
                             : copying    ? String("internalCopy")
                                          : currentEffect);
    auto destination = target();
    if (!destination)
        return std::unexpected(std::move(destination.error()));
    auto& frame = active->get();
    frame.time_group(effect->timingGroup);
    if (effect->timingGroup == &GpuTimings::water)
        worldFrame.water = true;
    auto& target = destination->get();
    bool alpha = !target.resolve->opaque;
    bool writeEmission = effect->emissionWriter && effect->emissionWriter->enabled;
    if (writeEmission && !worldEmissionReady) {
        if (!worldEmission.color) {
            auto created =
                make_target(target.color->size, target.color->format, target.color->samples,
                            TextureAddressing::Clamp, TextureFiltering::Nearest);
            if (!created)
                return std::unexpected(std::move(created.error()));
            worldEmission = std::move(*created);
        }
        worldEmission.pendingClear = true;
        worldEmissionReady = true;
    }
    bool instanced = generated || (!geometry->sprites.empty() && effect->spriteVertex);
    if (!instanced)
        geometry->expand();
    else if (transform == Mat3F::identity())
        geometry->group_sprites();
    bool overwrite = !scissor && (copying || (effect->fullOverwrite && !writeEmission &&
                                              !generated && transform == Mat3F::identity() &&
                                              geometry->fullscreen_quad(size, target.color->size)));
    auto selectedPipeline = pipeline(*effect, {target.color->format, target.color->samples, alpha,
                                               !copying && !overwrite, writeEmission, instanced});
    if (!selectedPipeline)
        return std::unexpected(std::move(selectedPipeline.error()));
    RingSlice vertices;
    auto packed = instanced ? std::as_bytes(std::span(geometry->sprites))
                            : std::as_bytes(std::span(geometry->vertices));
    auto bytes = packed.size();
    if (generated) {
        vertices = std::move(*generated);
    } else if (retained) {
        if (!geometry->buffer || geometry->buffer->size < bytes) {
            auto buffer = make_buffer(device, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            if (!buffer)
                return std::unexpected(std::move(buffer.error()));
            geometry->buffer = std::move(*buffer);
        }
        if (geometry->dirty) {
            std::memcpy(geometry->buffer->mapped, geometry->vertices.data(), bytes);
            geometry->dirty = false;
        }
        vertices.buffer = geometry->buffer;
        frame.geometryPins.push_back(geometry);
    } else {
        auto slice = frame.allocate(bytes, 16);
        if (!slice)
            return std::unexpected(std::move(slice.error()));
        vertices = std::move(*slice);
        std::memcpy(static_cast<std::uint8_t*>(vertices.buffer->mapped) + vertices.offset,
                    packed.data(), bytes);
    }
    frame.texturePins.insert(frame.texturePins.end(), geometry->pins.begin(), geometry->pins.end());
    frame.effectPins.push_back(effect);
    auto whiteImage = as_ref<VkTexture>(*white)->get().image;
    bool readEmission = effect->emissionReader && worldEmissionReady;
    bool readSurface = effect->surfaceInput && worldSurface.foreground && worldSurface.offset &&
                       worldSurface.scale && worldSurface.scale->x() > 0 &&
                       worldSurface.scale->y() > 0;
    for (auto const& batch : geometry->batches) {
        auto& images = sampledImages;
        images.assign(4, whiteImage);
        if (effect->includeTextures)
            for (std::size_t i = 0; i < batch.textureCount; ++i)
                images[i] = batch.images[i];
        for (auto const& [name, texture] : effect->textures) {
            if (texture.shared && !texture.shared->image && texture.shared->initialSize != Vec2U{})
                RENDER_REQUIRE(initialize_texture(*texture.shared));
            auto const& image = texture.image();
            images.push_back(image ? image : whiteImage);
        }
        if (effect->surfaceInput)
            images[effect->surfaceInput->textureIndex] =
                readSurface ? worldSurface.foreground : whiteImage;
        if (effect->emissionReader)
            images.push_back(readEmission ? worldEmission.resolve : whiteImage);
        std::optional<WorldUniforms> environment;
        if (effect->worldInputs)
            environment = bind_world_inputs(*effect->worldInputs, whiteImage);
        bool whitePrepared = false;
        for (auto const& image : images) {
            if (image == target.color || image == target.resolve)
                return std::unexpected(
                    RendererException("Vulkan framebuffer feedback requires ping-pong images"));
            if (image == whiteImage && std::exchange(whitePrepared, true))
                continue;
            RENDER_REQUIRE(upload(image));
        }
        auto& storage = frame.uniformScratch;
        storage.assign(effect->uniformSize, 0);
        auto put = [&](std::size_t offset, auto const& value) {
            std::memcpy(storage.data() + offset, &value, sizeof(value));
        };
        put(0, Vec2F(target.color->size));
        for (unsigned column = 0; column < 3; ++column)
            for (unsigned row = 0; row < 3; ++row)
                put(16 + column * 16 + row * 4, transform[row][column]);
        for (unsigned i = 0; i < 4; ++i)
            put(64 + i * 16, Vec2F(images[i]->size));
        bool linearInputs = !copying && outputSettings.mode != RenderOutputMode::Legacy &&
                            (output.has_value() || outputSettings.mode == RenderOutputMode::Hdr10);
        put(effect->outputOffset, Vec4F(linearInputs ? 1.0f : 0.0f, readEmission ? 1.0f : 0.0f,
                                        frameSeconds, readSurface ? 1.0f : 0.0f));
        put(effect->outputOffset + 16, outputTransform);
        if (environment)
            put(effect->worldInputs->offset, *environment);
        for (auto const& [name, parameter] : effect->parameters) {
            if (!parameter.value)
                continue;
            std::visit(
                [&](auto const& value) {
                    using T = std::remove_cvref_t<decltype(value)>;
                    if constexpr (std::same_as<T, bool>)
                        put(parameter.offset, std::int32_t(value));
                    else
                        put(parameter.offset, value);
                },
                *parameter.value);
        }
        if (readSurface) {
            put(effect->surfaceInput->offsetUniform, *worldSurface.offset);
            put(effect->surfaceInput->scaleUniform, *worldSurface.scale);
        }
        std::size_t textureIndex = 4;
        for (auto const& [name, texture] : effect->textures) {
            if (texture.sizeOffset)
                put(texture.sizeOffset, Vec2F(images[textureIndex]->size));
            ++textureIndex;
        }
        imageInfos.clear();
        imageInfos.reserve(images.size());
        for (std::size_t i = 0; i < images.size(); ++i) {
            auto const& image = images[i];
            auto view = image->sampledView ? image->sampledView : image->view;
            if (linearInputs && i < 4 && image->format == VK_FORMAT_R8G8B8A8_UNORM) {
                if (!image->srgbView) {
                    VkImageViewCreateInfo info{};
                    info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                    info.image = image->handle;
                    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
                    info.format = VK_FORMAT_R8G8B8A8_SRGB;
                    info.components.a =
                        image->opaque ? VK_COMPONENT_SWIZZLE_ONE : VK_COMPONENT_SWIZZLE_IDENTITY;
                    info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                    VK_REQUIRE(
                        vkCreateImageView(device->logical, &info, nullptr, &image->srgbView));
                }
                view = image->srgbView;
            }
            imageInfos.push_back({copying ? whiteImage->sampler : image->sampler, view,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        }
        if (storage != frame.uniformBytes) {
            auto alignment = device->properties.limits.minUniformBufferOffsetAlignment;
            auto slice = frame.allocate(storage.size(), std::max<VkDeviceSize>(16, alignment));
            if (!slice)
                return std::unexpected(std::move(slice.error()));
            std::memcpy(static_cast<std::uint8_t*>(slice->buffer->mapped) + slice->offset,
                        storage.data(), storage.size());
            // Vulkan dynamic offsets are 32-bit. Keep any high bits in the
            // descriptor base so both parts preserve the ring's UBO alignment.
            frame.uniformOffset = static_cast<std::uint32_t>(slice->offset);
            frame.uniformInfo = {slice->buffer->handle, slice->offset - frame.uniformOffset,
                                 storage.size()};
            storage.swap(frame.uniformBytes);
        }
        auto descriptor = frame.descriptor(effect->descriptors, frame.uniformInfo, imageInfos);
        if (!descriptor)
            return std::unexpected(std::move(descriptor.error()));
        std::optional<std::reference_wrapper<Target>> emission;
        if (writeEmission)
            emission = std::ref(worldEmission);
        begin_rendering(target, emission, overwrite);
        auto& bound = frame.bindings;
        VkExtent2D extent{target.color->size[0], target.color->size[1]};
        if (!bound.pipeline || bound.viewport.width != extent.width ||
            bound.viewport.height != extent.height) {
            VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
            vkCmdSetViewport(frame.command, 0, 1, &viewport);
            bound.viewport = extent;
        }
        VkRect2D clip{{0, 0}, extent};
        if (scissor) {
            auto left = std::clamp(scissor->x_min(), 0, static_cast<int>(target.color->size[0]));
            auto bottom = std::clamp(scissor->y_min(), 0, static_cast<int>(target.color->size[1]));
            auto right =
                std::clamp(scissor->x_max(), left, static_cast<int>(target.color->size[0]));
            auto top =
                std::clamp(scissor->y_max(), bottom, static_cast<int>(target.color->size[1]));
            clip = {{left, bottom},
                    {static_cast<unsigned>(right - left), static_cast<unsigned>(top - bottom)}};
        }
        if (!bound.pipeline || bound.scissor.offset.x != clip.offset.x ||
            bound.scissor.offset.y != clip.offset.y ||
            bound.scissor.extent.width != clip.extent.width ||
            bound.scissor.extent.height != clip.extent.height) {
            vkCmdSetScissor(frame.command, 0, 1, &clip);
            bound.scissor = clip;
        }
        if (bound.pipeline != *selectedPipeline) {
            vkCmdBindPipeline(frame.command, VK_PIPELINE_BIND_POINT_GRAPHICS, *selectedPipeline);
            bound.pipeline = *selectedPipeline;
        }
        if (bound.layout != effect->layout || bound.set != *descriptor ||
            bound.dynamicOffset != frame.uniformOffset) {
            vkCmdBindDescriptorSets(frame.command, VK_PIPELINE_BIND_POINT_GRAPHICS, effect->layout,
                                    0, 1, &*descriptor, 1, &frame.uniformOffset);
            bound.layout = effect->layout;
            bound.set = *descriptor;
            bound.dynamicOffset = frame.uniformOffset;
        }
        if (&batch == &geometry->batches.front())
            vkCmdBindVertexBuffers(frame.command, 0, 1, &vertices.buffer->handle, &vertices.offset);
        if (instanced)
            vkCmdDraw(frame.command, 4, batch.count / 6, 0, batch.first / 6);
        else
            vkCmdDraw(frame.command, batch.count, 1, batch.first, 0);
    }
    sampledImages.clear();
    return {};
}

Result<void> VulkanRenderer::State::flush(Mat3F const& transform) {
    if (!primitives.empty())
        prepare_immediate();
    RENDER_REQUIRE(immediate.append(primitives));
    primitives.clear();
    auto result = draw(immediate.geometry, transform, false);
    immediate.geometry->vertices.clear();
    immediate.geometry->sprites.clear();
    immediate.geometry->batches.clear();
    immediate.geometry->pins.clear();
    return result;
}

Result<void> VulkanRenderer::State::blit(Target& source, Target& destination, bool flip) {
    if (!active || source.resolve == destination.resolve)
        return {};
    // An unclipped copy of a cleared buffer is black at any scale. Do not
    // propagate through color transforms or through the transient white fallback.
    if (source.pendingClear && !source.stale && !transforming && !scissor) {
        destination.pendingClear = true;
        destination.stale = false;
        return {};
    }
    materialize_clear(source);
    // Render a copy, rather than transfer into an MSAA image (which Vulkan
    // forbids). This also handles HDR conversion, scaling and MSAA resolves.
    auto const& geometry = copyGeometry;
    auto const& input =
        source.resolve && !source.stale ? source.resolve : as_ref<VkTexture>(*white)->get().image;
    Vec2F size(destination.color->size), uv(input->size);
    Vec4B color(255, 255, 255, 255);
    Vertex a{{0, 0}, {0, 0}, color, 0}, b{{size[0], 0}, {uv[0], 0}, color, 0};
    Vertex c{size, uv, color, 0}, d{{0, size[1]}, {0, uv[1]}, color, 0};
    if (flip) {
        a.uv[1] = b.uv[1] = uv[1];
        c.uv[1] = d.uv[1] = 0;
    }
    geometry->vertices = {a, b, c, a, c, d};
    Batch batch;
    batch.images[0] = input;
    batch.textureCount = 1;
    batch.count = 6;
    geometry->batches.push_back(std::move(batch));
    struct Restore {
        State& state;
        ~Restore() {
            state.end_rendering();
            state.copyTarget.reset();
            state.copyGeometry->batches.clear();
            state.copying = false;
        }
    } restore{*this};
    copyTarget = std::ref(destination);
    copying = true;
    return draw(geometry, Mat3F::identity(), false);
}

Result<void> VulkanRenderer::State::transform(Target& source, Target& destination,
                                              Vec4F const& parameters, bool flip) {
    struct Restore {
        State& state;
        std::optional<RectI> scissor;
        ~Restore() {
            state.transforming = false;
            state.outputTransform = Vec4F(0, 0, 0, 0);
            state.scissor = scissor;
        }
    } restore{*this, std::exchange(scissor, {})};
    transforming = true;
    outputTransform = parameters;
    return blit(source, destination, flip);
}

Result<void> VulkanRenderer::State::choose_effect(String const& name) {
    auto effect = effects.at(name);
    std::optional<std::reference_wrapper<Framebuffer>> destination;
    if (effect->output) {
        auto found = framebuffers.find(*effect->output);
        if (found == framebuffers.end())
            return std::unexpected(
                RendererException::format("Vulkan framebuffer '{}' does not exist",
                                          *effect->output));
        destination = std::ref(found->second);
    }
    for (auto const& [texture, framebuffer] : effect->inputs)
        if (!framebuffers.contains(framebuffer))
            return std::unexpected(
                RendererException::format("Vulkan input framebuffer '{}' does not exist",
                                          framebuffer));
    if (effect->blit && !framebuffers.contains(*effect->blit))
        return std::unexpected(
            RendererException::format("Vulkan blit framebuffer '{}' does not exist",
                                      *effect->blit));
    RENDER_REQUIRE(flush());
    end_rendering();
    // Attribution begins at the first real draw, not a selection that can
    // turn out to be empty. Charge inter-pass setup and copies to other.
    if (active)
        active->get().time_group(&GpuTimings::other);
    if (destination && effect->pingPong) {
        auto& framebuffer = destination->get();
        if (!framebuffer.doubleBuffered && !framebuffer.transient) {
            RENDER_REQUIRE(allocate_target(framebuffer, 1 - framebuffer.current));
            framebuffer.doubleBuffered = true;
            framebuffer.targets[1 - framebuffer.current].pendingClear = true;
        }
        framebuffer.current = 1 - framebuffer.current;
    }
    for (auto const& [texture, framebufferName] : effect->inputs) {
        auto& framebuffer = framebuffers.at(framebufferName);
        auto inputIndex = effect->pingPong && effect->output && framebufferName == *effect->output
                              ? 1 - framebuffer.current
                              : framebuffer.current;
        auto& input = framebuffer.targets[inputIndex];
        if (active)
            materialize_clear(input);
        effect->textures.at(texture).local.image = input.stale ? nullptr : input.resolve;
    }
    currentEffect = name;
    output = effect->output;
    if (auto found = effect->parameters.find("vertexRounding");
        found != effect->parameters.end() && !found->second.scriptable)
        found->second.value = RenderEffectParameter(samples > 0);
    if (effect->blit && active) {
        auto& framebuffer = framebuffers.at(*effect->blit);
        auto inputIndex = effect->pingPong && effect->output && *effect->blit == *effect->output
                              ? 1 - framebuffer.current
                              : framebuffer.current;
        auto destinationTarget = target();
        if (!destinationTarget)
            return std::unexpected(std::move(destinationTarget.error()));
        if (outputSettings.mode != RenderOutputMode::Legacy && name == "interface" &&
            *effect->blit == "main" && !effect->output) {
            bool sdr = outputSettings.mode == RenderOutputMode::Sdr;
            RENDER_REQUIRE(
                transform(framebuffer.targets[inputIndex], destinationTarget->get(),
                          Vec4F(std::exp2(outputSettings.exposure), sdr ? 1.0f : 0.0f,
                                sdr ? 1.0f
                                    : outputSettings.peakNits / outputSettings.paperWhiteNits,
                                1)));
        } else {
            RENDER_REQUIRE(blit(framebuffer.targets[inputIndex], destinationTarget->get()));
        }
    }
    return {};
}

VulkanRenderer::VulkanRenderer(std::unique_ptr<State> state) : state_(std::move(state)) {}
VulkanRenderer::~VulkanRenderer() = default;

Result<std::shared_ptr<VulkanRenderer>> VulkanRenderer::create(Logger& logger, SDL_Window& window,
                                                               bool vsync) {
    auto state = std::make_unique<State>(logger, window, vsync);
    if (auto initialized = state->initialize(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    return std::shared_ptr<VulkanRenderer>(new VulkanRenderer(std::move(state)));
}
Vec2U VulkanRenderer::screen_size() const {
    return state_->size;
}
std::uint64_t VulkanRenderer::surface_effect_revision() const {
    return state_->surfaceRevision;
}
bool VulkanRenderer::gpu_timing_supported() const {
    return state_->device->timestampMask != 0;
}
void VulkanRenderer::set_gpu_timing_enabled(bool enabled) {
    enabled = enabled && gpu_timing_supported();
    if (state_->gpuTimingEnabled == enabled)
        return;
    state_->gpuTimingEnabled = enabled;
    if (!enabled) {
        state_->gpuTimings.reset();
        for (auto& frame : state_->frames)
            frame->timestampCount = 0;
    }
}
std::optional<GpuTimings> const& VulkanRenderer::gpu_timings() const {
    auto& state = *state_;
    if (state.gpuTimingEnabled) {
        std::uint64_t completed = 0;
        if (state.device->timeline &&
            vkGetSemaphoreCounterValue(state.device->logical, state.device->timeline, &completed) !=
                VK_SUCCESS)
            return state.gpuTimings;
        // Oldest first, so a newly completed frame cannot be overwritten by
        // an older one on slot reuse. A busy slot is collected during reset.
        for (std::size_t i = 0; i < state.frames.size(); ++i) {
            auto& frame = *state.frames[(state.frameIndex + i) % state.frames.size()];
            if (!frame.submission || !frame.timestampCount)
                continue;
            if (state.device->timeline
                    ? completed < frame.submission
                    : vkGetFenceStatus(state.device->logical, frame.fence) != VK_SUCCESS)
                break;
            frame.collect_timings(state.gpuTimings);
        }
    }
    return state.gpuTimings;
}
Result<void> VulkanRenderer::initialize_gui() {
    return state_->initialize_gui();
}
void VulkanRenderer::new_gui_frame() {
    if (state_->gui)
        ImGui_ImplVulkan_NewFrame();
}
bool VulkanRenderer::surface_rebuild_pending() const {
    // Acquire can flag the *next* Begin for recreation. A skipped frame
    // invalidates history at finish_frame, before its ticket is retired.
    return state_->dirtySwapchain;
}
void VulkanRenderer::shutdown_gui() {
    if (!state_->gui)
        return;
    vkDeviceWaitIdle(state_->device->logical);
    ImGui_ImplVulkan_Shutdown();
    state_->gui = false;
}
Result<void> VulkanRenderer::set_v_sync_enabled(bool enabled) {
    if (state_->vsync == enabled)
        return {};
    if (!enabled) {
        std::uint32_t count = 0;
        VK_REQUIRE(vkGetPhysicalDeviceSurfacePresentModesKHR(state_->device->physical,
                                                             state_->device->surface, &count,
                                                             nullptr));
        std::vector<VkPresentModeKHR> modes(count);
        VK_REQUIRE(vkGetPhysicalDeviceSurfacePresentModesKHR(state_->device->physical,
                                                             state_->device->surface, &count,
                                                             modes.data()));
        if (std::ranges::find(modes, VK_PRESENT_MODE_IMMEDIATE_KHR) == modes.end() &&
            std::ranges::find(modes, VK_PRESENT_MODE_MAILBOX_KHR) == modes.end())
            return std::unexpected(RendererException(
                "Vulkan surface cannot disable VSync: no immediate or mailbox presentation mode"));
    }
    state_->vsync = enabled;
    state_->dirtySwapchain = true;
    return {};
}
Result<void> VulkanRenderer::set_resource_budget(ResourceBudget const& budget,
                                                 std::shared_ptr<ResourceLedger> ledger) {
    if (!ledger || !budget.retirePerFrame)
        return std::unexpected(RendererException("Invalid Vulkan resource budget or ledger"));
    auto& device = *state_->device;
    if (device.ledger != ledger) {
        auto residency = device.residency();
        if (device.ledger)
            device.ledger->remove(residency);
        device.ledger = std::move(ledger);
        device.ledger->add(residency);
    }
    device.budget = budget;
    return {};
}
Result<void> VulkanRenderer::load_config(Json const& config) {
    auto retain = config.get<bool>("retainScriptableValues", false);
    if (!retain)
        return std::unexpected(std::move(retain.error()));

    // Validate the complete generation before replacing targets or live bindings.
    JSON_REQUIRE(definitions, config.get<JsonObject>("textures", {}));
    if (!definitions->contains("lightMap"))
        (*definitions)["lightMap"] = JsonObject{{"textureFiltering", "linear"}};
    auto registry = std::make_shared<TextureRegistry>();
    registry->dimensionLimit = state_->device->properties.limits.maxImageDimension2D;
    decltype(state_->sharedTextures) textures;
    for (auto const& [name, value] : *definitions) {
        constexpr std::string_view PRIVATE_MAPS[] = {"materialBackground", "materialForeground",
                                                     "materialResponse",   "liquidMap",
                                                     "liquidOptics",       "occlusionMap",
                                                     "waterEmitters"};
        if (name.empty() ||
            std::ranges::any_of(name.utf8(), [](unsigned char c) { return c <= 32 || c == 127; }) ||
            std::ranges::contains(PRIVATE_MAPS, name.utf8()))
            return std::unexpected(
                RendererException::format("Invalid shared texture name '{}'", name));

        JSON_REQUIRE(scriptable, value.get<bool>("scriptable", false));
        if (name == "lightMap" && *scriptable)
            return std::unexpected(RendererException("The world lightMap is engine-owned"));
        registry->scriptable.emplace(name, *scriptable);
        SharedTexture texture;
        RENDER_REQUIRE(read_sampler(texture, value));
        JSON_REQUIRE(size, value.opt<JsonArray>("initialSize"));
        if (*size) {
            auto const& dimensions = **size;
            if (dimensions.size() != 2)
                return std::unexpected(
                    RendererException::format("Invalid initialSize for '{}'", name));
            for (unsigned axis = 0; axis < 2; ++axis) {
                auto n = dimensions[axis].exact_int();
                if (!n || *n < 0 || *n > registry->dimensionLimit)
                    return std::unexpected(
                        RendererException::format("Invalid initialSize for '{}'", name));
                texture.initialSize[axis] = static_cast<unsigned>(*n);
            }
            if (!texture.initialSize.x() != !texture.initialSize.y())
                return std::unexpected(
                    RendererException::format("Invalid initialSize for '{}'", name));
        }
        if (*retain) {
            auto old = state_->sharedTextures.find(name);
            if (old != state_->sharedTextures.end() &&
                old->second->addressing == texture.addressing &&
                old->second->filtering == texture.filtering &&
                old->second->initialSize == texture.initialSize &&
                shared_texture_scriptable(name) == *scriptable) {
                textures.emplace(name, old->second);
                continue;
            }
        }
        textures.emplace(name, std::make_shared<SharedTexture>(std::move(texture)));
    }
    RENDER_REQUIRE(state_->flush());
    RENDER_REQUIRE(state_->rebuild_targets(config));
    state_->sharedTextures = std::move(textures);
    textureRegistry = std::move(registry);
    state_->retainedValues.clear();
    if (*retain) {
        // Keep values, never descriptor bindings or references to old targets.
        for (auto const& [name, effect] : state_->effects) {
            for (auto const& [key, param] : effect->parameters) {
                if (param.scriptable && param.value)
                    state_->retainedValues[name].emplace(key, *param.value);
            }
        }
    }
    // Unlike a resize, an asset reload replaces the entire set of effects.
    surfaceCulling = {};
    std::erase_if(state_->effects, [](auto const& entry) {
        return entry.first != "internal" && entry.first != "internalCopy" &&
               entry.first != "internalOutput";
    });
    return {};
}
Result<void> VulkanRenderer::load_effect_config(String const& name, Json const& config,
                                                StringMap<String> const& shaders) {
    RENDER_REQUIRE(state_->load_effect(name, config, shaders));
    ++state_->surfaceRevision;
    // Inspect expanded stages: mods can replace one shader or its shared
    // receiver library without touching the effect config.
    auto const& vertex = shaders.find_ref("vertex")->get().utf8();
    auto const& fragment = shaders.find_ref("fragment")->get().utf8();
    constexpr std::string_view RECEIVER = "// @asterbound:surface-receiver-culling-v1";
    if (name == "world" || name == "worldReflection" || name == "water") {
        constexpr std::string_view STAGE = "// @asterbound:surface-pass-culling-v1";
        bool const opted =
            vertex.contains(STAGE) && fragment.contains(STAGE) && fragment.contains(RECEIVER) &&
            (name == "water" || fragment.contains("// @asterbound:optional-optics-v1"));
        if (name == "world")
            surfaceCulling.world = opted;
        else if (name == "worldReflection")
            surfaceCulling.reflection = opted;
        else
            surfaceCulling.water = opted;
    }

    auto& effect = *state_->effects.at(name);
    bool const scroll = fragment.contains("#define STAR_SCROLL_SHADOW") &&
                        fragment.contains("// @asterbound:shadow-scroll-reader-v1");
    effect.readsScrollingShadows =
        scroll && effect.parameters.contains("shadowScroll") &&
        (name == "world" || name == "worldReflection" || name == "water");
    bool const mask = name == "waterSpriteMask";
    bool const shadow = name == "terrainShadow";
    if (mask || shadow || name == "terrainBounce") {
        constexpr std::string_view CACHE = "// @asterbound:terrain-cache-v1";
        bool const expectedInputs = shadow
                                        ? effect.inputs.size() == 1 &&
                                              effect.inputs.front().first == "spriteOcclusionMap" &&
                                              effect.inputs.front().second == "waterSpriteOcclusion"
                                        : effect.inputs.empty();
        // The compact replacement for materialForeground is shadow-only.
        // A mod can override the fragment, its include or the config independently.
        bool const grid = !shadow || (fragment.contains("// @asterbound:shadow-grid-v1") &&
                                      fragment.contains("// @asterbound:shadow-grid-receiver-v2") &&
                                      fragment.contains("// @asterbound:shadow-scroll-writer-v1") &&
                                      effect.parameters.contains("shadowScroll") &&
                                      effect.parameters.contains("shadowGridEnabled"));
        effect.cacheableOutput =
            grid && vertex.contains(CACHE) && fragment.contains(CACHE) &&
            (mask || fragment.contains(RECEIVER)) && expectedInputs && !effect.blit &&
            !effect.emissionReader && effect.includeTextures == mask &&
            std::ranges::none_of(effect.parameters,
                                 [](auto const& item) { return item.second.scriptable; });
    }

    // A postprocess effect may also write a core target. Retain it only if
    // there is a single writer and no ping-pong, clears or extra inputs.
    auto cacheable = [&](String const& target, String const& writer, bool sprite) {
        auto found = state_->framebuffers.find(target);
        if (found == state_->framebuffers.end())
            return false;
        auto const& buffer = found->second;
        if (buffer.transient || buffer.clear != sprite || buffer.doubleBuffered)
            return false;
        if (sprite && (!buffer.windowSized || buffer.filtering != TextureFiltering::Nearest))
            return false;
        bool opted = false;
        for (auto const& [key, candidate] : state_->effects) {
            // A custom reader expecting screen-ordered texels rules out a
            // circular target, even if the writer itself is unmodified.
            if (target == "terrainShadow" && !candidate->readsScrollingShadows &&
                (candidate->blit == target ||
                 std::ranges::any_of(candidate->inputs,
                                     [&](auto const& input) { return input.second == target; })))
                return false;
            if (candidate->output != target)
                continue;
            if (key != writer)
                return false;
            opted = candidate->cacheableOutput;
        }
        return opted;
    };
    surfaceCulling.mask = cacheable("waterSpriteOcclusion", "waterSpriteMask", true);
    surfaceCulling.shadow = cacheable("terrainShadow", "terrainShadow", false);
    surfaceCulling.bounce = cacheable("terrainBounce", "terrainBounce", false);
    return {};
}
Result<void> VulkanRenderer::set_effect_parameter(String const& name,
                                                  RenderEffectParameter const& value) {
    auto effect = state_->effects.at(state_->currentEffect);
    if (state_->currentEffect == "world") {
        if (auto vector = std::get_if<Vec4F>(&value)) {
            if (name == "postSun")
                state_->worldFrame.sun = *vector;
            else if (name == "postSky")
                state_->worldFrame.sky = *vector;
            else if (name == "postView")
                state_->worldFrame.view = *vector;
        }
    }
    if (effect->emissionWriter && name == "worldEmissionEnabled") {
        if (!std::holds_alternative<bool>(value))
            return std::unexpected(RendererException("worldEmissionEnabled requires a bool"));
        auto& writer = *effect->emissionWriter;
        auto enabled = std::get<bool>(value);
        if (writer.enabled == enabled)
            return {};
        RENDER_REQUIRE(state_->flush());
        if (enabled && !writer.fragment) {
            auto fragment =
                compile_shader(state_->device, "world.emission.fragment", writer.fragmentSource,
                               writer.declarations, shaderc_fragment_shader);
            if (!fragment)
                return std::unexpected(std::move(fragment.error()));
            auto vertex =
                compile_shader(state_->device, "world.emission.vertex", writer.vertexSource,
                               writer.declarations, shaderc_vertex_shader);
            if (!vertex) {
                vkDestroyShaderModule(state_->device->logical, *fragment, nullptr);
                return std::unexpected(std::move(vertex.error()));
            }
            if (effect->spriteVertex) {
                auto instance = compile_shader(state_->device, "world.emission.sprite.vertex",
                                               writer.vertexSource,
                                               writer.declarations + std::string(SPRITE_INPUT),
                                               shaderc_vertex_shader);
                if (!instance) {
                    vkDestroyShaderModule(state_->device->logical, *vertex, nullptr);
                    vkDestroyShaderModule(state_->device->logical, *fragment, nullptr);
                    return std::unexpected(std::move(instance.error()));
                }
                writer.spriteVertex = *instance;
            }
            writer.fragment = *fragment;
            writer.vertex = *vertex;
            writer.fragmentSource = {};
            writer.vertexSource = {};
            writer.declarations = std::string();
        }
        writer.enabled = enabled;
        if (!enabled) {
            state_->worldEmission = {};
            state_->worldEmissionReady = false;
        }
        return {};
    }
    auto found = effect->parameters.find(name);
    if (found == effect->parameters.end() || found->second.scriptable)
        return {};
    if (found->second.type != value.index())
        return std::unexpected(
            RendererException::
                format("VulkanRenderer::setEffectParameter '{}' parameter type mismatch", name));
    // The world painter submits geometry every frame, even when its values
    // compare equal. Never infer freshness from the persistent uniform cache.
    if (state_->currentEffect == "world") {
        if (name == "surfaceMapOffset" && std::holds_alternative<Vec2F>(value))
            state_->worldSurface.offset = std::get<Vec2F>(value);
        else if (name == "surfaceMapScale" && std::holds_alternative<Vec2F>(value))
            state_->worldSurface.scale = std::get<Vec2F>(value);
        else if (name == "enhancedLightingEnabled" && std::holds_alternative<bool>(value) &&
                 !std::get<bool>(value))
            state_->worldSurface = {};
    }
    if (found->second.value && *found->second.value == value)
        return {};
    RENDER_REQUIRE(state_->flush());
    found->second.value = value;
    return {};
}
Result<void> VulkanRenderer::set_effect_scriptable_parameter(String const& effectName,
                                                             String const& name,
                                                             RenderEffectParameter const& value) {
    auto effect = state_->effects.find(effectName);
    if (effect == state_->effects.end())
        return {};
    auto found = effect->second->parameters.find(name);
    if (found == effect->second->parameters.end() || !found->second.scriptable)
        return {};
    RenderEffectParameter converted = value;
    if (found->second.type == 1 && std::holds_alternative<float>(value)) {
        auto number = std::get<float>(value);
        // The noinline integer-classification helper preserves this check under
        // fast-math. Use double bounds so INT_MAX does not round up to 2^31.
        if (!is_finite(number) || double(number) < double(std::numeric_limits<int>::min()) ||
            double(number) > double(std::numeric_limits<int>::max()))
            return std::unexpected(
                RendererException::
                    format("Vulkan scriptable integer '{}' is not a finite int32 value", name));
        converted = static_cast<int>(number);
    }
    if (found->second.type != converted.index())
        return std::unexpected(
            RendererException::
                format("VulkanRenderer::setEffectScriptableParameter '{}' parameter type mismatch",
                       name));
    // Preserve ordering even when the selected effect is changed via Lua between
    // buffered immediate commands. Wrong types above never mutate/flush state.
    RENDER_REQUIRE(state_->flush());
    found->second.value = converted;
    return {};
}
std::optional<RenderEffectParameter>
VulkanRenderer::get_effect_scriptable_parameter(String const& effectName, String const& name) {
    auto effect = state_->effects.find(effectName);
    if (effect == state_->effects.end())
        return {};
    auto found = effect->second->parameters.find(name);
    if (found == effect->second->parameters.end() || !found->second.scriptable)
        return {};
    return found->second.value;
}
Result<void> VulkanRenderer::State::set_pixels(TextureStorage& texture, ImageView const& pixels,
                                               bool lightMap) {
    RENDER_REQUIRE(flush());
    Vec2U dimensions = pixels.empty() ? Vec2U(1, 1) : pixels.size;
    auto format = pixels.format == PixelFormat::RGB_F || pixels.format == PixelFormat::RGBA_F
                      ? VK_FORMAT_R32G32B32A32_SFLOAT
                      : VK_FORMAT_R8G8B8A8_UNORM;
    auto matches = [&](std::shared_ptr<GpuImage> const& image) {
        return image && image->size == dimensions && image->format == format &&
               image->samples == VK_SAMPLE_COUNT_1_BIT && !image->opaque;
    };
    lightMap = lightMap && pixels.format == PixelFormat::RGB_F && !pixels.empty();
    if (lightMap) {
        auto bytes = Image::size_bytes(dimensions, pixels.format);
        if (!bytes || pixels.data.size() != *bytes)
            return std::unexpected(RendererException("Invalid Vulkan texture image byte count"));
        // An exact repeat can keep even a pinned binding: no write or layout change.
        if (matches(texture.image) && texture.image->lightMap &&
            (!active || texture.image.use_count() != 1) &&
            std::memcmp(texture.image->lightMap.get(), pixels.data.data(), *bytes) == 0)
            return {};
    }
    std::erase_if(texture.reusable, [&](auto const& image) { return !matches(image); });
    std::shared_ptr<GpuImage> selected;
    if (matches(texture.image) && texture.image.use_count() == 1)
        selected = texture.image;
    if (!selected) {
        auto available = std::find_if(texture.reusable.begin(), texture.reusable.end(),
                                      [](auto const& image) { return image.use_count() == 1; });
        if (available != texture.reusable.end()) {
            selected = std::move(*available);
            texture.reusable.erase(available);
        }
    }
    if (!selected) {
        auto image = make_image(device, dimensions, format, VK_SAMPLE_COUNT_1_BIT,
                                texture.addressing, texture.filtering);
        if (!image)
            return std::unexpected(std::move(image.error()));
        device->charge(**image, (*image)->payload_bytes(), 0);
        selected = std::move(*image);
    }
    RENDER_REQUIRE(replace_pixels(selected, pixels, lightMap));
    if (device->budget.textureBytes && texture.image != selected && matches(texture.image) &&
        texture.reusable.size() < frames.size())
        texture.reusable.push_back(std::move(texture.image));
    texture.image = std::move(selected);
    return {};
}

Result<void> VulkanRenderer::publish_texture(String const& name, ImageView const& pixels) {
    return state_->set_pixels(*state_->sharedTextures.at(name), pixels, name == "lightMap");
}

Result<void> VulkanRenderer::set_effect_texture(String const& name, ImageView const& pixels) {
    auto effect = state_->effects.at(state_->currentEffect);
    auto found = effect->textures.find(name);
    if (found == effect->textures.end())
        return {};
    auto& texture = found->second.storage();
    RENDER_REQUIRE(state_->set_pixels(texture, pixels, name == "lightMap"));
    if (name == "materialForeground" && state_->currentEffect == "world") {
        // TilePainter binds a 1x1 empty map in the absence of material data.
        auto enabled = effect->parameters.find("enhancedLightingEnabled");
        bool valid = pixels.format == PixelFormat::RGBA_F && texture.image->size != Vec2U(1, 1) &&
                     (enabled == effect->parameters.end() ||
                      enabled->second.value == RenderEffectParameter(true));
        state_->worldSurface.foreground = valid ? texture.image : nullptr;
    }
    return {};
}
Result<bool> VulkanRenderer::switch_effect_config(String const& name) {
    RENDER_REQUIRE(state_->flush());
    auto effect = state_->effects.find(name);
    if (effect == state_->effects.end())
        return false;
    if (state_->currentEffect != name || effect->second->pingPong)
        RENDER_REQUIRE(state_->choose_effect(name));
    return true;
}
Result<void> VulkanRenderer::set_scissor_rect(std::optional<RectI> const& rect) {
    if (rect != state_->scissor) {
        RENDER_REQUIRE(state_->flush());
        state_->scissor = rect;
    }
    return {};
}
std::optional<RectI> VulkanRenderer::scissor_rect() const {
    return state_->scissor;
}
Result<TexturePtr> VulkanRenderer::create_texture(Image const& pixels, TextureAddressing addressing,
                                                  TextureFiltering filtering) {
    auto image = image_from_pixels(state_->device, ImageView(pixels), addressing, filtering);
    if (!image)
        return std::unexpected(std::move(image.error()));
    state_->device->charge(**image, (*image)->payload_bytes(), 0);
    auto texture = make_ref<VkTexture>();
    texture->dimensions = pixels.size();
    texture->image = std::move(*image);
    return TexturePtr(std::move(texture));
}
void VulkanRenderer::set_size_limit_enabled(bool enabled) {
    state_->sizeLimit = enabled;
}
void VulkanRenderer::set_multi_texturing_enabled(bool enabled) {
    state_->multi = enabled;
    state_->immediate.multi = enabled;
}
Result<void> VulkanRenderer::set_multi_sampling(unsigned samples) {
    if (state_->samples == samples)
        return {};
    if (samples > 64 || (samples && (samples & (samples - 1))))
        return std::unexpected(
            RendererException("Vulkan multisampling must be zero or a power of two up to 64"));
    if (samples > 1 &&
        (!state_->device->sampleShading ||
         !(state_->device->properties.limits.framebufferColorSampleCounts & samples)))
        return std::unexpected(
            RendererException::
                format("Vulkan device does not support {} samples with per-sample shading",
                       samples));
    RENDER_REQUIRE(state_->flush());
    auto previous = std::exchange(state_->samples, samples);
    auto result = state_->rebuild_targets(state_->config);
    if (!result)
        state_->samples = previous;
    return result;
}
Result<void> VulkanRenderer::set_main_hdr(bool enabled) {
    if (state_->hdr == enabled)
        return {};
    RENDER_REQUIRE(state_->flush());
    auto previous = std::exchange(state_->hdr, enabled);
    auto result = state_->rebuild_targets(state_->config);
    if (!result)
        state_->hdr = previous;
    return result;
}
Result<void> VulkanRenderer::set_output_settings(RenderOutputSettings const& settings) {
    RENDER_REQUIRE(validate_render_output_settings(settings));
    auto& state = *state_;
    if (settings == state.outputSettings)
        return {};
    if (state.active || state.frameOpen)
        return std::unexpected(RendererException("Change Vulkan output settings between frames"));
    if (!state.size[0] || !state.size[1])
        return std::unexpected(
            RendererException("Restore the Vulkan window before changing display output settings"));
    auto previous = std::exchange(state.outputSettings, settings);
    if (previous.mode == settings.mode) {
        if (previous.peakNits != settings.peakNits)
            state.update_hdr_metadata();
        return {};
    }
    bool hadSwapchain = state.swapchain != VK_NULL_HANDLE;
    bool hadGui = state.gui;
    auto result = state.recreate_swapchain();
    if (!result) {
        state.outputSettings = previous;
        // A failure before retirement leaves the old output intact. Afterwards,
        // rollback needs a fresh swapchain, never another acquire of the retired one.
        bool allocationFailed = result.error().is<VulkanAllocationFailure>();
        bool unavailable = result.error().is<SurfaceFormatUnavailable>() || allocationFailed;
        if (hadSwapchain && (!state.swapchain || (unavailable && state.dirtySwapchain))) {
            auto restored = state.recreate_swapchain();
            if (restored && hadGui && !state.gui)
                restored = state.initialize_gui();
            if (!restored)
                return std::unexpected(
                    RendererException::format("Vulkan output change failed: {}; restoring the "
                                              "previous output also failed: {}",
                                              result.error().what(), restored.error().what()));
            return std::unexpected(OutputPreferenceRejected(result.error().what()));
        }
        if (unavailable && hadSwapchain) {
            if (allocationFailed)
                VK_REQUIRE(vkDeviceWaitIdle(state.device->logical));
            return std::unexpected(OutputPreferenceRejected(result.error().what()));
        }
    }
    return result;
}
Result<std::shared_ptr<TextureGroup>>
VulkanRenderer::create_texture_group(TextureGroupSize size, TextureFiltering filtering) {
    auto maximum = state_->device->properties.limits.maxImageDimension2D;
    if (size == TextureGroupSize::Large && (state_->sizeLimit || maximum < 4096))
        size = TextureGroupSize::Medium;
    auto cells = size == TextureGroupSize::Large    ? 256u
                 : size == TextureGroupSize::Medium ? 128u
                                                    : 64u;
    cells = std::min(cells, maximum / 16);
    // Smaller budgets can still pack small sprites. Below one cell, allocate
    // standalone images instead of rounding the page up past the budget.
    while (cells > 1 &&
           std::uint64_t(cells) * cells * 16 * 16 * 4 > state_->device->budget.atlasBytes)
        cells /= 2;
    if (!cells)
        return std::unexpected(
            RendererException("Vulkan device cannot allocate texture atlas cells"));
    auto group = std::make_shared<VkTextureGroup>();
    group->atlas = std::make_shared<Atlas>(state_->device, cells, filtering);
    return std::shared_ptr<TextureGroup>(std::move(group));
}
Result<std::shared_ptr<RenderBuffer>> VulkanRenderer::create_render_buffer() {
    auto buffer = std::make_shared<VkRenderBuffer>();
    buffer->device = state_->device;
    buffer->white = state_->white;
    buffer->multi = state_->multi;
    return std::shared_ptr<RenderBuffer>(std::move(buffer));
}
List<RenderPrimitive>& VulkanRenderer::immediate_primitives() {
    return state_->primitives;
}
void VulkanRenderer::render(RenderPrimitive primitive) {
    state_->primitives.push_back(std::move(primitive));
}
Result<void> VulkanRenderer::append_immediate(DetachedRenderGeometry const& geometry) {
    state_->prepare_immediate();
    RENDER_REQUIRE(state_->immediate.append(state_->primitives));
    state_->primitives.clear();
    return state_->immediate.append(geometry);
}
Result<void> VulkanRenderer::set_render_buffer(std::shared_ptr<RenderBuffer> const& input,
                                               DetachedRenderGeometry const& geometry) {
    if (!input)
        return std::unexpected(RendererException("Cannot set a null Vulkan render buffer"));
    auto buffer = as_ref<VkRenderBuffer>(*input);
    if (!buffer || buffer->get().device != state_->device)
        return std::unexpected(RendererException("Render buffer belongs to another renderer"));
    return buffer->get().replace(geometry);
}
Result<void> VulkanRenderer::render_buffer(std::shared_ptr<RenderBuffer> const& input,
                                           Mat3F const& transform) {
    if (!input)
        return std::unexpected(RendererException("Cannot draw a null Vulkan render buffer"));
    auto buffer = as_ref<VkRenderBuffer>(*input);
    if (!buffer || buffer->get().device != state_->device)
        return std::unexpected(RendererException("Render buffer belongs to another renderer"));
    RENDER_REQUIRE(state_->flush());
    return state_->draw(buffer->get().geometry, transform, true);
}
namespace {
struct EmberProjection {
    Vec2F center;
    float scale, ratio;
    std::uint32_t count;
};
constexpr std::string_view EMBER_SHADER = R"GLSL(#version 450
layout(local_size_x=64) in;
struct Pose { float x, y, size; uint color, lit; };
struct Sprite { vec2 a, c, uvA, uvC; uint color, flags; };
layout(std430, binding=0) readonly buffer Samples { Pose poses[]; };
layout(std430, binding=1) writeonly buffer Instances { Sprite sprites[]; };
layout(push_constant) uniform Projection { vec2 center; float scale, ratio; uint count; };
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= count) return;
    Pose p = poses[i];
    precise vec2 position = vec2(p.x, p.y) * scale + center;
    precise float radius = abs(p.size) * ratio * 0.5;
    // Preserve blend order even for overlapping transparent particles.
    sprites[i] = Sprite(position - radius, position + radius, vec2(0), vec2(0),
                        p.color, 24u | (p.lit << 2));
}
)GLSL";
static_assert(sizeof(EmberPose) == 20 && sizeof(Sprite) == 40 && sizeof(EmberProjection) == 20);
}  // namespace

Result<void> VulkanRenderer::State::prepare_embers() {
    if (emberPipeline)
        return {};
    if (emberLayout.descriptors) {
        device->destroy(emberLayout);
        emberLayout = {};
    }
    std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
    for (unsigned i = 0; i < bindings.size(); ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT,
                       nullptr};
    VkDescriptorSetLayoutCreateInfo descriptors{};
    descriptors.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptors.bindingCount = bindings.size();
    descriptors.pBindings = bindings.data();
    VK_REQUIRE(vkCreateDescriptorSetLayout(device->logical, &descriptors, nullptr,
                                           &emberLayout.descriptors));
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(EmberProjection)};
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &emberLayout.descriptors;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &range;
    VK_REQUIRE(vkCreatePipelineLayout(device->logical, &layout, nullptr, &emberLayout.layout));
    auto shader =
        compile_shader(device, "ember.compute", String(EMBER_SHADER), {}, shaderc_compute_shader);
    if (!shader)
        return std::unexpected(std::move(shader.error()));
    emberLayout.shaders[0] = *shader;
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = *shader;
    info.stage.pName = "main";
    info.layout = emberLayout.layout;
    VK_REQUIRE(vkCreateComputePipelines(device->logical, device->pipelineCache, 1, &info, nullptr,
                                        &emberPipeline));
    ++device->pipelinesCreated;
    emberGeometry = std::make_shared<Geometry>();
    emberGeometry->batches.emplace_back();
    return {};
}

Result<void> VulkanRenderer::render_embers(std::span<EmberPose const> poses, Vec2F center,
                                           float scale, float pixelRatio) {
    auto& state = *state_;
    auto const& limits = state.device->properties.limits;
    if (poses.size() < 512 || !state.active || !state.device->computeQueue ||
        !state.effects.at(state.currentEffect)->spriteVertex ||
        poses.size() > limits.maxStorageBufferRange / sizeof(Sprite) ||
        poses.size() > std::size_t(limits.maxComputeWorkGroupCount[0]) * 64)
        return Renderer::render_embers(poses, center, scale, pixelRatio);
    RENDER_REQUIRE(state.flush());
    RENDER_REQUIRE(state.prepare_embers());
    state.end_rendering();
    auto& frame = state.active->get();
    auto const alignment = std::max<VkDeviceSize>(16, limits.minStorageBufferOffsetAlignment);
    auto input = frame.allocate(poses.size_bytes(), alignment);
    if (!input)
        return std::unexpected(std::move(input.error()));
    auto bytes = poses.size() * sizeof(Sprite);
    auto output = frame.allocate(bytes, alignment);
    if (!output)
        return std::unexpected(std::move(output.error()));
    std::memcpy(static_cast<std::uint8_t*>(input->buffer->mapped) + input->offset, poses.data(),
                poses.size_bytes());
    auto set = frame.allocate_descriptor(state.emberLayout.descriptors, 0);
    if (!set)
        return std::unexpected(std::move(set.error()));
    std::array<VkDescriptorBufferInfo, 2> buffers{
        {{input->buffer->handle, input->offset, poses.size_bytes()},
         {output->buffer->handle, output->offset, bytes}}};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = *set;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.descriptorCount = buffers.size();
    write.pBufferInfo = buffers.data();
    vkUpdateDescriptorSets(state.device->logical, 1, &write, 0, nullptr);
    EmberProjection projection{center, scale, pixelRatio, static_cast<std::uint32_t>(poses.size())};
    auto cmd = frame.command;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, state.emberPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, state.emberLayout.layout, 0, 1,
                            &*set, 0, nullptr);
    vkCmdPushConstants(cmd, state.emberLayout.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                       sizeof(projection), &projection);
    vkCmdDispatch(cmd, (projection.count + 63) / 64, 1, 1);
    VkBufferMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = output->buffer->handle;
    barrier.offset = output->offset;
    barrier.size = bytes;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 0, nullptr, 1, &barrier, 0,
                         nullptr);
    state.emberGeometry->batches.front().count = projection.count * 6;
    return state.draw(state.emberGeometry, Mat3F::identity(), false, std::move(*output));
}

Result<void> VulkanRenderer::render_terrain_bounce(unsigned dirtyMask) {
    if (!dirtyMask || !state_->active)
        return {};
    auto const& effect = state_->effects.at(state_->currentEffect);
    if (!effect->bouncePipeline || state_->scissor)
        return Renderer::render_terrain_bounce(dirtyMask);
    auto target = state_->target();
    if (!target)
        return std::unexpected(std::move(target.error()));
    auto const& output = target->get().color;
    if (!output->storage)
        return Renderer::render_terrain_bounce(dirtyMask);

    RENDER_REQUIRE(state_->flush());
    state_->end_rendering();
    auto& frame = state_->active->get();
    frame.time_group(effect->timingGroup);
    frame.effectPins.push_back(effect);
    frame.imagePins.push_back(output);
    auto const& layout = effect->bounceLayout;
    auto set = frame.allocate_descriptor(layout.descriptors, 3);
    if (!set)
        return std::unexpected(std::move(set.error()));
    std::array<VkDescriptorImageInfo, 3> inputs{};
    unsigned index = 0;
    for (auto const& [name, texture] : effect->textures) {
        auto const& image =
            texture.image() ? texture.image() : as_ref<VkTexture>(*state_->white)->get().image;
        RENDER_REQUIRE(state_->upload(image));
        inputs[index++] = {image->sampler, image->sampledView ? image->sampledView : image->view,
                           SAMPLE_TEXTURE.layout};
    }
    // Sparse dispatches must preserve the untouched receiver patches.
    state_->materialize_clear(target->get());
    state_->barrier(*output, COMPUTE_WRITE);
    VkDescriptorImageInfo destination{VK_NULL_HANDLE, output->view, COMPUTE_WRITE.layout};
    std::array<VkWriteDescriptorSet, 2> writes{};
    for (auto& write : writes) {
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = *set;
    }
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[0].pImageInfo = &destination;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = inputs.size();
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = inputs.data();
    vkUpdateDescriptorSets(state_->device->logical, writes.size(), writes.data(), 0, nullptr);

    auto const& width = effect->parameters.at("surfaceWorldWidth").value;
    auto const& count = effect->parameters.at("waterEmitterCount").value;
    BounceDispatch dispatch{width ? std::get<float>(*width) : 0.f,
                            count ? std::get<int>(*count) : 0};
    unsigned groups = 0;
    for (unsigned i = 0; i < 4; ++i)
        if (dirtyMask & (1u << i))
            dispatch.patches |= i << (2 * groups++);
    vkCmdBindPipeline(frame.command, VK_PIPELINE_BIND_POINT_COMPUTE, effect->bouncePipeline);
    vkCmdBindDescriptorSets(frame.command, VK_PIPELINE_BIND_POINT_COMPUTE, layout.layout, 0, 1,
                            &*set, 0, nullptr);
    vkCmdPushConstants(frame.command, layout.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                       sizeof(dispatch), &dispatch);
    vkCmdDispatch(frame.command, 4, 4, groups);
    return {};
}

Result<void> VulkanRenderer::flush(Mat3F const& transform) {
    return state_->flush(transform);
}
Result<void> VulkanRenderer::set_screen_size(Vec2U size) {
    if (size == state_->size)
        return {};
    RENDER_REQUIRE(state_->flush());
    state_->size = size;
    state_->dirtySwapchain = true;
    return {};
}
Result<void> VulkanRenderer::start_frame() {
    auto& state = *state_;
    if (state.frameOpen)
        return std::unexpected(RendererException("Vulkan frame already started"));
    state.frameOpen = true;
    state.currentEffect = "internal";
    state.output.reset();
    state.worldEmissionReady = false;
    state.worldSurface = {};
    state.worldFrame = {};
    auto& frame = *state.frames[state.frameIndex];
    RENDER_REQUIRE(frame.reset(state.gpuTimings));
    auto& device = *state.device;
    auto usage = device.ledger ? device.ledger->usage() : device.residency();
    bool trimMaps = device.lightMapBytes &&
                    (!device.budget.textureBytes || usage.imageBytes > device.budget.imageBytes);
    if (trimMaps || usage.textureBytes > device.budget.textureBytes) {
        auto trim = [&](auto const& image) {
            if (image &&
                (!device.budget.textureBytes || usage.imageBytes > device.budget.imageBytes))
                usage.imageBytes -= image->forget_light_map();
        };
        auto trimStorage = [&](TextureStorage& texture) {
            trim(texture.image);
            std::erase_if(texture.reusable, [&](auto const& image) {
                trim(image);
                if (usage.textureBytes <= device.budget.textureBytes || image.use_count() != 1)
                    return false;
                usage.textureBytes -= image->textureBytes;
                return true;
            });
        };
        for (auto& [name, texture] : state.sharedTextures)
            trimStorage(*texture);
        for (auto& [name, effect] : state.effects)
            for (auto& [slot, texture] : effect->textures)
                if (!texture.shared)
                    trimStorage(texture.local);
    }
    device.collect(device.budget.retirePerFrame);
    if (!state.size[0] || !state.size[1] ||
        (SDL_GetWindowFlags(&state.window) & SDL_WINDOW_MINIMIZED))
        return {};
    if (state.dirtySwapchain)
        RENDER_REQUIRE(state.recreate_swapchain());
    if (!state.swapchain || !state.extent.width || !state.extent.height)
        return {};
    auto acquireStart = device.traceFrames ? Frame::Clock::now() : Frame::Clock::time_point{};
    auto acquired = vkAcquireNextImageKHR(state.device->logical, state.swapchain, UINT64_MAX,
                                          frame.acquired, VK_NULL_HANDLE, &state.imageIndex);
    if (device.traceFrames)
        frame.acquireMs = Frame::elapsed(acquireStart);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        state.dirtySwapchain = true;
        return {};
    }
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR)
        return vkError("swapchain acquire", acquired);
    if (acquired == VK_SUBOPTIMAL_KHR)
        state.dirtySwapchain = true;
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_REQUIRE(vkBeginCommandBuffer(frame.command, &begin));
    state.active = std::ref(frame);
    auto now = Frame::Clock::now();
    state.frameSeconds = state.previousFrame
                             ? std::chrono::duration<float>(now - *state.previousFrame).count()
                             : 0.0f;
    state.previousFrame = now;
    if (frame.statsPool) {
        vkCmdResetQueryPool(frame.command, frame.statsPool, 0, 3);
        vkCmdWriteTimestamp(frame.command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, frame.statsPool, 0);
        vkCmdWriteTimestamp(frame.command, VK_PIPELINE_STAGE_TRANSFER_BIT, frame.statsPool, 1);
    }
    if (state.gpuTimingEnabled || (device.traceFrames && device.timestampMask)) {
        if (auto timed = frame.begin_timing(); !timed) {
            device.timestampMask = 0;
            set_gpu_timing_enabled(false);
            RENDER_REQUIRE(
                state.logger.warn("Vulkan GPU timings unavailable: {}", timed.error().what()));
        }
    }
    state.screen.pendingClear = true;
    state.clear_targets();
    return {};
}
Result<void> VulkanRenderer::finish_frame() {
    RENDER_REQUIRE(state_->flush());
    state_->end_rendering();
    // A minimized or out-of-date surface accepted the frontend commands,
    // but did not record their draws. Publish that loss with the frame ticket.
    if (state_->frameOpen && !state_->active)
        ++state_->surfaceRevision;
    return {};
}
Result<bool> VulkanRenderer::present(ImDrawData& drawData) {
    return present_(drawData, std::nullopt);
}

Result<Image> VulkanRenderer::capture_frame(ImDrawData& drawData, Vec2U size) {
    auto& state = *state_;
    if (!state.frameOpen)
        return std::unexpected(RendererException("Vulkan capture without a started frame"));
    if (!state.active) {
        state.frameOpen = false;
        return std::unexpected(RendererException("Vulkan capture skipped presentation"));
    }

    auto const& source = state.screen.resolve;
    if (state.outputSettings.mode == RenderOutputMode::Hdr10 ||
        source->format != VK_FORMAT_R8G8B8A8_UNORM)
        return std::unexpected(
            RendererException("Vulkan capture requires an RGBA8 presentation source"));
    if (!size[0] || !size[1] || size[0] > source->size[0] || size[1] > source->size[1])
        return std::unexpected(
            RendererException("Vulkan capture extent is empty or exceeds the presentation source"));
    auto bytes = Image::size_bytes(size, PixelFormat::RGBA32);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    auto buffer = make_buffer(state.device, *bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    if (!buffer)
        return std::unexpected(std::move(buffer.error()));

    auto& frame = state.active->get();
    FrameCapture capture{size, std::move(*buffer)};
    auto presented = present_(drawData, std::cref(capture));
    if (!presented)
        return std::unexpected(std::move(presented.error()));
    if (!*presented)
        return std::unexpected(RendererException("Vulkan capture skipped presentation"));
    VK_REQUIRE(frame.wait());
    frame.capturePin.reset();
    auto image = Image::for_overwrite(size);
    std::memcpy(image.span().data(), capture.buffer->mapped, *bytes);
    return image;
}

Result<bool>
VulkanRenderer::present_(ImDrawData& drawData,
                         std::optional<std::reference_wrapper<FrameCapture const>> capture) {
    auto& state = *state_;
    if (!state.frameOpen)
        return std::unexpected(RendererException("Vulkan present without a started frame"));
    state.frameOpen = false;
    state.retire_transients();
    if (!state.active)
        return false;
    auto& frame = state.active->get();
    state.end_rendering();
    frame.time_group(&GpuTimings::other);
    state.materialize_clear(state.screen);
    bool hdrOutput = state.outputSettings.mode == RenderOutputMode::Hdr10;
    if (hdrOutput) {
        // Flip the game's bottom-left image exactly once before top-left ImGui.
        // Both game UI and ImGui are linear relative to the same paper white.
        RENDER_REQUIRE(
            state.transform(state.screen, state.guiComposition, Vec4F(0, 0, 0, 0), true));
        if (state.gui) {
            state.begin_rendering(state.guiComposition);
            ImGui_ImplVulkan_RenderDrawData(&drawData, frame.command);
            frame.bindings = {};
            state.end_rendering();
        }
        // PQ is deliberately last: alpha blending into PQ would be incorrect.
        RENDER_REQUIRE(state.transform(state.guiComposition, state.encodedOutput,
                                       Vec4F(0, state.outputSettings.paperWhiteNits, 0, 2)));
    }
    auto const& presentationImage = hdrOutput ? state.encodedOutput.resolve : state.screen.resolve;
    state.barrier(*presentationImage, TRANSFER_READ);
    if (capture) {
        auto const& readback = capture->get();
        frame.capturePin = readback.buffer;
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {readback.size[0], readback.size[1], 1};
        vkCmdCopyImageToBuffer(frame.command, presentationImage->handle,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer->handle, 1,
                               &region);
        VkBufferMemoryBarrier toHost{};
        toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        toHost.srcQueueFamilyIndex = toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toHost.buffer = readback.buffer->handle;
        toHost.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(frame.command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &toHost, 0, nullptr);
    }
    // Chain the layout transition to the acquire semaphore's transfer wait,
    // including the first use of an undefined swapchain image.
    auto& swapLayout = state.swapLayouts[state.imageIndex];
    ImageUse swapUse{swapLayout, VK_PIPELINE_STAGE_TRANSFER_BIT, 0};
    static auto const plans =
        std::array{PresentationPlan::compile(false), PresentationPlan::compile(true)};
    auto const& plan = plans[state.gui && !hdrOutput];
    if (!plan)
        return std::unexpected(RendererException::format("Presentation graph: {}", plan.error()));
    for (auto next : std::span(plan->uses).first(plan->count)) {
        transition(frame.command, state.swapImages[state.imageIndex], swapUse, next);
        swapUse = next;
        if (next.layout == TRANSFER_WRITE.layout) {
            VkImageBlit copy{};
            copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            // Internal image row zero is the game's bottom row. Flip once for display;
            // the HDR composition above already did so before drawing ImGui.
            copy.srcOffsets[0] = {0, hdrOutput ? 0 : static_cast<int>(presentationImage->size[1]),
                                  0};
            copy.srcOffsets[1] = {static_cast<int>(presentationImage->size[0]),
                                  hdrOutput ? static_cast<int>(presentationImage->size[1]) : 0, 1};
            copy.dstOffsets[1] = {static_cast<int>(state.extent.width),
                                  static_cast<int>(state.extent.height), 1};
            vkCmdBlitImage(frame.command, presentationImage->handle,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, state.swapImages[state.imageIndex],
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy, VK_FILTER_NEAREST);
        } else if (next.layout == COLOR_LOAD_STORE.layout) {
            VkRenderingAttachmentInfo color{};
            color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            color.imageView = state.swapViews[state.imageIndex];
            color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo render{};
            render.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            render.renderArea.extent = state.extent;
            render.layerCount = 1;
            render.colorAttachmentCount = 1;
            render.pColorAttachments = &color;
            vkCmdBeginRendering(frame.command, &render);
            ImGui_ImplVulkan_RenderDrawData(&drawData, frame.command);
            frame.bindings = {};
            vkCmdEndRendering(frame.command);
        }
    }
    if (gGuiResult != VK_SUCCESS)
        return vkError("ImGui rendering", gGuiResult);
    frame.time_group(nullptr);
    if (frame.statsPool)
        vkCmdWriteTimestamp(frame.command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, frame.statsPool,
                            2);
    VK_REQUIRE(vkEndCommandBuffer(frame.command));
    if (frame.fence)
        VK_REQUIRE(vkResetFences(state.device->logical, 1, &frame.fence));
    VkPipelineStageFlags waitStage = plan->uses.front().stage;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &frame.acquired;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &frame.command;
    // WSI consumes binary semaphores. Only the queue completion signal
    // carries a serial, published to the slot after a successful submit.
    auto& device = *state.device;
    std::array signals{state.presentSemaphores[state.imageIndex], device.timeline};
    std::array<std::uint64_t, 2> values{0, device.lastSubmission + 1};
    VkTimelineSemaphoreSubmitInfo timeline{};
    timeline.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timeline.waitSemaphoreValueCount = 1;
    timeline.pWaitSemaphoreValues = values.data();
    timeline.signalSemaphoreValueCount = values.size();
    timeline.pSignalSemaphoreValues = values.data();
    if (device.timeline)
        submit.pNext = &timeline;
    submit.signalSemaphoreCount = device.timeline ? 2 : 1;
    submit.pSignalSemaphores = signals.data();
    VK_REQUIRE(vkQueueSubmit(device.queue, 1, &submit, frame.fence));
    swapLayout = swapUse.layout;
    frame.submission = ++device.lastSubmission;
    frame.uploadEnd = state.uploads.head;
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &state.presentSemaphores[state.imageIndex];
    present.swapchainCount = 1;
    present.pSwapchains = &state.swapchain;
    present.pImageIndices = &state.imageIndex;
    auto result = vkQueuePresentKHR(state.device->queue, &present);
    state.active.reset();
    state.frameIndex = (state.frameIndex + 1) % state.frames.size();
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        state.dirtySwapchain = true;
        return false;
    }
    bool displayed = state.size[0] && state.size[1] &&
                     !(SDL_GetWindowFlags(&state.window) & SDL_WINDOW_MINIMIZED);
    if (result == VK_SUBOPTIMAL_KHR) {
        state.dirtySwapchain = true;
        return displayed;
    }
    if (result != VK_SUCCESS)
        return vkError("queue presentation", result);
    return displayed;
}

#undef JSON_REQUIRE
#undef RENDER_REQUIRE
#undef VK_REQUIRE
}  // namespace Star
