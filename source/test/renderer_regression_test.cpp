#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>
#include "imgui.h"
#include "gtest/gtest.h"
#include "StarTestDisplay.hpp"

import std;
import star.algorithm;
import star.assets;
import star.animation;
import star.application;
import star.asset_path;
import star.asset_texture_group;
import star.buffer;
import star.byte_array;
import star.file;
import star.font;
import star.font_texture_group;
import star.text_painter;
import star.format;
import star.renderer;
import star.resource_budget;
import star.renderer_vulkan;
import star.texture_atlas;
import star.vulkan_output_shader;
import star.logging;
import star.json;
import star.string;
import star.image;
import star.texture_atlas;
import star.vector;
import star.version;
import star.rect;
import star.matrix3;
import star.color;
import star.cellular_lighting;
import star.configuration;
import star.content_runtime;
import star.directives;
import star.drawable;
import star.drawable_painter;
import star.entity_rendering_types;
import star.environment_painter;
import star.effect_loader;
import star.game_types;
import star.line;
import star.list;
import star.material_types;
import star.parallax;
import star.particle;
import star.poly;
import star.random;
import star.ref_ptr;
import star.root;
import star.image_metadata_database;
import star.sky_render_data;
import star.sky_types;
import star.tile_painter;
import star.world_camera;
import star.world_geometry;
import star.world_painter;
import star.world_render_data;
import star.world_tiles;
import star.main_thread_dispatcher;
import star.threaded_renderer;

using namespace Star;

namespace {
constexpr unsigned WIDTH = 96, HEIGHT = 64;
using Pixel = std::array<unsigned char, 4>;

template <typename T>
T checked(std::expected<T, StarException> result) {
    if (!result)
        GTEST_LOG_(FATAL) << result.error().what();
    if constexpr (!std::is_void_v<T>)
        return std::move(*result);
}

class AtlasBorderCapture final : public TextureAtlasSet<unsigned> {
public:
    using TextureAtlasSet::TextureAtlasSet;
    Image upload;
private:
    std::expected<unsigned, StarException> create_atlas_texture(Vec2U const&,
                                                                PixelFormat) override {
        return 1;
    }
    void destroy_atlas_texture(unsigned const&) override {}
    std::expected<void, StarException> copy_atlas_pixels(unsigned const&, Vec2U const&,
                                                         Image const& image) override {
        upload = image;
        return {};
    }
};

TEST(TextureAtlasBorder, ExtendsEveryPixelInNativeAndConvertedImages) {
    constexpr Pixel PIXELS[] = {{17, 29, 43, 0},      {55, 67, 79, 81},     {93, 105, 117, 129},
                                {131, 143, 155, 167}, {179, 191, 203, 215}, {227, 239, 251, 0}};
    for (auto const& [size, format] :
         {std::pair{Vec2U(1, 1), PixelFormat::RGBA32}, std::pair{Vec2U(1, 4), PixelFormat::RGBA32},
          std::pair{Vec2U(4, 1), PixelFormat::RGBA32}, std::pair{Vec2U(3, 2), PixelFormat::RGBA32},
          std::pair{Vec2U(3, 2), PixelFormat::RGB24}, std::pair{Vec2U(3, 2), PixelFormat::BGR24},
          std::pair{Vec2U(3, 2), PixelFormat::BGRA32}, std::pair{Vec2U(3, 2), PixelFormat::RGB_F},
          std::pair{Vec2U(3, 2), PixelFormat::RGBA_F}}) {
        auto [width, height] = std::pair(size[0], size[1]);
        SCOPED_TRACE(testing::Message() << width << 'x' << height << ", format " << int(format));
        Image source(size, format);
        auto channels = source.bytes_per_pixel();
        if (channels > 4) {
            // The byte-based atlas conversion reads float-format pixels as transparent black.
            std::ranges::fill(source.span(), 0x3f);
        } else {
            for (unsigned i = 0; i < width * height; ++i) {
                auto pixel = PIXELS[i];
                if (format == PixelFormat::BGRA32 || format == PixelFormat::BGR24)
                    std::swap(pixel[0], pixel[2]);
                std::copy_n(pixel.begin(), channels, source.span().subspan(i * channels).begin());
            }
        }

        AtlasBorderCapture atlas(8, 1);
        auto added = atlas.add_texture(source);
        ASSERT_TRUE(added) << added.error().what();
        ASSERT_EQ(atlas.upload.pixel_format(), PixelFormat::RGBA32);
        ASSERT_EQ(atlas.upload.size(), Vec2U(width + 2, height + 2));
        std::vector<std::uint8_t> expected;
        for (unsigned y = 0; y < height + 2; ++y) {
            for (unsigned x = 0; x < width + 2; ++x) {
                auto row = std::clamp(y, 1u, height) - 1;
                auto column = std::clamp(x, 1u, width) - 1;
                auto pixel = channels > 4 ? Pixel{} : PIXELS[row * width + column];
                if (channels == 3)
                    pixel[3] = 255;
                expected.insert(expected.end(), pixel.begin(), pixel.end());
            }
        }
        auto bytes = atlas.upload.span();
        EXPECT_EQ(std::vector(bytes.begin(), bytes.end()), expected);
    }
}

TEST(TextureAtlasBorder, RejectsEmptyInputAndImagesThatOnlyFitWithoutBorder) {
    AtlasBorderCapture atlas(4, 1);
    EXPECT_FALSE(atlas.add_texture(Image{}));
    Image source(3, 1, PixelFormat::RGBA32);
    EXPECT_FALSE(atlas.add_texture(source));
    ASSERT_TRUE(atlas.add_texture(source, false));
    EXPECT_EQ(atlas.upload.size(), source.size());
}

Json json(char const* text) {
    return checked(Json::parse(String(std::string_view(text))));
}

String bundled_shader(String const& name) {
    return checked(
        File::read_file_string(File::relative_to(STAR_BUNDLED_FONTS "/rendering/effects", name)));
}

Json bundled_effect_config(String const& name) {
    return checked(Json::parse(bundled_shader(name + ".config")));
}

using RgbF = std::array<float, 3>;
static_assert(sizeof(RgbF) == 3 * sizeof(float));
using RgbaF = std::array<float, 4>;
static_assert(sizeof(RgbaF) == 4 * sizeof(float));

Image float_image(Vec2U size, std::span<RgbF const> texels) {
    Image image = Image::for_overwrite(size, PixelFormat::RGB_F);
    if (image.size_bytes() != texels.size_bytes())
        GTEST_LOG_(FATAL) << "Invalid float texture fixture extent";
    std::memcpy(image.span().data(), texels.data(), texels.size_bytes());
    return image;
}

Image float_image(Vec2U size, std::span<RgbaF const> texels) {
    Image image = Image::for_overwrite(size, PixelFormat::RGBA_F);
    if (image.size_bytes() != texels.size_bytes())
        GTEST_LOG_(FATAL) << "Invalid float texture fixture extent";
    std::memcpy(image.span().data(), texels.data(), texels.size_bytes());
    return image;
}

unsigned char quantize_byte(double v) {
    return static_cast<unsigned char>(std::lround(std::clamp(v, 0.0, 1.0) * 255));
}

double srgb_decode_reference(unsigned char byte) {
    double encoded = byte / 255.0;
    return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}

Pixel sdr_reference(std::array<double, 3> rgb, double ev) {
    for (auto& c : rgb)
        c = std::max(c, 0.0) * std::exp2(ev);
    double y = 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2];
    double mapped = y <= 0.75 ? y : 0.75 + 0.25 * (y - 0.75) / (0.25 + y - 0.75);
    for (auto& c : rgb)
        c *= y == 0.0 ? 0.0 : mapped / y;
    double largest = std::ranges::max(rgb);
    Pixel p{0, 0, 0, 255};
    for (unsigned channel = 0; channel != rgb.size(); ++channel) {
        double c = rgb[channel];
        if (largest > 1.0)
            c = std::lerp(mapped, c, (1.0 - mapped) / (largest - mapped));
        p[channel] =
            quantize_byte(c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055);
    }
    return p;
}

double pq_reference(RgbF const& rgb, unsigned channel, double paperWhite) {
    constexpr double MATRIX[3][3] = {{0.627403895934699, 0.329283038377883, 0.043313065687418},
                                     {0.069097289358232, 0.919540395075459, 0.011362315566309},
                                     {0.016391438875150, 0.088013307877226, 0.895595253247624}};
    double luminance = 0.0;
    for (unsigned i = 0; i != rgb.size(); ++i)
        luminance += MATRIX[channel][i] * std::max(0.0, double(rgb[i])) * paperWhite;
    double p = std::pow(std::clamp(luminance / 10000.0, 0.0, 1.0), 2610.0 / 16384.0);
    return std::pow((3424.0 / 4096.0 + (2413.0 / 128.0) * p) / (1 + (2392.0 / 128.0) * p),
                    2523.0 / 32.0);
}

constexpr std::array<RgbF, 16> OUTPUT_SAMPLES{{{0.0f, 0.0f, 0.0f},
                                               {0.00001f, 0.00313f, 0.005f},
                                               {0.75f, 0.75f, 0.75f},
                                               {0.751f, 0.751f, 0.751f},
                                               {1.0f, 1.0f, 1.0f},
                                               {3.0f, 0.0f, 0.0f},
                                               {0.0f, 4.0f, 0.0f},
                                               {0.0f, 0.0f, 8.0f},
                                               {-0.25f, 0.03f, 0.1f},
                                               {49.25f, 49.25f, 49.25f},
                                               {200.0f, 50.0f, 5.0f},
                                               {65472.0f, 65504.0f, 65440.0f},
                                               {0.74951171875f, 0.25f, 0.5f},
                                               {0.75f, 0.25f, 0.5f},
                                               {0.75048828125f, 0.25f, 0.5f},
                                               {0.0f, 0.0f, 3.0f}}};
static_assert(WIDTH % OUTPUT_SAMPLES.size() == 0);

// Only active for this executable's explicitly opted-in Vulkan fixture. No
// renderer API or swapchain TRANSFER_SRC usage is needed for pixel readback.
struct VulkanCapture {
    VkInstance instance = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    unsigned width = 0, height = 0;
    std::atomic<unsigned> errors{0};
    bool captured = false;
    std::string failure;
    bool failDeviceAllocations = false;
    unsigned failedDeviceAllocations = 0;
    bool computeQueue = false;
    unsigned dispatches = 0;
    unsigned dispatchDepth = 0;
    bool failNextSampler = false;
    unsigned failedSamplers = 0, createdSamplers = 0, destroyedSamplers = 0;
    struct ImageUpload {
        VkImage image;
        VkBufferImageCopy region;
    };
    std::optional<std::vector<ImageUpload>> lightMapUploads;

    bool allocate() {
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = WIDTH * HEIGHT * 4;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &info, nullptr, &buffer) != VK_SUCCESS)
            return false;
        VkMemoryRequirements requirements;
        vkGetBufferMemoryRequirements(device, buffer, &requirements);
        VkPhysicalDeviceMemoryProperties properties;
        vkGetPhysicalDeviceMemoryProperties(physical, &properties);
        for (unsigned i = 0; i < properties.memoryTypeCount; ++i) {
            constexpr auto FLAGS =
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            if (!(requirements.memoryTypeBits & (1u << i)) ||
                (properties.memoryTypes[i].propertyFlags & FLAGS) != FLAGS)
                continue;
            VkMemoryAllocateInfo allocation{};
            allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = i;
            return vkAllocateMemory(device, &allocation, nullptr, &memory) == VK_SUCCESS &&
                   vkBindBufferMemory(device, buffer, memory, 0) == VK_SUCCESS &&
                   vkMapMemory(device, memory, 0, info.size, 0, &mapped) == VK_SUCCESS;
        }
        return false;
    }

    void release() {
        if (mapped)
            vkUnmapMemory(device, memory);
        if (buffer)
            vkDestroyBuffer(device, buffer, nullptr);
        if (memory)
            vkFreeMemory(device, memory, nullptr);
        mapped = nullptr;
        buffer = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
    }
};
VulkanCapture* gCapture = nullptr;

VKAPI_ATTR VkBool32 VKAPI_CALL validation_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                  VkDebugUtilsMessageTypeFlagsEXT,
                                                  VkDebugUtilsMessengerCallbackDataEXT const* data,
                                                  void* user) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        static_cast<VulkanCapture*>(user)->errors.fetch_add(1, std::memory_order_relaxed);
        std::fprintf(stderr, "Renderer regression Vulkan validation: %s\n", data->pMessage);
    }
    return VK_FALSE;
}
}  // namespace

extern "C" {
VKAPI_ATTR VkResult VKAPI_CALL __real_vkCreateInstance(VkInstanceCreateInfo const*,
                                                       VkAllocationCallbacks const*, VkInstance*);
VKAPI_ATTR void VKAPI_CALL __real_vkDestroyInstance(VkInstance, VkAllocationCallbacks const*);
VKAPI_ATTR VkResult VKAPI_CALL __real_vkCreateDevice(VkPhysicalDevice, VkDeviceCreateInfo const*,
                                                     VkAllocationCallbacks const*, VkDevice*);
VKAPI_ATTR void VKAPI_CALL __real_vkDestroyDevice(VkDevice, VkAllocationCallbacks const*);
VKAPI_ATTR VkResult VKAPI_CALL __real_vkAllocateMemory(VkDevice, VkMemoryAllocateInfo const*,
                                                       VkAllocationCallbacks const*,
                                                       VkDeviceMemory*);
VKAPI_ATTR VkResult VKAPI_CALL __real_vkCreateSampler(VkDevice, VkSamplerCreateInfo const*,
                                                      VkAllocationCallbacks const*, VkSampler*);
VKAPI_ATTR void VKAPI_CALL __real_vkDestroySampler(VkDevice, VkSampler,
                                                   VkAllocationCallbacks const*);
VKAPI_ATTR void VKAPI_CALL __real_vkCmdCopyBufferToImage(VkCommandBuffer, VkBuffer, VkImage,
                                                         VkImageLayout, uint32_t,
                                                         VkBufferImageCopy const*);
VKAPI_ATTR void VKAPI_CALL __real_vkCmdBlitImage(VkCommandBuffer, VkImage, VkImageLayout, VkImage,
                                                 VkImageLayout, uint32_t, VkImageBlit const*,
                                                 VkFilter);

VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkCreateInstance(VkInstanceCreateInfo const* original,
                                                       VkAllocationCallbacks const* allocator,
                                                       VkInstance* instance) {
    if (!gCapture)
        return __real_vkCreateInstance(original, allocator, instance);
    auto info = *original;
    std::vector<char const*> extensions(original->ppEnabledExtensionNames,
                                        original->ppEnabledExtensionNames +
                                            original->enabledExtensionCount);
    extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
    std::vector<char const*> layers;
    for (unsigned i = 0; i < original->enabledLayerCount; ++i)
        layers.push_back(original->ppEnabledLayerNames[i]);
    if (std::ranges::none_of(layers, [](auto name) {
            return std::string_view(name) == "VK_LAYER_KHRONOS_validation";
        }))
        layers.push_back("VK_LAYER_KHRONOS_validation");
    VkValidationFeatureEnableEXT synchronization =
        VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT validation{};
    validation.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
    validation.enabledValidationFeatureCount = 1;
    validation.pEnabledValidationFeatures = &synchronization;
    validation.pNext = original->pNext;
    VkDebugUtilsMessengerCreateInfoEXT debug{};
    debug.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    debug.pNext = &validation;
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug.pfnUserCallback = validation_message;
    debug.pUserData = gCapture;
    info.pNext = &debug;
    info.enabledExtensionCount = extensions.size();
    info.ppEnabledExtensionNames = extensions.data();
    info.enabledLayerCount = layers.size();
    info.ppEnabledLayerNames = layers.data();
    auto result = __real_vkCreateInstance(&info, allocator, instance);
    if (result == VK_SUCCESS) {
        gCapture->instance = *instance;
        debug.pNext = nullptr;
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(*instance, "vkCreateDebugUtilsMessengerEXT"));
        if (!create || create(*instance, &debug, nullptr, &gCapture->messenger) != VK_SUCCESS)
            gCapture->failure = "Could not install Vulkan validation callback";
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroyInstance(VkInstance instance,
                                                    VkAllocationCallbacks const* allocator) {
    if (gCapture && gCapture->instance == instance && gCapture->messenger) {
        auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        destroy(instance, gCapture->messenger, nullptr);
        gCapture->messenger = VK_NULL_HANDLE;
    }
    __real_vkDestroyInstance(instance, allocator);
}

VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkCreateDevice(VkPhysicalDevice physical,
                                                     VkDeviceCreateInfo const* info,
                                                     VkAllocationCallbacks const* allocator,
                                                     VkDevice* device) {
    auto result = __real_vkCreateDevice(physical, info, allocator, device);
    if (gCapture && result == VK_SUCCESS) {
        gCapture->physical = physical;
        gCapture->device = *device;
        std::uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
        gCapture->computeQueue =
            families[info->pQueueCreateInfos[0].queueFamilyIndex].queueFlags & VK_QUEUE_COMPUTE_BIT;
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroyDevice(VkDevice device,
                                                  VkAllocationCallbacks const* allocator) {
    if (gCapture && gCapture->device == device) {
        vkDeviceWaitIdle(device);
        gCapture->release();
        gCapture->device = VK_NULL_HANDLE;
    }
    __real_vkDestroyDevice(device, allocator);
}

VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkAllocateMemory(VkDevice device,
                                                       VkMemoryAllocateInfo const* info,
                                                       VkAllocationCallbacks const* allocator,
                                                       VkDeviceMemory* memory) {
    if (gCapture && gCapture->device == device && gCapture->failDeviceAllocations) {
        ++gCapture->failedDeviceAllocations;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return __real_vkAllocateMemory(device, info, allocator, memory);
}

VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkCreateSampler(VkDevice device,
                                                      VkSamplerCreateInfo const* info,
                                                      VkAllocationCallbacks const* allocator,
                                                      VkSampler* sampler) {
    bool capture = gCapture && gCapture->device == device;
    if (capture && std::exchange(gCapture->failNextSampler, false)) {
        ++gCapture->failedSamplers;
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    auto result = __real_vkCreateSampler(device, info, allocator, sampler);
    if (capture && result == VK_SUCCESS)
        ++gCapture->createdSamplers;
    return result;
}

VKAPI_ATTR void VKAPI_CALL __real_vkCmdDispatch(VkCommandBuffer, uint32_t, uint32_t, uint32_t);
VKAPI_ATTR void VKAPI_CALL __wrap_vkCmdDispatch(VkCommandBuffer command, uint32_t x, uint32_t y,
                                                uint32_t z) {
    if (gCapture) {
        ++gCapture->dispatches;
        gCapture->dispatchDepth = z;
    }
    __real_vkCmdDispatch(command, x, y, z);
}

VKAPI_ATTR void VKAPI_CALL __wrap_vkDestroySampler(VkDevice device, VkSampler sampler,
                                                   VkAllocationCallbacks const* allocator) {
    if (gCapture && gCapture->device == device && sampler)
        ++gCapture->destroyedSamplers;
    __real_vkDestroySampler(device, sampler, allocator);
}

VKAPI_ATTR void VKAPI_CALL __wrap_vkCmdCopyBufferToImage(VkCommandBuffer command, VkBuffer buffer,
                                                         VkImage image, VkImageLayout layout,
                                                         uint32_t count,
                                                         VkBufferImageCopy const* regions) {
    __real_vkCmdCopyBufferToImage(command, buffer, image, layout, count, regions);
    if (gCapture && gCapture->lightMapUploads)
        for (auto const& region : std::span(regions, count))
            gCapture->lightMapUploads->push_back({image, region});
}

VKAPI_ATTR void VKAPI_CALL __wrap_vkCmdBlitImage(VkCommandBuffer command, VkImage source,
                                                 VkImageLayout sourceLayout, VkImage destination,
                                                 VkImageLayout destinationLayout, uint32_t count,
                                                 VkImageBlit const* regions, VkFilter filter) {
    __real_vkCmdBlitImage(command, source, sourceLayout, destination, destinationLayout, count,
                          regions, filter);
    if (!gCapture || count != 1)
        return;
    // Read the final presentation blit's scene source, never the swapchain
    // (which lacks TRANSFER_SRC).
    auto width = std::abs(regions[0].srcOffsets[1].x - regions[0].srcOffsets[0].x);
    auto height = std::abs(regions[0].srcOffsets[1].y - regions[0].srcOffsets[0].y);
    if (sourceLayout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL || width <= 0 ||
        std::cmp_greater(width, WIDTH) || height <= 0 || std::cmp_greater(height, HEIGHT)) {
        gCapture->failure = "Unexpected presentation source dimensions/layout";
        return;
    }
    if (!gCapture->buffer && !gCapture->allocate()) {
        gCapture->failure = "Could not allocate coherent Vulkan readback";
        return;
    }
    VkBufferMemoryBarrier reuse{};
    reuse.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    reuse.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT;
    reuse.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    reuse.srcQueueFamilyIndex = reuse.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    reuse.buffer = gCapture->buffer;
    reuse.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &reuse, 0, nullptr);
    VkBufferImageCopy copy{};
    copy.imageSubresource = regions[0].srcSubresource;
    copy.imageExtent = {static_cast<unsigned>(width), static_cast<unsigned>(height), 1};
    vkCmdCopyImageToBuffer(command, source, sourceLayout, gCapture->buffer, 1, &copy);
    VkBufferMemoryBarrier host{};
    host.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.buffer = gCapture->buffer;
    host.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0,
                         nullptr, 1, &host, 0, nullptr);
    gCapture->width = width;
    gCapture->height = height;
    gCapture->captured = true;
}
}

namespace {
char const* gVkVertex = R"GLSL(#version 450
layout(location=0) in vec2 vertexPosition;
layout(location=2) in vec4 vertexColor;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 color;
void main() {
  vec2 p = (vertexTransform * vec3(vertexPosition, 1)).xy;
  gl_Position = vec4(p / screenSize * 2.0 - 1.0, 0, 1);
  uv = vertexPosition / screenSize;
  color = vertexColor;
}
)GLSL";

class VulkanRendererRegression : public testing::Test {
protected:
    Logger logger;
    SDL_Window* window = nullptr;
    std::shared_ptr<NativeRenderer> renderer;
    VulkanCapture vk;
    bool video = false;

    void SetUp() override {
        auto lease = std::getenv("ASTERBOUND_RENDER_TEST_DISPLAY");
        if (!lease)
            GTEST_SKIP() << "Requires scripts/ci/linux/with-test-display.py";
        ASSERT_TRUE(matches_test_display(lease))
            << "Stale or invalid isolated test display: " << lease;
        ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE));
        ASSERT_TRUE(SDL_InitSubSystem(SDL_INIT_VIDEO)) << SDL_GetError();
        video = true;
        window = SDL_CreateWindow("Asterbound owned renderer regression", WIDTH, HEIGHT,
                                  SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
        ASSERT_NE(window, nullptr) << SDL_GetError();
        gCapture = &vk;
        renderer = checked(VulkanRenderer::create(logger, *window, false));
        ASSERT_TRUE(vk.failure.empty()) << vk.failure;
        checked(renderer->set_screen_size({WIDTH, HEIGHT}));
    }

    void TearDown() override {
        renderer.reset();  // Destroy native resources while the SDL window is still alive.
        if (gCapture == &vk) {
            EXPECT_TRUE(vk.failure.empty()) << vk.failure;
            EXPECT_EQ(vk.errors.load(), 0u) << "Including resource teardown validation";
            gCapture = nullptr;
        }
        if (window)
            SDL_DestroyWindow(window);
        if (video)
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    void effect(char const* name, Json const& config, char const* body) {
        effect(*renderer, name, config, body);
    }

    void effect(Renderer& target, char const* name, Json const& config, char const* body) {
        std::string fragment = "#version 450\nlayout(location=0) in vec2 uv;\nlayout(location=1) "
                               "in vec4 color;\nlayout(location=0) out vec4 outColor;\n";
        fragment += "void main() { ";
        fragment += body;
        fragment += " }\n";
        checked(target.load_effect_config(String(std::string_view(name)), config,
                                          {{"vertex", String(std::string_view(gVkVertex))},
                                           {"fragment", String(fragment)}}));
    }

    void bundled_effect(String const& name, Json const& config) {
        auto shaders = checked(config.get("effectShadersVulkan"));
        auto readStage = [&](String const& stage) {
            auto name = checked(shaders.get<String>(stage));
            auto text = bundled_shader(name);
            if (stage == "fragment" && text.utf8().contains("#include \"surface_receiver.glsl\""))
                text = checked(text.replace("#include \"surface_receiver.glsl\"",
                                            bundled_shader("vulkan/surface_receiver.glsl")));
            return text;
        };
        checked(renderer->load_effect_config(name, config,
                                             {{"vertex", readStage("vertex")},
                                              {"fragment", readStage("fragment")}}));
    }

    void bundled_effect_as(String const& name, String const& source, String const& target = {}) {
        auto config = bundled_effect_config(source);
        if (!target.empty())
            config = checked(config.set("frameBuffer", target));
        bundled_effect(name, config);
    }

    void load_water_surface_effects() {
        auto world = checked(bundled_effect_config("world").set("frameBufferTextures", json(R"([
            {"framebuffer":"waterSpriteOcclusion","texture":"spriteOcclusionMap"},
            {"framebuffer":"terrainBounce","texture":"bounceMap"},
            {"framebuffer":"terrainShadow","texture":"shadowMap"}
        ])")));
        bundled_effect("terrainBounce", bundled_effect_config("terrainBounce"));
        bundled_effect("terrainShadow", bundled_effect_config("terrainShadow"));
        bundled_effect("world", world);
        bundled_effect("worldReflection", checked(world.set("frameBuffer", "waterReflection")));
        for (auto const& target :
             std::array<String, 3>{"waterScene", "waterSurface", "waterReflection"})
            bundled_effect_as(target + "Copy", "surface_copy", target);
        bundled_effect("waterSpriteMask", bundled_effect_config("waterSpriteMask"));
        load_water_effect();
        bundled_effect("interface", bundled_effect_config("interface"));
    }

    void load_water_effect() {
        auto water = bundled_effect_config("water");
        auto inputs = checked(water.get<JsonArray>("frameBufferTextures"));
        inputs.push_back(JsonObject{{"framebuffer", "terrainShadow"}, {"texture", "shadowMap"}});
        bundled_effect("water", checked(water.set("frameBufferTextures", std::move(inputs))));
    }

    void load_water_surface_config(unsigned shadowDivisor = 2) {
        auto config = json(R"({
          "frameBuffers": {
            "main": {"hdr": "FromSetting"},
            "terrainBounce": {"size": [96,384], "multisample": 0, "hdr": "Enabled", "clear": false,
                              "textureFiltering": "linear"},
            "terrainShadow": {"sizeDiv": 2, "multisample": 0, "clear": false},
            "waterSpriteOcclusion": {"multisample": 0, "clear": true, "textureFiltering": "nearest"},
            "waterScene": {"hdr": "FromSetting", "multisample": 0, "clear": false,
                           "textureFiltering": "linear"},
            "waterSurface": {"hdr": "FromSetting", "multisample": 0, "clear": false,
                             "textureFiltering": "linear"},
            "waterReflection": {"hdr": "FromSetting", "multisample": 0, "clear": false,
                                "textureFiltering": "linear"}
          }
        })");
        checked(renderer->load_config(
            checked(config.set_path("frameBuffers.terrainShadow.sizeDiv", shadowDivisor))));
    }

    void solid(char const* name, char const* config) {
        effect(name, json(config), "outColor = color;");
    }

    void select(char const* name) {
        if (!checked(renderer->switch_effect_config(String(std::string_view(name)))))
            GTEST_LOG_(FATAL) << "Missing regression effect";
    }

    void quad(unsigned width, unsigned height, Pixel color = {255, 255, 255, 255}) {
        renderer->render(
            RenderQuad(RectF(0, 0, width, height), Vec4B(color[0], color[1], color[2], color[3])));
    }

    void pattern(unsigned width, unsigned height) {
        renderer->render(RenderQuad(RectF(0, 0, width / 2, height), Vec4B(255, 0, 0, 255)));
        renderer->render(RenderQuad(RectF(width / 2, 0, width, height / 2), Vec4B(0, 255, 0, 255)));
        renderer->render(
            RenderQuad(RectF(width / 2, height / 2, width, height), Vec4B(0, 0, 255, 255)));
        checked(renderer->flush());
    }

    void resize(Vec2U size) {
        if (!SDL_SetWindowSize(window, size[0], size[1]) || !SDL_SyncWindow(window))
            GTEST_LOG_(FATAL) << "Could not resize Vulkan test window: " << SDL_GetError();
        checked(renderer->set_screen_size(size));
    }

    std::vector<Pixel> pixels(unsigned width = WIDTH, unsigned height = HEIGHT) {
        checked(renderer->finish_frame());
        return present_pixels(width, height);
    }

    std::vector<Pixel> present_pixels(unsigned width = WIDTH, unsigned height = HEIGHT) {
        ImDrawData empty;
        auto& native = static_cast<VulkanRenderer&>(*renderer);
        EXPECT_TRUE(checked(native.present(empty)));
        if (vkDeviceWaitIdle(vk.device) != VK_SUCCESS)
            GTEST_LOG_(FATAL) << "Could not wait for Vulkan readback";
        if (!vk.captured || !vk.failure.empty())
            GTEST_LOG_(FATAL) << (vk.failure.empty() ? "No Vulkan presentation capture"
                                                     : vk.failure);
        if (vk.width != width || vk.height != height)
            GTEST_LOG_(FATAL) << "Unexpected Vulkan readback size " << vk.width << 'x' << vk.height;
        std::vector<Pixel> result(width * height);
        std::memcpy(result.data(), vk.mapped, result.size() * sizeof(Pixel));
        vk.captured = false;
        return result;
    }

    void expect_pixel(std::vector<Pixel> const& image, unsigned width, unsigned x, unsigned y,
                      Pixel expected, int tolerance = 1) {
        SCOPED_TRACE(testing::Message() << "pixel " << x << ',' << y);
        auto actual = image[y * width + x];
        for (unsigned channel = 0; channel < 3; ++channel)
            EXPECT_LE(std::abs(int(actual[channel]) - int(expected[channel])), tolerance)
                << "channel " << channel;
    }

    void expect_pattern(std::vector<Pixel> const& image, unsigned width = WIDTH,
                        unsigned height = HEIGHT) {
        expect_pixel(image, width, width / 4, height / 4, {255, 0, 0, 255});
        expect_pixel(image, width, width * 3 / 4, height / 4, {0, 255, 0, 255});
        expect_pixel(image, width, width * 3 / 4, height * 3 / 4, {0, 0, 255, 255});
        expect_pixel(image, width, 1, 1, {255, 0, 0, 255});
        expect_pixel(image, width, 1, height - 2, {255, 0, 0, 255});
        expect_pixel(image, width, width - 2, 1, {0, 255, 0, 255});
        expect_pixel(image, width, width - 2, height - 2, {0, 0, 255, 255});
    }

    void repeated_passes() {
        checked(renderer->load_config(json(R"({"frameBuffers":{"scene":{"double":true}}})")));
        solid("seed", R"({"includeVBTextures":false,"frameBuffer":"scene"})");
        effect(
            "multiply",
            json(
                R"({"includeVBTextures":false,"frameBuffer":"scene","frameBufferTextures":[{"framebuffer":"scene","texture":"input"}],"effectTextures":{"input":{"textureUniform":"inputTexture"}}})"),
            "outColor = vec4(texture(inputTexture, uv).rgb * 0.5, 1);");
        effect(
            "output",
            json(
                R"({"includeVBTextures":false,"frameBufferTextures":[{"framebuffer":"scene","texture":"input"}],"effectTextures":{"input":{"textureUniform":"inputTexture"}}})"),
            "outColor = vec4(texture(inputTexture, uv).rgb, 1);");
        for (unsigned passes : {2u, 3u}) {
            SCOPED_TRACE(testing::Message() << passes << " recursive passes");
            checked(renderer->start_frame());
            select("seed");
            quad(WIDTH, HEIGHT, {192, 128, 64, 255});
            for (unsigned pass = 0; pass < passes; ++pass) {
                select("multiply");  // Deliberately no intervening effect name.
                quad(WIDTH, HEIGHT);
            }
            select("output");
            quad(WIDTH, HEIGHT);
            auto image = pixels();
            auto divisor = 1u << passes;
            for (auto point : {std::pair{4u, 4u}, std::pair{WIDTH / 2, HEIGHT / 2},
                               std::pair{WIDTH - 5, HEIGHT - 5}})
                expect_pixel(image, WIDTH, point.first, point.second,
                             {static_cast<unsigned char>(192 / divisor),
                              static_cast<unsigned char>(128 / divisor),
                              static_cast<unsigned char>(64 / divisor), 255},
                             2);
        }
    }

    void bundled_world_light() {
        constexpr int LIGHT_WIDTH = 6, LIGHT_HEIGHT = 5;
        constexpr Vec2F OFFSET(16.25f, 11.625f), SCALE(11.0f, 7.0f);
        constexpr float MULTIPLIER = 0.5f;
        std::array<RgbF, LIGHT_WIDTH * LIGHT_HEIGHT> texels;
        for (int y = 0; y < LIGHT_HEIGHT; ++y)
            for (int x = 0; x < LIGHT_WIDTH; ++x)
                texels[y * LIGHT_WIDTH + x] = {(x + y) % 2 ? 1.75f : 0.0625f,
                                               (x + 2 * y) % 3 ? 0.875f : 0.125f,
                                               (2 * x + y) % 3 ? 2.5f : 0.375f};
        auto light = float_image({LIGHT_WIDTH, LIGHT_HEIGHT}, texels);
        auto world = bundled_effect_config("world");
        checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
        bundled_effect("world", world);
        bundled_effect("worldNearest",
                       checked(
                           world.set_path("effectTextures.lightMap.textureFiltering", "nearest")));
        bundled_effect("interface", bundled_effect_config("interface"));
        auto marker =
            checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(255, 255, 255, 254))));
        auto translucent =
            checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(255, 255, 255, 253))));

        // Independent reference: evaluate the centered basis at each tap's
        // distance, not the shader's factored, separable polynomial.
        auto basis = [](double distance) {
            double d = std::abs(distance);
            if (d < 1.0)
                return (4.0 - 6.0 * d * d + 3.0 * d * d * d) / 6.0;
            return std::pow(std::max(2.0 - d, 0.0), 3.0) / 6.0;
        };
        auto reference = [&](unsigned x, unsigned y, double opacity = 1.0) {
            double sx = (x + 0.5 - OFFSET[0]) / SCALE[0] - 0.5;
            double sy = (y + 0.5 - OFFSET[1]) / SCALE[1] - 0.5;
            int ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
            std::array<double, 3> rgb{};
            for (int j = iy - 1; j < iy + 3; ++j) {
                for (int i = ix - 1; i < ix + 3; ++i) {
                    double weight = basis(sx - i) * basis(sy - j);
                    auto const& value = texels[std::clamp(j, 0, LIGHT_HEIGHT - 1) * LIGHT_WIDTH +
                                               std::clamp(i, 0, LIGHT_WIDTH - 1)];
                    for (unsigned c = 0; c != rgb.size(); ++c)
                        rgb[c] += weight * value[c];
                }
            }
            Pixel out{0, 0, 0, 255};
            for (unsigned c = 0; c != rgb.size(); ++c) {
                double v = rgb[c] <= 1.0 ? rgb[c] : 1.0 + (rgb[c] - 1.0) / rgb[c];
                out[c] = quantize_byte(v * MULTIPLIER * opacity);
            }
            return out;
        };

        // The second frame intentionally changes the sampler: exact texel
        // reconstruction is independent of hardware bilinear weights.
        for (auto name : {"world", "worldNearest"}) {
            SCOPED_TRACE(name);
            checked(renderer->start_frame());
            select(name);
            checked(renderer->set_effect_texture("lightMap", ImageView(light)));
            checked(renderer->set_effect_parameter("lightMapOffset", OFFSET));
            checked(renderer->set_effect_parameter("lightMapScale", SCALE));
            checked(renderer->set_effect_parameter("lightMapMultiplier", MULTIPLIER));
            renderer->render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT - 8), Vec4B::filled(255), 1.0f));
            renderer->render(
                RenderQuad(marker, RectF(0, HEIGHT - 8, 8, HEIGHT), Vec4B::filled(255), 1.0f));
            renderer->render(RenderQuad(translucent, RectF(8, HEIGHT - 8, 16, HEIGHT),
                                        Vec4B::filled(255), 1.0f));
            select("interface");
            renderer->render(
                RenderQuad(RectF(WIDTH - 8, HEIGHT - 8, WIDTH, HEIGHT), Vec4B(13, 29, 61, 255)));
            auto image = pixels();
            for (unsigned y : {0u, 8u, 12u, 15u, 22u, 31u, 41u, 50u, HEIGHT - 9})
                for (unsigned x : {0u, 1u, 11u, 16u, 21u, 22u, 32u, 44u, 59u, 72u, 87u, WIDTH - 1})
                    expect_pixel(image, WIDTH, x, y, reference(x, y));
            expect_pixel(image, WIDTH, 4, HEIGHT - 4, {255, 255, 255, 255});
            expect_pixel(image, WIDTH, 12, HEIGHT - 4, reference(12, HEIGHT - 4, 253.0 / 255.0));
            expect_pixel(image, WIDTH, WIDTH - 4, HEIGHT - 4, {13, 29, 61, 255});
        }
    }
};

TEST_F(VulkanRendererRegression, ThreadedShaderLoadReportsFailureAndAllowsOrderedRetry) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    StringMap<String> stages{{"vertex", String(std::string_view(gVkVertex))}};
    auto config = json("{}");
    checked(frontend.set_scissor_rect(RectI(2, 3, 14, 17)));
    EXPECT_FALSE(frontend.load_effect_config("retry", config, stages));
    EXPECT_EQ(renderer->scissor_rect(), RectI(2, 3, 14, 17));
    EXPECT_FALSE(checked(frontend.switch_effect_config("retry")));
    stages["fragment"] = "#version 450\nlayout(location=0) out vec4 outColor;"
                         "void main(){outColor=vec4(1);}";
    auto retry = std::async(std::launch::async,
                            [&] { return frontend.load_effect_config("retry", config, stages); });
    while (retry.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        dispatcher.drain();
        std::this_thread::yield();
    }
    checked(retry.get());
    EXPECT_TRUE(checked(frontend.switch_effect_config("retry")));
    checked(frontend.set_scissor_rect({}));
    checked(frontend.load_effect_config("again", config, stages));
    EXPECT_FALSE(renderer->scissor_rect());
}

TEST_F(VulkanRendererRegression, ThreadedFrameSettingsStopAtFirstErrorAndAllowRetry) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.load_config(json(R"({"frameBuffers":{"main":{"hdr":"FromSetting"}}})")));
    checked(frontend.start_frame());
    checked(frontend.set_frame_settings(0, false));
    auto before = frontend.surface_effect_revision();
    auto clip = RectI(2, 3, 14, 17);
    checked(frontend.set_scissor_rect(clip));

    // Invalid sampling must report synchronously after preceding state changes,
    // without rebuilding the HDR target or poisoning the in-progress frame.
    auto rejected = frontend.set_frame_settings(3, true);
    ASSERT_FALSE(rejected);
    EXPECT_NE(rejected.error().what().find("power of two"), std::string::npos);
    EXPECT_EQ(renderer->scissor_rect(), clip);
    EXPECT_EQ(renderer->surface_effect_revision(), before);
    checked(frontend.set_frame_settings(0, true));
    EXPECT_NE(frontend.surface_effect_revision(), before);
    EXPECT_EQ(frontend.surface_effect_revision(), renderer->surface_effect_revision());

    checked(frontend.finish_frame());
    auto ticket = frontend.frame_ticket();
    checked(frontend.consume_frame(ticket));
    ImDrawData empty;
    EXPECT_TRUE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(frontend.retire(ticket));
}

TEST_F(VulkanRendererRegression, ThreadedFramePreferencesFollowChangesAndBackendReset) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.load_config(json(R"({"frameBuffers":{"main":{"hdr":"FromSetting"}}})")));
    RenderPreferences prefs;
    prefs.hdr = false;
    checked(frontend.start_frame());
    checked(prefs.apply_frame_settings(frontend));
    auto before = renderer->surface_effect_revision();
    auto clip = RectI(2, 3, 14, 17);
    checked(frontend.set_scissor_rect(clip));
    checked(prefs.apply_frame_settings(frontend));
    EXPECT_FALSE(renderer->scissor_rect());  // Unchanged preferences leave queued work alone.
    prefs.hdr = true;
    checked(prefs.apply_frame_settings(frontend));
    EXPECT_EQ(renderer->scissor_rect(), clip);
    EXPECT_NE(renderer->surface_effect_revision(), before);

    checked(frontend.set_main_hdr(false));
    before = renderer->surface_effect_revision();
    prefs.reset_backend();
    checked(prefs.apply_frame_settings(frontend));
    EXPECT_NE(renderer->surface_effect_revision(), before);
    checked(frontend.finish_frame());
    auto ticket = frontend.frame_ticket();
    checked(frontend.consume_frame(ticket));
    ImDrawData empty;
    EXPECT_TRUE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(frontend.retire(ticket));
}

TEST_F(VulkanRendererRegression, ThreadedGetterRetainsAsynchronousFailure) {
    effect("probe", json(R"({
        "effectParameters":{
            "value":{"type":"int","uniform":"probeValue","default":37,"scriptable":true},
            "mode":{"type":"int","uniform":"probeMode","default":1}
        }
    })"),
           "outColor = vec4(float(probeValue + probeMode));");
    select("probe");
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    auto const value = std::optional<RenderEffectParameter>{37};
    auto const rect = RectI(2, 3, 14, 17);
    checked(frontend.set_scissor_rect(rect));
    EXPECT_EQ(frontend.get_effect_scriptable_parameter("probe", "value"), value);
    EXPECT_EQ(renderer->scissor_rect(), rect);
    EXPECT_FALSE(frontend.get_effect_scriptable_parameter("probe", "missing"));

    checked(frontend.set_effect_parameter("mode", false));
    auto failure = frontend.drain();
    ASSERT_FALSE(failure);
    auto const firstError = failure.error().what();
    EXPECT_NE(firstError.find("'mode' parameter type mismatch"), std::string::npos);

    EXPECT_EQ(frontend.get_effect_scriptable_parameter("probe", "value"), value);
    auto next = frontend.set_main_hdr(false);
    ASSERT_FALSE(next);
    EXPECT_EQ(next.error().what(), firstError);
}

TEST_F(VulkanRendererRegression, ThreadedNestedClipsRespectPendingInterfaceDraws) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "clips", json("{}"), "outColor = color;");
    checked(threaded.start_frame());
    ASSERT_TRUE(checked(threaded.switch_effect_config("clips")));
    RectF screen(0, 0, WIDTH, HEIGHT);
    for (unsigned i = 0; i < 3; ++i) {
        checked(threaded.set_scissor_rect(RectI(0, 0, WIDTH, HEIGHT)));
        checked(threaded.set_scissor_rect(RectI(i * 32, 0, (i + 1) * 32, HEIGHT)));
        Vec4B color{0, 0, 0, 255};
        color[i] = 255;
        threaded.render(RenderQuad(screen, color));
    }
    checked(threaded.set_scissor_rect({}));
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    expect_pixel(frame, WIDTH, 31, 32, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 32, 32, {0, 255, 0, 255});
    expect_pixel(frame, WIDTH, 64, 32, {0, 0, 255, 255});
    EXPECT_FALSE(renderer->scissor_rect());
}

TEST_F(VulkanRendererRegression, ThreadedGetterRejectsPendingFrame) {
    effect("probe", json(R"({
        "effectParameters":{
            "value":{"type":"int","uniform":"probeValue","default":37,"scriptable":true}
        }
    })"),
           "outColor = vec4(float(probeValue));");
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.start_frame());
    checked(frontend.finish_frame());
    auto const ticket = frontend.frame_ticket();

    EXPECT_FALSE(frontend.get_effect_scriptable_parameter("probe", "value"));
    auto result = frontend.consume_frame(ticket);
    ASSERT_FALSE(result);
    auto const firstError = result.error().what();
    EXPECT_NE(firstError.find("before pending frame consumption"), std::string::npos);
    EXPECT_FALSE(frontend.retire(ticket));
}

TEST_F(VulkanRendererRegression, ThreadedGetterAfterReleaseReturnsNoValue) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(frontend.release_resources());

    EXPECT_FALSE(frontend.get_effect_scriptable_parameter("probe", "value"));
    auto next = frontend.set_main_hdr(false);
    ASSERT_FALSE(next);
    EXPECT_NE(next.error().what().find("renderer has been released"), std::string::npos);
}

TEST_F(VulkanRendererRegression, ApplicationRebindsRendererBeforeFallibleInitialization) {
    MainThreadDispatcher dispatcher;
    auto first = std::make_shared<ThreadedRenderer>(renderer, dispatcher);
    auto second = std::make_shared<ThreadedRenderer>(renderer, dispatcher);
    class BindingApplication final : public Application {
    public:
        explicit BindingApplication(Logger& logger) : logger_(logger) {}

        Logger& logger() const override {
            return logger_;
        }
        Renderer const* initialized = nullptr;
        bool fail = false;
    private:
        std::expected<void, StarException> render_init_() override {
            initialized = renderer().get();
            if (fail)
                return std::unexpected(StarException("renderer binding failure"));
            return {};
        }

        Logger& logger_;
    } application(logger);

    ASSERT_TRUE(application.initialize_renderer(first));
    EXPECT_EQ(application.initialized, first.get());
    std::weak_ptr<Renderer> previous = first;
    first.reset();

    application.fail = true;
    auto result = application.initialize_renderer(second);
    ASSERT_FALSE(result);
    EXPECT_NE(result.error().what().find("renderer binding failure"), std::string::npos);
    EXPECT_EQ(application.initialized, second.get());
    EXPECT_EQ(application.renderer(), second);
    EXPECT_TRUE(previous.expired());
}

class TileTestAssets {
public:
    TileTestAssets() {
        RandomService random(0);
        directory_ = checked(File::temporary_directory(random));
        overlay_ = File::relative_to(directory_, "assets");
        checked(File::create_directory(overlay_));
        write_asset("preload.config", "[]");
        write_asset("metamaterials.config", "[]");
        write_asset("client.config", R"({"defaultFootstepSound":""})");
        write_asset("rendering.config", R"({
      "backgroundLayerColor":[255,255,255,255], "foregroundLayerColor":[255,255,255,255],
      "liquidDrawLevels":[0,1], "chunkCacheTimeout":600000, "textureTimeout":600000
    })");
        write_asset("liquids.config", R"({
      "liquidEngineParameters":{
        "lateralMoveFactor":0, "spreadOverfillUpFactor":0, "spreadOverfillLateralFactor":0,
        "spreadOverfillDownFactor":0, "pressureEqualizeFactor":0, "pressureMoveFactor":0,
        "maximumPressureLevelImbalance":0, "minimumLivenPressureChange":0,
        "minimumLivenLevelChange":0, "minimumLiquidLevel":0, "interactTransformationLevel":0
      }, "backgroundDrain":0
    })");
    }

    ~TileTestAssets() {
        checked(File::remove_all(directory_));
    }

    void write_asset(std::string_view name, std::string_view text) const {
        checked(File::write_file(String(text), File::relative_to(overlay_, name)));
    }

    void write_effect(std::string_view name, std::string_view text) const {
        auto path = File::relative_to(overlay_, "rendering/effects/" + std::string(name));
        checked(File::create_directories(File::dir_name(path)));
        checked(File::write_file(String(text), path));
    }

    String const& directory() const {
        return overlay_;
    }

    void write_png(Logger& logger, std::string_view name, Image const& image) const {
        Buffer png;
        checked(image.write_png(logger, png));
        checked(File::write_file(png.take_data(), File::relative_to(overlay_, name)));
    }

    void install_font() const {
        write_asset("interface.config",
                    R"({"font":{"defaultFont":"mono","fallbackFont":"","emojiFont":""}})");
        checked(File::copy(STAR_BUNDLED_FONTS "/font/spacemono/spacemono.woff2",
                           File::relative_to(overlay_, "mono.woff2")));
    }

    auto open_root(ResourceBudget budget = {}, String const& base = {}) const {
        Root::Settings settings{};
        if (!base.empty())
            settings.assetSources.push_back(base);
        settings.assetSources.push_back(overlay_);
        settings.assetsSettings.budget = budget;
        settings.assetsSettings.assetTimeToLive = 600;
        settings.assetsSettings.allowRemoteAssets = false;
        settings.defaultConfiguration = JsonObject{};
        settings.storageDirectory = File::relative_to(directory_, "storage");
        settings.logLevel = LogLevel::Error;
        return checked(Root::create(std::move(settings)));
    }
private:
    String directory_;
    String overlay_;
};

TEST_F(VulkanRendererRegression, ShaderFallbackUsesUnshadowedStagesAndLibraries) {
    TileTestAssets base, mod;
    base.write_asset("_metadata", std::format(R"({{"name":"asterbound_base","version":"{}"}})",
                                              BUNDLED_ASSETS_VERSION));
    mod.write_asset("_metadata", R"({"name":"legacy_fx"})");
    for (auto file :
         {"world.config", "vulkan/world.vert", "vulkan/world.frag", "vulkan/surface_receiver.glsl"})
        base.write_effect(file, bundled_shader(String(std::string_view(file))).utf8());
    mod.write_effect("world.frag", "#version 140\nvoid main(){}");
    mod.write_effect("vulkan/world.vert", "shadowed vertex");
    mod.write_effect("vulkan/surface_receiver.glsl", "shadowed library");
    auto root = mod.open_root({}, base.directory());
    auto assets = checked(root->assets());
    auto config =
        json(R"({"frameBuffers":{"main":{},"waterReflection":{},"waterSpriteOcclusion":{}}})");
    checked(renderer->load_config(config));
    auto buffers = checked(config.get("frameBuffers"));
    EffectLoader strict(*assets, *renderer, logger, buffers, true);
    auto failure = strict.load_core("world");
    ASSERT_FALSE(failure);
    EXPECT_TRUE(failure.error().is<ShaderIncompatible>());
    EXPECT_NE(failure.error().what().find("legacy_fx"), std::string::npos);
    EXPECT_NE(failure.error().what().find("world.frag"), std::string::npos);
    EffectLoader loader(*assets, *renderer, logger, buffers, false);
    checked(loader.load_core("world", "", "", true));
    checked(loader.load_core("worldReflection", "world", "waterReflection", true));
    EXPECT_TRUE(loader.degraded());
    EXPECT_TRUE(renderer->can_cull_surface_passes(false));
    EXPECT_TRUE(checked(renderer->switch_effect_config("worldReflection")));
    EXPECT_TRUE(checked(renderer->switch_effect_config("world")));

    mod.write_effect("world.config", R"({"effectShaders":{"fragment":"world.frag"},
        "effectParameters":{"invalid":{"uniform":"data[3]"}}})");
    checked(root->hot_reload());
    auto replaced = checked(root->assets());
    EffectLoader overrideLoader(*replaced, *renderer, logger, buffers, false);
    checked(overrideLoader.load_core("world"));
    EXPECT_TRUE(overrideLoader.degraded());
    base.write_effect("vulkan/world.vert", "damaged bundled vertex");
    checked(root->hot_reload());
    auto damaged = checked(root->assets());
    EffectLoader broken(*damaged, *renderer, logger, buffers, false);
    EXPECT_FALSE(broken.load_core("world"));
}

TEST_F(VulkanRendererRegression, SurfaceReconfigurationPreservesLiveGradingUntilAssetReload) {
    auto grading = json(R"({"effectParameters":{"gain":{
        "type":"float","uniform":"gain","default":0.25,"scriptable":true}}})");
    auto install = [&](bool retain) {
        checked(renderer->load_config(retain ? json(R"({"frameBuffers":{"mask":{}},
                                                       "retainScriptableValues":true})")
                                             : json(R"({"frameBuffers":{}})")));
        effect("grade", grading, "outColor = vec4(gain, 0.0, 0.0, 1.0);");
    };
    auto draw = [&](unsigned red) {
        checked(renderer->start_frame());
        select("grade");
        quad(WIDTH, HEIGHT);
        expect_pixel(pixels(), WIDTH, WIDTH / 2, HEIGHT / 2,
                     {static_cast<std::uint8_t>(red), 0, 0, 255});
    };
    install(false);
    checked(renderer->set_effect_scriptable_parameter("grade", "gain", 0.75f));
    install(true);
    draw(191);
    install(false);
    draw(64);
}

TEST_F(VulkanRendererRegression, ShaderFallbackIsolatesDependentLayersAndRetriesOnReload) {
    TileTestAssets mod;
    mod.write_effect("pass.vert", gVkVertex);
    mod.write_effect("pass.frag",
                     "#version 450\nlayout(location=0) out vec4 c;void main(){c=vec4(1);}");
    constexpr auto VALID = R"({"frameBuffer":"first",
        "effectParameters":{"amount":{"uniform":"amount","type":"float","scriptable":true,"default":1.0}},
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})";
    mod.write_effect("source.config",
                     R"({"frameBuffer":"first","effectShaders":{"vertex":"legacy.vert"}})");
    mod.write_effect("middle.config", R"({"frameBuffer":"next","blitFrameBuffer":"first",
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})");
    mod.write_effect("final.config", R"({"frameBuffer":"main",
        "frameBufferTextures":[{"framebuffer":"next","texture":"scene"}],
        "effectTextures":{"scene":{"textureUniform":"scene"}},
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})");
    mod.write_effect("independent.config", R"({"frameBuffer":"main","blitFrameBuffer":"main",
        "effectShadersVulkan":{"vertex":"pass.vert","fragment":"pass.frag"}})");
    mod.write_effect("bad.config", R"({"effectShadersVulkan":{"vertex":"pass.vert",
        "fragment":"#version 450\nnot valid GLSL"}})");
    auto root = mod.open_root();
    auto config = json(R"({"frameBuffers":{"main":{},"first":{},"next":{}}})");
    auto buffers = checked(config.get("frameBuffers"));
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    auto reload = [&](bool expected) {
        auto assets = checked(root->assets());
        checked(frontend.load_config(config));
        EffectLoader loader(*assets, frontend, logger, buffers, false);
        EXPECT_EQ(checked(loader.load_layer({"source"}, "producer")), expected);
        EXPECT_EQ(checked(loader.load_layer({"middle"}, "blit")), expected);
        EXPECT_EQ(checked(loader.load_layer({"final"}, "composite")), expected);
        EXPECT_TRUE(checked(loader.load_layer({"independent"}, "unrelated")));
        EXPECT_EQ(loader.degraded(), !expected);
        EXPECT_EQ(checked(frontend.switch_effect_config("final")), expected);
        EXPECT_EQ(frontend.get_effect_scriptable_parameter("source", "amount").has_value(),
                  expected);
        EXPECT_TRUE(checked(frontend.switch_effect_config("independent")));
        EXPECT_FALSE(checked(loader.load_layer({"bad", "source"}, "broken chain")));
        EXPECT_FALSE(checked(loader.load_layer({"middle"}, "lost producer")));
        EXPECT_TRUE(checked(loader.load_layer({"independent"}, "still available")));
    };
    reload(false);
    mod.write_effect("source.config", VALID);
    checked(root->hot_reload());
    reload(true);
    mod.write_effect("source.config", R"({"frameBuffer":"first","effectShaders":{}})");
    checked(root->hot_reload());
    reload(false);
}

TEST_F(VulkanRendererRegression, AssetTextureAliasesExpireTogetherAndReloadBeforeCleanup) {
    TileTestAssets assets;
    assets.write_png(logger, "sprite.png", Image::filled({4, 4}, Vec4B::filled(255)));
    assets.write_asset("sprite.frames", R"({
        "frameList":{"target":[0,0,4,4]}, "aliases":{"alias":"target"}
    })");
    auto root = assets.open_root();
    AssetTextureGroup group(*root, checked(renderer->create_texture_group()));
    EXPECT_EQ(checked(group.texture_timeout()), 600000);
    AssetPath target("/sprite.png:target");
    AssetPath alias("/sprite.png:alias");
    auto first = checked(group.load_texture(target));
    EXPECT_EQ(checked(group.load_texture(alias)), first);
    EXPECT_EQ(checked(group.try_texture(alias)), first);
    EXPECT_FALSE(group.cleanup(600000));
    EXPECT_EQ(checked(group.load_texture(target)), first);

    // A submitted draw can still own the old texture after the last path expires.
    EXPECT_FALSE(group.cleanup(0));
    auto second = checked(group.load_texture(alias));
    EXPECT_NE(second, first);
    EXPECT_EQ(checked(group.load_texture(target)), second);

    assets.write_asset("sprite.frames", R"({
        "frameList":{"target":[0,0,2,3]}, "aliases":{"alias":"target"}
    })");
    auto const revision = group.revision();
    {
        auto binding = root->content().pin();
        checked(root->hot_reload());
        EXPECT_EQ(group.revision(), revision);
        EXPECT_FALSE(group.cleanup(600000));
        EXPECT_EQ(checked(group.load_texture(target)), second);
    }
    EXPECT_NE(group.revision(), revision);
    auto replacement = checked(group.load_texture(target));
    EXPECT_EQ(replacement->size(), Vec2U(2, 3));
    EXPECT_EQ(second->size(), Vec2U(4, 4));
    EXPECT_TRUE(group.cleanup(600000));
    EXPECT_FALSE(group.cleanup(600000));
    EXPECT_EQ(checked(group.load_texture(alias)), replacement);
    EXPECT_FALSE(group.cleanup(-1));
    EXPECT_NE(checked(group.load_texture(target)), replacement);

    assets.write_asset("rendering.config", R"({"textureTimeout":false})");
    checked(root->hot_reload());
    EXPECT_FALSE(group.texture_timeout());
    EXPECT_FALSE(group.texture_timeout());
    assets.write_asset("rendering.config", R"({"textureTimeout":0})");
    checked(root->hot_reload());
    EXPECT_EQ(checked(group.texture_timeout()), 0);
}

TEST_F(VulkanRendererRegression, TextureBudgetCountsAliasesAndKeepsSubmittedPixels) {
    TileTestAssets assets;
    assets.write_png(logger, "sprite.png", Image::filled({4, 4}, {255, 0, 0, 255}));
    assets.write_asset("sprite.frames", R"({
        "frameList":{"target":[0,0,4,4]}, "aliases":{"alias":"target"}
    })");
    assets.write_png(logger, "other.png", Image::filled({4, 4}, {0, 255, 0, 255}));
    ResourceBudget budget;
    budget.textureBytes = 4 * 4 * 4;
    budget.atlasBytes = 16 * 16 * 4;  // One occupied cell, even for a 4x4 sprite.
    auto root = assets.open_root(budget);
    auto ledger = root->resource_ledger();
    checked(renderer->set_resource_budget(root->resource_budget(), ledger));
    AssetTextureGroup group(*root, checked(renderer->create_texture_group()));
    AssetPath target("/sprite.png:target");
    AssetPath alias("/sprite.png:alias");
    AssetPath other("/other.png");
    checked(renderer->start_frame());
    auto first = checked(group.load_texture(target));
    EXPECT_EQ(first, checked(group.load_texture(alias)));
    EXPECT_EQ(ledger->usage().textureBytes, budget.textureBytes);
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    auto second = checked(group.load_texture(other));
    EXPECT_EQ(ledger->usage().textureBytes, 2 * budget.textureBytes);
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    EXPECT_EQ(checked(group.load_texture(alias)), first);
    renderer->render(RenderQuad(first, RectF(0, 0, 8, 8)));
    renderer->render(RenderQuad(second, RectF(8, 0, 16, 8)));
    EXPECT_FALSE(group.cleanup(600000));
    EXPECT_EQ(ledger->usage().textureBytes, budget.textureBytes);
    EXPECT_EQ(ledger->usage().evictions, 1u);
    EXPECT_EQ(checked(group.load_texture(alias)), first);
    EXPECT_NE(checked(group.load_texture(other)), second);
    {
        AssetTextureGroup neighbor(*root, checked(renderer->create_texture_group()));
        auto independent = checked(neighbor.load_texture(other));
        EXPECT_NE(independent, second);
        EXPECT_FALSE(group.cleanup(600000));
        EXPECT_EQ(ledger->usage().textureBytes, budget.textureBytes);
        EXPECT_EQ(checked(neighbor.load_texture(other)), independent);
    }
    EXPECT_EQ(ledger->usage().textureBytes, 0u);
    first.reset();
    second.reset();
    auto frame = pixels();
    expect_pixel(frame, WIDTH, 4, 4, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 12, 4, {0, 255, 0, 255});
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    for (unsigned i = 0; i < 2; ++i) {
        checked(renderer->start_frame());
        static_cast<void>(pixels());
    }
    // The still-live group needs no idle page after the final frame pin retires.
    EXPECT_EQ(ledger->usage().atlasBytes, 0u);
}

TEST_F(VulkanRendererRegression, ThreadedGlyphBudgetEvictsColdGlyphsBeforeCommandConsumption) {
    TileTestAssets assets;
    auto library = checked(FontLibrary::create());
    auto face =
        checked(Font::load(library, String(STAR_BUNDLED_FONTS "/font/spacemono/spacemono.woff2")));
    checked(face->set_pixel_size(24));
    ResourceBudget budget;
    budget.glyphBytes = texture_payload_bytes(checked(face->render(U'A')).image);
    budget.atlasBytes = 32 * 32 * 4;
    auto root = assets.open_root(budget);
    auto ledger = root->resource_ledger();
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    auto configured = std::async(std::launch::async, [&] {
        return threaded.set_resource_budget(root->resource_budget(), ledger);
    });
    while (configured.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        dispatcher.drain();
        std::this_thread::yield();
    }
    checked(configured.get());

    checked(threaded.start_frame());
    {
        FontTextureGroup group(*root, checked(threaded.create_texture_group()));
        FontTextureGroup::FontSet fonts;
        checked(fonts.insert_or_assign("mono", face));
        checked(group.replace_fonts(std::move(fonts), "mono", "", ""));
        auto glyph = [&](char32_t c) { return checked(group.glyph_texture(c, 24)).get().texture; };
        auto a = glyph(U'A');
        auto b = glyph(U'B');
        EXPECT_GT(ledger->usage().glyphBytes, budget.glyphBytes);
        EXPECT_EQ(a, glyph(U'A'));
        group.cleanup(600000);
        EXPECT_EQ(ledger->usage().glyphBytes, budget.glyphBytes);
        EXPECT_EQ(a, glyph(U'A'));
        EXPECT_NE(b, glyph(U'B'));
        threaded.render(RenderQuad(a, Vec2F(8, 8)));
        threaded.render(RenderQuad(b, Vec2F(56, 8)));
    }
    EXPECT_EQ(ledger->usage().glyphBytes, 0u);
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    EXPECT_EQ(ledger->usage().atlasBytes, budget.atlasBytes);
    for (auto left : {0u, WIDTH / 2}) {
        bool visible = false;
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = left; x < left + WIDTH / 2; ++x)
                visible |= frame[y * WIDTH + x][0] != 0;
        EXPECT_TRUE(visible);
    }
    checked(threaded.release_resources());
}

TEST_F(VulkanRendererRegression, FenceRetirementIsBoundedAndShutdownDrainsBacklog) {
    auto ledger = std::make_shared<ResourceLedger>();
    ResourceBudget budget;
    budget.retirePerFrame = 1;
    budget.textureBytes = 0;
    checked(renderer->set_resource_budget(budget, ledger));
    checked(renderer->start_frame());
    auto image = Image::filled({2, 2}, {255, 0, 0, 255});
    for (unsigned i = 0; i != 4; ++i)
        renderer->render(RenderQuad(checked(renderer->create_texture(image)), Vec2F(4 * i, 0)));
    auto before = ledger->usage();
    EXPECT_EQ(before.textureBytes, 4 * image.size_bytes());
    auto present = [&] {
        checked(renderer->finish_frame());
        ImDrawData empty;
        EXPECT_TRUE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    };
    present();
    // Submitting and preparing the other slot do not retire the first slot's pins.
    checked(renderer->start_frame());
    EXPECT_EQ(ledger->usage().textureBytes, before.textureBytes);
    EXPECT_EQ(ledger->usage().pendingRetirements, 0u);
    present();
    auto baseline = ledger->usage().retired;
    for (unsigned retired = 1; retired <= 2; ++retired) {
        checked(renderer->start_frame());
        auto usage = ledger->usage();
        EXPECT_EQ(usage.retired, baseline + retired);
        EXPECT_EQ(usage.pendingRetirements, 4 - retired);
        EXPECT_EQ(usage.textureBytes, (4 - retired) * image.size_bytes());
        present();
    }
    auto external = checked(renderer->create_texture(image));
    renderer.reset();
    EXPECT_EQ(ledger->usage().pendingRetirements, 0u);
    EXPECT_EQ(ledger->usage().textureBytes, image.size_bytes());
    EXPECT_NE(vk.device, VK_NULL_HANDLE);
    external.reset();
    EXPECT_EQ(ledger->usage().textureBytes, 0u);
    EXPECT_EQ(vk.device, VK_NULL_HANDLE);
}

class TileDirectiveRegression : public VulkanRendererRegression {
    void TestBody() override {
        TileTestAssets assets;
        assets.write_asset("directive.material", R"({
      "materialId":1, "materialName":"directive", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/directive.config",
      "renderParameters":{"colorDirectives":["?setcolor=ff0000","?setcolor=00ff00"]}
    })");
        assets.write_asset("directive.matmod", R"({
      "modId":1, "modName":"directive",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/directive.config",
      "renderParameters":{"colorDirectives":["?setcolor=0000ff","?setcolor=ffff00"],
                          "matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[4,0]]]}]]]}
    })");
        // Both slots sample exactly the same atlas rectangle. The material and
        // mod occupy opposite halves so that neither can hide the other's pixels.
        assets.write_asset("directive.config", R"({
      "texture":"/directive.png", "multiColored":true, "colorVariants":2,
      "representativePiece":"half", "rules":{},
      "pieces":{"half":{"textureSize":[4,8],"texturePosition":[0,0],"colorStride":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[0,0]]]}]]]
    })");
        assets.write_png(logger, "directive.png", Image::filled({4, 8}, {255, 255, 255, 255}));
        auto root = assets.open_root();

        WorldRenderData data;
        data.geometry = WorldGeometry(128, 128);
        data.tileMinPosition = {0, 0};
        checked(data.tiles.set_size({48, 48}));
        RenderTile emptyTile{};
        emptyTile.foreground = emptyTile.background = EMPTY_MATERIAL_ID;
        emptyTile.foregroundMod = emptyTile.backgroundMod = NO_MOD_ID;
        for (unsigned x = 0; x != 48; ++x)
            for (unsigned y = 0; y != 48; ++y)
                data.tiles(x, y) = emptyTile;
        auto& tile = data.tiles(24, 24);
        tile.foreground = 1;
        tile.foregroundMod = 1;

        WorldCamera camera;
        camera.set_world_geometry(data.geometry);
        camera.set_screen_size({WIDTH, HEIGHT});
        camera.set_center_world_position({24, 24}, true);
        auto materialPixel = camera.world_to_screen({24.25f, 24.5f});
        auto modPixel = camera.world_to_screen({24.75f, 24.5f});
        std::array const expectedMaterial{Pixel{255, 0, 0, 255}, Pixel{0, 255, 0, 255}};
        std::array const expectedMod{Pixel{0, 0, 255, 255}, Pixel{255, 255, 0, 255}};
        auto draw = [&](TilePainter& painter, unsigned slot, std::string const& phase) {
            auto location = std::source_location::current();
            testing::ScopedTrace trace(location.file_name(), location.line(), phase);
            tile.foregroundColorVariant = static_cast<MaterialColorVariant>(slot);
            checked(renderer->start_frame());
            select("internal");
            checked(painter.setup(camera, data));
            checked(painter.render_foreground(TilePainter::tile_transformation(camera)));
            auto frame = pixels();
            auto materialX = static_cast<unsigned>(materialPixel.x());
            auto modX = static_cast<unsigned>(modPixel.x());
            auto y = static_cast<unsigned>(materialPixel.y());
            auto const& material = frame[y * WIDTH + materialX];
            auto const& mod = frame[y * WIDTH + modX];
            RecordProperty(phase, std::format("{:02x}{:02x}{:02x}/{:02x}{:02x}{:02x}", material[0],
                                              material[1], material[2], mod[0], mod[1], mod[2]));
            expect_pixel(frame, WIDTH, materialX, y, expectedMaterial[slot], 0);
            expect_pixel(frame, WIDTH, modX, y, expectedMod[slot], 0);
            painter.cleanup();
        };

        for (unsigned first : {0u, 1u}) {
            auto order = first == 0 ? std::string("ab_") : std::string("ba_");
            auto second = 1 - first;
            auto painter = checked(TilePainter::create(*root, renderer));
            draw(*painter, first, order + "cold");
            draw(*painter, second, order + "switched");
            draw(*painter, second, order + "warm");
            draw(*painter, first, order + "returned");
            auto fresh = checked(TilePainter::create(*root, renderer));
            draw(*fresh, second, order + "fresh");
        }
    }
};

auto const TILE_DIRECTIVE_REGISTRATION = [] {
    auto location = std::source_location::current();
    return testing::RegisterTest("TileDirectiveRegression", "TileDirectiveSlotsAreIndependent",
                                 nullptr, nullptr, location.file_name(),
                                 static_cast<int>(location.line()), [] {
                                     return std::make_unique<TileDirectiveRegression>().release();
                                 });
}();

TEST_F(VulkanRendererRegression, TerrainChunkSeamPreservesTranslucentSubmissionOrder) {
    TileTestAssets assets;
    assets.write_asset("fringe.material", R"({
      "materialId":1, "materialName":"fringe", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/fringe.config", "renderParameters":{}
    })");
    assets.write_asset("fringe.config", R"({
      "texture":"/fringe.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]},
                "edge":{"textureSize":[8,8],"texturePosition":[8,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]],["edge",[8,0]]]}]]]
    })");
    auto atlas = Image::filled({16, 8}, {0, 255, 0, 128});
    checked(atlas.fill_rect({8, 0}, {8, 8}, Vec4B(255, 0, 0, 128)));
    assets.write_png(logger, "fringe.png", atlas);
    auto root = assets.open_root();

    WorldRenderData data;
    data.geometry = WorldGeometry(128, 128);
    data.tileMinPosition = {0, 0};
    checked(data.tiles.set_size({48, 48}));
    RenderTile empty{};
    empty.foreground = empty.background = EMPTY_MATERIAL_ID;
    empty.foregroundMod = empty.backgroundMod = NO_MOD_ID;
    data.tiles.fill(empty);
    // 13 -> 14 overlaps within one chunk; 15 -> 16 spans two chunks with equal z.
    for (auto x : {13, 14, 16})
        data.tiles(x, 8).foreground = 1;
    WorldCamera camera;
    camera.set_world_geometry(data.geometry);
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(1.0f);
    camera.set_center_world_position({16, 8}, true);
    auto draw = [&](TilePainter& painter, Mat3F const& transformation) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter.setup(camera, data));
        checked(painter.render_foreground(transformation));
        auto frame = pixels();
        painter.cleanup();
        return frame;
    };
    auto sample = [&](auto const& frame, float x) {
        auto p = camera.world_to_screen({x, 8.5f});
        return frame[static_cast<unsigned>(p.y()) * WIDTH + static_cast<unsigned>(p.x())];
    };
    auto painter = checked(TilePainter::create(*root, renderer));
    auto const transformation = TilePainter::tile_transformation(camera);
    auto before = draw(*painter, transformation);
    auto overlap = sample(before, 14.5f);
    ASSERT_GT(overlap[0], 0);
    ASSERT_GT(overlap[1], overlap[0]);  // Green body is drawn over the preceding red edge.
    ASSERT_NE(sample(before, 16.5f), overlap);

    data.tiles(15, 8).foreground = 1;  // Chunk zero's hash range starts at world x = -2.
    auto after = draw(*painter, transformation);
    EXPECT_EQ(sample(after, 16.5f), overlap);
    auto fresh = checked(TilePainter::create(*root, renderer));
    EXPECT_EQ(after, draw(*fresh, transformation));

    // Widen only the preparation range. A changed seam in the middle of a
    // multi-batch snapshot must invalidate the same chunks as a narrow frame.
    camera.set_screen_size({1024, 768});
    camera.set_center_world_position({16, 8}, true);
    data.tiles(15, 8).foreground = EMPTY_MATERIAL_ID;
    EXPECT_EQ(before, draw(*painter, transformation));
    data.tiles(15, 8).foreground = 1;
    EXPECT_EQ(after, draw(*painter, transformation));
    camera.set_screen_size({WIDTH, HEIGHT});

    // Across the world seam at fractional zoom, compare the actual drawn pixels
    // against the old translate/scale/translate sequence and require a visible tile.
    data.tileMinPosition = {-16, 0};
    data.tiles.fill(empty);
    data.tiles(15, 8).foreground = 1;  // Wrapped world tile -1.
    camera.set_pixel_ratio(1.3f);
    camera.set_center_world_position({0.25f, 8}, true);
    auto const tileMin = Vec2F(camera.world_tile_rect().min());
    auto const screenMin = camera.world_screen_rect().min();
    float const scale = TILE_PIXELS * camera.pixel_ratio();
    auto previous = Mat3F::identity();
    previous.translate(-tileMin);
    previous.scale(scale);
    previous.translate((tileMin - screenMin) * scale);
    auto panned = draw(*painter, TilePainter::tile_transformation(camera));
    EXPECT_GT(sample(panned, -0.5f)[1], 0);
    EXPECT_EQ(panned, draw(*painter, previous));

    // Both pieces use the same image. A zero retention budget must still
    // allow the draw and release both the cached upload and its chunk pins.
    fresh.reset();
    painter.reset();
    root.reset();
    ResourceBudget budget;
    budget.textureBytes = 0;
    auto uncachedRoot = assets.open_root(budget);
    auto uncached = checked(TilePainter::create(*uncachedRoot, renderer));
    auto ledger = uncachedRoot->resource_ledger();
    for (unsigned i = 0; i < 2; ++i) {
        checked(renderer->start_frame());
        select("internal");
        checked(uncached->setup(camera, data));
        EXPECT_EQ(ledger->usage().textureBytes, atlas.size_bytes());
        checked(uncached->render_foreground(previous));
        uncached->cleanup();
        EXPECT_EQ(ledger->usage().textureBytes, 0u);
        EXPECT_EQ(panned, pixels());
    }
}

TEST_F(VulkanRendererRegression, TerrainChunkVariantsFollowWorldWidthAcrossSeam) {
    TileTestAssets assets;
    assets.write_asset("variants.material", R"({
      "materialId":1, "materialName":"variants", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/variants.config", "renderParameters":{}
    })");
    assets.write_asset("variants.matmod", R"({
      "modId":1, "modName":"variants",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/variants.config",
      "renderParameters":{"matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[4,0]]]}]]]}
    })");
    assets.write_asset("variants.config", R"({
      "texture":"/variants.png", "representativePiece":"half", "rules":{},
      "pieces":{"half":{"textureSize":[4,8],"texturePosition":[0,0],
                        "variants":2,"variantStride":[4,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["half",[0,0]]]}]]]
    })");
    auto atlas = Image::filled({8, 8}, {255, 0, 0, 255});
    checked(atlas.fill_rect({4, 0}, {4, 8}, Vec4B(0, 255, 0, 255)));
    assets.write_png(logger, "variants.png", atlas);
    assets.write_asset("seam.liquid", R"({
      "liquidId":1, "name":"seam", "tickDelta":1, "texture":"/seam.png",
      "color":[0,0,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0
    })");
    assets.write_png(logger, "seam.png", Image::filled({8, 8}, {255, 255, 255, 255}));
    auto root = assets.open_root();

    WorldRenderData data;
    data.tileMinPosition = {-24, 0};
    checked(data.tiles.set_size({48, 24}));
    RenderTile empty{};
    empty.foreground = empty.background = EMPTY_MATERIAL_ID;
    empty.foregroundMod = empty.backgroundMod = NO_MOD_ID;
    data.tiles.fill(empty);
    auto tile = [&](int x, int y) -> RenderTile& {
        return data.tiles(static_cast<unsigned>(x - data.tileMinPosition.x()),
                          static_cast<unsigned>(y - data.tileMinPosition.y()));
    };
    for (int x = -5; x < 0; ++x) {
        for (int y = 6; y < 10; ++y) {
            tile(x, y).foreground = 1;
            tile(x, y).foregroundMod = 1;
        }
    }
    tile(3, 8).liquidId = 1;
    tile(3, 8).liquidLevel = 255;

    WorldCamera camera;
    camera.set_screen_size({WIDTH, HEIGHT});
    auto setWidth = [&](unsigned width) {
        data.geometry = WorldGeometry(width, 128);
        camera.set_world_geometry(data.geometry);
        camera.set_center_world_position({0, 8}, true);
    };
    auto draw = [&](TilePainter& painter, bool prepare = true) {
        checked(renderer->start_frame());
        select("internal");
        if (prepare)
            checked(painter.setup(camera, data));
        auto const transform = TilePainter::tile_transformation(camera);
        checked(painter.render_liquid(transform));
        checked(painter.render_foreground(transform));
        return pixels();
    };
    auto sample = [&](std::vector<Pixel> const& frame, Vec2F position) {
        auto p = camera.world_to_screen(position);
        return frame[static_cast<unsigned>(p.y()) * WIDTH + static_cast<unsigned>(p.x())];
    };

    auto reused = checked(TilePainter::create(*root, renderer));
    setWidth(128);
    auto narrow = draw(*reused);
    setWidth(160);
    tile(1, 8).foreground = 2;  // No such material in the fixture.
    EXPECT_FALSE(reused->setup(camera, data));
    EXPECT_EQ(narrow, draw(*reused, false));
    tile(1, 8).foreground = EMPTY_MATERIAL_ID;
    reused->cleanup();

    // The chunk indices and sampled tile bytes are unchanged. Only wrapping the
    // negative tile X for the random variant gives a different input.
    auto fresh = checked(TilePainter::create(*root, renderer));
    auto wide = draw(*fresh);
    for (float offset : {0.25f, 0.75f}) {  // Independent material and mod halves.
        SCOPED_TRACE(offset);
        bool changed = false;
        for (int x = -5; x < 0; ++x) {
            for (int y = 6; y < 10; ++y) {
                Vec2F position{x + offset, y + 0.5f};
                auto before = sample(narrow, position);
                auto after = sample(wide, position);
                EXPECT_TRUE((before[0] == 255 && before[1] == 0) ||
                            (before[0] == 0 && before[1] == 255));
                EXPECT_TRUE((after[0] == 255 && after[1] == 0) ||
                            (after[0] == 0 && after[1] == 255));
                changed |= before != after;
            }
        }
        ASSERT_TRUE(changed);
    }
    EXPECT_EQ(sample(narrow, {3.5f, 8.5f}), (Pixel{0, 0, 255, 255}));
    EXPECT_EQ(sample(wide, {3.5f, 8.5f}), sample(narrow, {3.5f, 8.5f}));
    EXPECT_EQ(wide, draw(*reused));
    reused->cleanup();
    EXPECT_EQ(wide, draw(*reused));
    reused->cleanup();
    setWidth(128);
    EXPECT_EQ(narrow, draw(*reused));

    // Keep every tile byte and chunk index unchanged. Replace the atlas and
    // liquid definition, including the opt-in used by a later surface pass.
    auto old = root->content().capture();
    assets.write_png(logger, "variants.png", Image::filled({8, 8}, {255, 255, 255, 255}));
    assets.write_asset("seam.liquid", R"({
      "liquidId":1, "name":"seam", "tickDelta":1, "texture":"/seam.png",
      "color":[255,0,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"reflectivity":1}
    })");
    assets.write_asset("rendering.config", R"({
      "backgroundLayerColor":[255,255,255,255], "foregroundLayerColor":[0,255,255,255],
      "liquidDrawLevels":[0,1], "chunkCacheTimeout":600000, "textureTimeout":600000
    })");
    checked(root->hot_reload());
    auto surface = [&] {
        checked(reused->prepare_surface_maps(camera, data, true, true));
        return reused->has_surface_water();
    };
    EXPECT_FALSE(surface());
    tile(1, 8).foreground = 2;
    EXPECT_FALSE(reused->setup(camera, data));
    tile(1, 8).foreground = EMPTY_MATERIAL_ID;
    EXPECT_FALSE(surface());
    EXPECT_EQ(draw(*reused, false), narrow);
    auto replaced = draw(*reused);
    EXPECT_EQ(sample(replaced, {-1.75f, 8.5f}), (Pixel{0, 255, 255, 255}));
    EXPECT_EQ(sample(replaced, {-1.25f, 8.5f}), (Pixel{0, 255, 255, 255}));
    EXPECT_EQ(sample(replaced, {3.5f, 8.5f}), (Pixel{255, 0, 255, 255}));
    EXPECT_TRUE(surface());
    {
        auto binding = old.bind();
        EXPECT_EQ(draw(*reused), narrow);
        EXPECT_FALSE(surface());
    }
    EXPECT_EQ(draw(*reused), replaced);
    EXPECT_TRUE(surface());
}

TEST_F(VulkanRendererRegression, ParallaxTilesPreserveFrameZeroGeometryAndRetryTextures) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    auto writePng = [&](String const& name, Image const& image) {
        Buffer buffer;
        checked(image.write_png(logger, buffer));
        checked(File::write_file(buffer.take_data(), File::relative_to(overlay, name)));
    };
    writeAsset("preload.config", "[]");
    writeAsset("parallax_base.frames",
               R"({"frameList":{"0":[0,4,16,20],"2":[16,0,40,20]},"aliases":{"1":"0"}})");
    writeAsset("parallax_overlay.frames",
               R"({"frameList":{"2":[0,0,16,16]},"aliases":{"0":"2","1":"2"}})");
    auto base = Image::filled({40, 20}, {0, 255, 255, 255});
    checked(base.fill_rect({16, 0}, {8, 8}, Vec4B(255, 0, 0, 255)));
    checked(base.fill_rect({24, 0}, {16, 8}, Vec4B(0, 255, 0, 255)));
    checked(base.fill_rect({16, 8}, {8, 12}, Vec4B(255, 255, 0, 255)));
    checked(base.fill_rect({24, 8}, {16, 12}, Vec4B(255, 0, 255, 255)));
    writePng("parallax_base.png", base);
    writePng("parallax_overlay.png", Image::filled({16, 16}, {0, 0, 255, 128}));

    Root::Settings settings{};
    settings.assetSources = {overlay};
    settings.assetsSettings.workerPoolSize = 0;  // Keep first presentation cold deterministically.
    settings.assetsSettings.assetTimeToLive = 600;
    settings.assetsSettings.allowRemoteAssets = false;
    settings.defaultConfiguration = JsonObject{};
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.logLevel = LogLevel::Error;
    auto root = checked(Root::create(std::move(settings)));
    auto assets = checked(root->assets());
    auto painter = checked(EnvironmentPainter::create(*root, renderer));

    WorldCamera camera;
    camera.set_screen_size({WIDTH, HEIGHT});
    SkyRenderData sky{};
    sky.dayLength = 120;
    ParallaxLayer layer;
    layer.textures = {"/parallax_base.png", "/parallax_overlay.png"};
    layer.frameNumber = 3;
    layer.frameOffset = -1;  // Epoch zero selects frame two, not frame zero.
    layer.animationCycle = 3;
    layer.parallaxValue = {1, 1};
    layer.repeat = {false, false};
    layer.unlit = true;
    std::array samples{ParallaxLayerSample{.layer = std::cref(layer),
                                           .alpha = 0.5f,
                                           .parallaxOffset = {},
                                           .speed = {},
                                           .sourceIndex = 0,
                                           .submissionOrder = 0}};
    auto draw = [&](Vec2F worldPosition = {}) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_parallax_layers(worldPosition, camera, samples, sky));
        return pixels();
    };
    Pixel const black{0, 0, 0, 255};
    expect_pixel(draw(), WIDTH, 50, 34, black);
    checked(assets->image(AssetPath("/parallax_base.png:2")));
    expect_pixel(draw(), WIDTH, 50, 34, {127, 0, 0, 255});
    checked(assets->image(AssetPath("/parallax_overlay.png:2")));
    auto stacked = draw();
    expect_pixel(stacked, WIDTH, 50, 34, {95, 0, 64, 255});
    expect_pixel(stacked, WIDTH, 58, 34, {0, 95, 64, 255});
    expect_pixel(stacked, WIDTH, 50, 43, {95, 95, 64, 255});
    expect_pixel(stacked, WIDTH, 64, 34, black);  // Frame two is wider than frame zero.
    expect_pixel(draw({100, 0}), WIDTH, 50, 34, black);
    expect_pixel(draw({0x1p32f, 0}), WIDTH, 50, 34,
                 black);  // Avoid an out-of-range tile index conversion.

    layer.repeat[0] = true;
    auto beforeSeam = draw({-0.25f, 0});
    auto afterSeam = draw({1.75f, 0});
    EXPECT_EQ(beforeSeam, afterSeam);  // One image period across the camera seam.
    expect_pixel(beforeSeam, WIDTH, 51, 34, {95, 0, 64, 255});

    layer.repeat = {false, true};
    layer.tileLimitTop = -8;
    auto fractionalTop = draw();
    expect_pixel(fractionalTop, WIDTH, 50, 33,
                 {95, 95, 64, 255});  // Clipped UV starts in the upper half.
    expect_pixel(fractionalTop, WIDTH, 50, 40, black);
    layer.tileLimitTop = -16;
    auto integerTop = draw();
    expect_pixel(integerTop, WIDTH, 50, 33, {95, 0, 64, 255});
    expect_pixel(integerTop, WIDTH, 50, 48, black);
    layer.tileLimitTop.reset();
    layer.tileLimitBottom = 8;
    auto fractionalBottom = draw();
    expect_pixel(fractionalBottom, WIDTH, 50, 23, black);
    expect_pixel(fractionalBottom, WIDTH, 50, 25, {95, 0, 64, 255});
    expect_pixel(fractionalBottom, WIDTH, 50, 31, {95, 0, 64, 255});
    expect_pixel(fractionalBottom, WIDTH, 50, 32, {95, 0, 64, 255});  // No double blending.
    expect_pixel(fractionalBottom, WIDTH, 50, 39, {95, 0, 64, 255});
    layer.tileLimitBottom = 0;  // Keep the complete row with y + 1 equal to the cutoff.
    auto integerBottom = draw();
    expect_pixel(integerBottom, WIDTH, 50, 14, black);
    expect_pixel(integerBottom, WIDTH, 50, 17, {95, 0, 64, 255});

    // Both limits cut the same negative-index row, leaving its middle four texels.
    samples.front().parallaxOffset[1] = -2;
    layer.tileLimitBottom = 8;
    layer.tileLimitTop = 4;
    auto strip = draw();
    expect_pixel(strip, WIDTH, 50, 23, black);
    expect_pixel(strip, WIDTH, 50, 24, {95, 0, 64, 255});
    expect_pixel(strip, WIDTH, 50, 27, {95, 95, 64, 255});
    expect_pixel(strip, WIDTH, 50, 28, black);
    layer.tileLimitTop = 12;
    EXPECT_EQ(draw(), std::vector<Pixel>(WIDTH * HEIGHT, black));

    layer.tileLimitBottom.reset();
    layer.tileLimitTop.reset();
    layer.repeat = {true, true};
    samples.front().parallaxOffset = {-2.25f, -3.75f};
    samples.front().speed = {-4, 2};
    sky.epochTime = 120;
    for (float zoom : {1.27f, 1.28f, 1.29f, 1.30f}) {
        SCOPED_TRACE(zoom);
        camera.set_pixel_ratio(zoom);
        auto nearby = draw();
        // The same fractional tile phase, many complete image periods away.
        EXPECT_EQ(draw({0x1p25f, -0x1p25f}), nearby);
        EXPECT_TRUE(std::ranges::all_of(nearby, [](Pixel const& p) {
            // One translucent overlay, including over the magenta quadrant.
            return (p[2] >= 63 && p[2] <= 65) || (p[2] >= 158 && p[2] <= 160);
        }));
    }

    camera.set_pixel_ratio(1);
    samples.front().parallaxOffset = {};
    samples.front().speed = {};
    sky.epochTime = 0;
    layer.repeat = {false, false};
    layer.textures = {"/parallax_base.png:2"};
    layer.frameOffset = 0;
    expect_pixel(draw(), WIDTH, 50, 34, {0, 127, 127, 255});
    layer.frameOffset = -1;
    expect_pixel(draw(), WIDTH, 50, 34, {127, 0, 0, 255});
    layer.frameOffset = 0;
    expect_pixel(draw(), WIDTH, 50, 34, {0, 127, 127, 255});
    layer.frameNumber = 1;  // Static paths retain the source's explicit subpath.
    expect_pixel(draw(), WIDTH, 50, 34, {127, 0, 0, 255});
    layer.directives = "?flipx";
    expect_pixel(draw(), WIDTH, 50, 34, {0, 127, 0, 255});
    layer.textures.front() = "/parallax_overlay.png";
    expect_pixel(draw(), WIDTH, 50, 34, {0, 0, 64, 255});
    expect_pixel(draw(), WIDTH, 66, 34, black);
    writePng("parallax_overlay.png", Image::filled({24, 16}, {255, 255, 0, 255}));
    checked(root->hot_reload());
    expect_pixel(draw(), WIDTH, 66, 34, {127, 127, 0, 255});
}

TEST_F(VulkanRendererRegression, SunRaysFollowDefinitionAndAnimateWithoutChangingPattern) {
    TileTestAssets fixture;
    fixture.write_png(logger, "sun.png", Image::filled({8, 8}, {0, 0, 0, 0}));
    auto root = fixture.open_root();
    root->presentation_random().seed(73);
    auto painter = checked(EnvironmentPainter::create(*root, renderer));
    auto blue = std::make_shared<SkyRenderDefinition>();
    blue->parameters.sunType = "cold";
    blue->settings = json(R"({"sun":{
        "image":"/sun.png","radius":0,"scale":0.25,"rayColor":[255,0,0],
        "dynamicImage":{"enabled":true,"rayColors":{"cold":[0,0,255]}}
    }})");
    SkyRenderData sky{};
    sky.type = SkyType::Atmospheric;
    sky.definition = blue;
    sky.topRectColor = Color::rgb(255, 255, 255);
    sky.mainSkyColor = Color::rgb(0, 0, 0);
    sky.dayLength = 1;
    sky.timeOfDay = 0.25f;
    sky.skyAlpha = 1;
    sky.dayLevel = 1;
    auto draw = [&](float pixelRatio = 1.0f) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_front_orbiters(pixelRatio, {WIDTH, HEIGHT}, sky));
        return pixels();
    };
    auto bright = draw();
    ASSERT_TRUE(std::ranges::any_of(bright, [](Pixel p) { return p[2] != 0; }));
    EXPECT_TRUE(std::ranges::all_of(bright, [](Pixel p) { return p[0] == 0 && p[1] == 0; }));

    sky.timeOfDay = 0.072f;
    auto dawn = draw();
    EXPECT_NE(dawn, bright);
    EXPECT_TRUE(std::ranges::equal(dawn, bright, [](Pixel a, Pixel b) { return a[2] <= b[2]; }));
    sky.timeOfDay = 0.25f;
    sky.skyAlpha = 0;
    std::vector<Pixel> const black(WIDTH * HEIGHT, Pixel{0, 0, 0, 255});
    EXPECT_EQ(draw(), black);
    sky.skyAlpha = 1;

    // An invalid replacement must not inherit the prior color or submit a partial ray.
    auto broken = std::make_shared<SkyRenderDefinition>();
    broken->settings = json(R"({"sun":{"image":"/sun.png","radius":0,"rayColor":[1,2]}})");
    sky.definition = broken;
    checked(renderer->start_frame());
    select("internal");
    EXPECT_FALSE(painter->render_front_orbiters(1.0f, {WIDTH, HEIGHT}, sky));
    EXPECT_EQ(pixels(), black);

    // A missing dynamic color falls back to red. Halving the scale and doubling the zoom
    // must reproduce the original pattern in the new channel.
    auto red = std::make_shared<SkyRenderDefinition>();
    red->parameters.sunType = "warm";
    red->settings = json(R"({"sun":{
        "image":"/sun.png","radius":0,"scale":0.125,"rayColor":[255,0,0],
        "dynamicImage":{"enabled":true,"rayColors":{"cold":[0,0,255]}}
    }})");
    sky.definition = red;
    auto fallback = draw(2.0f);
    EXPECT_TRUE(std::ranges::equal(fallback, bright, [](Pixel a, Pixel b) {
        return a[0] == b[2] && a[1] == 0 && a[2] == 0;
    }));
    sky.definition = blue;
    EXPECT_EQ(draw(), bright);
    painter->update(2.0f);
    EXPECT_NE(draw(), bright);
}

TEST_F(VulkanRendererRegression, PlanetHorizonWaitsForEveryHalfAndPreservesLayerOrder) {
    TileTestAssets fixture;
    fixture.write_png(logger, "west.png", Image::filled({16, 12}, {255, 0, 0, 255}));
    fixture.write_png(logger, "east.png", Image::filled({12, 12}, {0, 255, 0, 255}));
    fixture.write_png(logger, "westLight.png", Image::filled({8, 8}, {0, 0, 255, 128}));
    fixture.write_png(logger, "eastLight.png", Image::filled({6, 8}, {255, 0, 0, 128}));
    auto root = fixture.open_root();
    auto assets = checked(root->assets());
    auto painter = checked(EnvironmentPainter::create(*root, renderer));
    auto definition = std::make_shared<SkyRenderDefinition>();
    definition->settings = json(R"({"planetHorizon":{"scale":1}})");
    definition->parameters.horizonImages = {{"/west.png", "/east.png"},
                                            {"/westLight.png", "/eastLight.png"}};
    SkyRenderData sky{};
    sky.type = SkyType::Orbital;
    sky.definition = definition;
    sky.worldOffset = {4, -8};
    auto draw = [&] {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_planet_horizon(1.0f, {WIDTH, HEIGHT}, sky));
        return pixels();
    };

    // With zero asset workers, only explicitly resolved halves become available.
    checked(assets->image(AssetPath("/west.png")));
    checked(assets->image(AssetPath("/east.png")));
    checked(assets->image(AssetPath("/westLight.png")));
    Pixel const black{0, 0, 0, 255};
    EXPECT_EQ(draw(), std::vector<Pixel>(WIDTH * HEIGHT, black));
    checked(assets->image(AssetPath("/eastLight.png")));
    auto ready = draw();
    expect_pixel(ready, WIDTH, 27, 10, black);
    expect_pixel(ready, WIDTH, 28, 10, {255, 0, 0, 255});
    expect_pixel(ready, WIDTH, 43, 10, {127, 0, 128, 255});
    expect_pixel(ready, WIDTH, 44, 10, {128, 127, 0, 255});
    expect_pixel(ready, WIDTH, 55, 10, {0, 255, 0, 255});
    expect_pixel(ready, WIDTH, 56, 10, black);
    sky.worldRotation = std::numbers::pi_v<float> / 2;
    auto rotated = draw();
    expect_pixel(rotated, WIDTH, 41, 18, {0, 255, 0, 255});
    expect_pixel(rotated, WIDTH, 41, 10, {128, 127, 0, 255});
    expect_pixel(rotated, WIDTH, 46, 10, black);
    sky.worldRotation = 0;

    // A pending first half must not hide a later load error or submit any partial layer.
    auto broken = std::make_shared<SkyRenderDefinition>();
    broken->settings = definition->settings;
    broken->parameters.horizonImages = {{"/pending.png", "/east.png"},
                                        {"/westLight.png", "/broken.png"}};
    sky.definition = std::move(broken);
    ASSERT_FALSE(assets->image(AssetPath("/broken.png")));
    checked(renderer->start_frame());
    select("internal");
    EXPECT_FALSE(painter->render_planet_horizon(1.0f, {WIDTH, HEIGHT}, sky));
    EXPECT_EQ(pixels(), std::vector<Pixel>(WIDTH * HEIGHT, black));

    auto disabled = std::make_shared<SkyRenderDefinition>();
    disabled->settings = json(R"({"planetHorizon":{"scale":0}})");
    disabled->parameters.horizonImages = sky.definition->parameters.horizonImages;
    sky.definition = std::move(disabled);
    EXPECT_EQ(draw(), std::vector<Pixel>(WIDTH * HEIGHT, black));
}

class SkyFieldRegression : public VulkanRendererRegression {
    static bool expect_(bool success, std::string_view message,
                        std::source_location where = std::source_location::current()) {
        if (!success)
            ADD_FAILURE_AT(where.file_name(), static_cast<int>(where.line())) << message;
        return success;
    }

    void TestBody() override {
        RandomService random(0);
        auto directory = checked(File::temporary_directory(random));
        auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
        auto overlay = File::relative_to(directory, "assets");
        checked(File::create_directory(overlay));
        auto writeAsset = [&](String const& name, String const& text) {
            checked(File::write_file(text, File::relative_to(overlay, name)));
        };
        auto writePng = [&](String const& name, Image const& image) {
            Buffer buffer;
            checked(image.write_png(logger, buffer));
            checked(File::write_file(buffer.take_data(), File::relative_to(overlay, name)));
        };
        writeAsset("preload.config", "[]");
        writeAsset("rendering.config", R"({"textureTimeout":600000})");
        writeAsset("red_stars.frames", R"({"frameList":{"0":[0,0,4,4]}})");
        writeAsset("new_stars.frames", R"({"frameList":{"0":[0,0,4,4],"1":[4,0,8,4]}})");
        writePng("red_stars.png", Image::filled({4, 4}, {255, 0, 0, 255}));
        auto newStars = Image::filled({8, 4}, {0, 255, 0, 255});
        checked(newStars.fill_rect({4, 0}, {4, 4}, Vec4B(0, 0, 255, 255)));
        writePng("new_stars.png", newStars);
        writePng("debris.png", Image::filled({4, 4}, {0, 255, 255, 255}));

        Root::Settings settings{};
        settings.assetSources = {overlay};
        settings.assetsSettings.workerPoolSize = 0;
        settings.assetsSettings.allowRemoteAssets = false;
        settings.defaultConfiguration = JsonObject{};
        settings.storageDirectory = File::relative_to(directory, "storage");
        settings.logLevel = LogLevel::Error;
        auto root = checked(Root::create(std::move(settings)));
        auto painter = checked(EnvironmentPainter::create(*root, renderer));

        auto makeSky = [](Json config, String path, std::size_t frameCount) {
            auto definition = std::make_shared<SkyRenderDefinition>();
            definition->settings = std::move(config);
            definition->parameters.seed = 177;
            definition->starList.emplace_back(std::move(path));
            definition->starFrames = frameCount;
            SkyRenderData sky{};
            sky.definition = std::move(definition);
            sky.type = SkyType::Atmospheric;
            sky.skyAlpha = 1.0f;
            return sky;
        };
        auto original = makeSky(json(R"({
      "stars":{"cellSize":16,"cellCount":[4,4],"screenBuffer":4,"twinkleMin":0,"twinkleMax":0},
      "spaceDebrisFields":[{"cellSize":16,"cellCountRange":[0,0],"velocityRange":[0,0],"angularVelocityRange":[0,0],"list":["/debris.png"]}]
    })"),
                                "/red_stars.png", 1);
        auto changed = makeSky(json(R"({
      "stars":{"cellSize":16,"cellCount":[4,4],"screenBuffer":4,"twinkleMin":0,"twinkleMax":0},
      "debrisSkyTypes":["atmospheric"],
      "spaceDebrisFields":[{"cellSize":16,"cellCountRange":[3,3],"velocityRange":[0,0],"angularVelocityRange":[0,0],"list":["/debris.png"]}]
    })"),
                               "/new_stars.png", 2);
        auto draw = [&](SkyRenderData const& sky, bool debris, Vec2U size = {WIDTH, HEIGHT}) {
            checked(renderer->start_frame());
            select("internal");
            checked(painter->begin_frame());
            checked(painter->render_stars(1.0f, Vec2F(size), sky));
            if (debris)
                checked(painter->render_debris_fields(1.0f, Vec2F(size), sky));
            return pixels(size[0], size[1]);
        };

        Pixel const black{0, 0, 0, 255}, red{255, 0, 0, 255}, green{0, 255, 0, 255};
        Pixel const blue{0, 0, 255, 255}, cyan{0, 255, 255, 255};
        auto originalFrame = draw(original, true);
        expect_(std::ranges::count(originalFrame, red) > 0, "original star atlas is red");
        expect_(std::ranges::all_of(originalFrame,
                                    [&](Pixel const& p) { return p == red || p == black; }),
                "only original stars are visible");
        changed.dayLevel = 1.0f;
        auto daytime = draw(changed, true);
        if (!expect_(std::ranges::count(daytime, cyan) > 0,
                     "daytime must initialize and draw current debris"))
            return;
        expect_(std::ranges::all_of(daytime,
                                    [&](Pixel const& p) { return p == cyan || p == black; }),
                "daylight suppresses stars but not debris");

        changed.dayLevel = 0.0f;
        auto night = draw(changed, false);
        expect_(std::ranges::count(night, green) > 0, "new atlas frame zero");
        expect_(std::ranges::count(night, blue) > 0, "new atlas frame one");
        expect_(std::ranges::all_of(night,
                                    [&](Pixel const& p) {
                                        return p == green || p == blue || p == black;
                                    }),
                "night has no stale red atlas");
        changed.epochTime = 1.0;
        expect_(std::ranges::equal(originalFrame, night,
                                   [&](Pixel const& a, Pixel const& b) {
                                       return (a == red) == (b != black);
                                   }),
                "single and multi-frame stars consume the same random draws");
        auto nextFrame = draw(changed, false);
        expect_(std::ranges::equal(night, nextFrame,
                                   [&](Pixel const& before, Pixel const& after) {
                                       return after == (before == green  ? blue
                                                        : before == blue ? green
                                                                         : before);
                                   }),
                "all stars advance one atlas frame");
        changed.epochTime = -1.0;
        expect_(std::ranges::equal(draw(changed, false), nextFrame),
                "negative phase wraps to frame one");  // Finite phase below zero wraps safely.
        changed.epochTime = 0.0;

        constexpr Vec2U SMALLER{80, 48};
        constexpr unsigned MARGIN_X = (WIDTH - SMALLER[0]) / 2,
                           MARGIN_Y = (HEIGHT - SMALLER[1]) / 2;
        resize(SMALLER);
        auto resized = draw(changed, false, SMALLER);
        for (unsigned y = 0; y < SMALLER[1]; ++y) {
            auto row = std::span(resized).subspan(y * SMALLER[0], SMALLER[0]);
            auto previousRow =
                std::span(night).subspan((y + MARGIN_Y) * WIDTH + MARGIN_X, SMALLER[0]);
            expect_(std::ranges::equal(row, previousRow),
                    std::format("centered row {} after resize", y));
        }

        // Keep the sky definition and paths identical. The first frame after reload must
        // replace both retained fields, even when the old TTL has not elapsed.
        auto before = draw(changed, true, SMALLER);
        writePng("new_stars.png", Image::filled({8, 4}, {255, 0, 0, 255}));
        writePng("debris.png", Image::filled({4, 4}, {255, 255, 0, 255}));
        writeAsset("rendering.config", R"({"textureTimeout":37})");
        checked(root->hot_reload());
        auto after = draw(changed, true, SMALLER);
        Pixel const yellow{255, 255, 0, 255};
        expect_(std::ranges::count(after, red) > 0 && std::ranges::count(after, yellow) > 0 &&
                    std::ranges::equal(before, after,
                                       [&](Pixel const& oldColor, Pixel const& newColor) {
                                           return newColor == (oldColor == cyan    ? yellow
                                                               : oldColor == black ? black
                                                                                   : red);
                                       }),
                "new star and debris pixels appear together without a stale frame");
        expect_(checked(painter->begin_frame()) == 37, "updated texture timeout");

        writeAsset("rendering.config", R"({"textureTimeout":false})");
        checked(root->hot_reload());
        expect_(!painter->begin_frame() && !painter->begin_frame(),
                "a failed timeout refresh must not fall back to the old value");
        writeAsset("rendering.config", R"({"textureTimeout":91})");
        checked(root->hot_reload());
        expect_(checked(painter->begin_frame()) == 91, "retry the failed timeout after repair");

        // The short view must show the center crop of a larger, equally seeded field.
        // Compensate for elapsed motion so both views have the same subpixel origin.
        auto moving = makeSky(json(R"({
          "spaceDebrisFields":[{"cellSize":8,"cellCountRange":[1,1],"velocityRange":[3,3],
            "angularVelocityRange":[0,0],"list":["/debris.png"]}]
        })"),
                              "/red_stars.png", 0);
        moving.starRotation = 1.2f;
        moving.starOffset = {0x1p31f, -0x1p31f};
        moving.epochTime = 0.25;
        constexpr Vec2U SQUARE{HEIGHT, HEIGHT}, WIDE{60, 16};
        resize(SQUARE);
        auto reference = draw(moving, true, SQUARE);
        moving.starOffset += Vec2F::filled(3.0f * 0x1p28f);
        moving.epochTime += 0x1p28;
        resize(WIDE);
        auto strip = draw(moving, true, WIDE);
        bool left = false, right = false;
        for (unsigned y = 0; y < WIDE[1]; ++y) {
            auto row = std::span(strip).subspan(y * WIDE[0], WIDE[0]);
            auto start = (y + (SQUARE[1] - WIDE[1]) / 2) * SQUARE[0] + (SQUARE[0] - WIDE[0]) / 2;
            expect_(std::ranges::equal(row, std::span(reference).subspan(start, WIDE[0])),
                    std::format("rotated moving debris crop at row {}", y));
            left |= std::ranges::count(row.first(8), yellow) != 0;
            right |= std::ranges::count(row.last(8), yellow) != 0;
        }
        expect_(left && right, "debris reaches both ends of the wide viewport");

        // The only sampled point is far outside the viewport, but its rotation is invalid.
        auto overflow = makeSky(json(R"({
          "spaceDebrisFields":[{"cellSize":65536,"cellCountRange":[1,1],"velocityRange":[0,0],
            "angularVelocityRange":[360,360],"list":["/debris.png"]}]
        })"),
                                "/red_stars.png", 0);
        overflow.starOffset = {32768, 32768};
        overflow.epochTime = std::numeric_limits<double>::max();
        checked(renderer->start_frame());
        select("internal");
        checked(painter->begin_frame());
        auto failed = painter->render_debris_fields(1.0f, Vec2F(WIDE), overflow);
        expect_(!failed &&
                    std::string_view(failed.error().what()).contains("Debris rotation overflow"),
                "offscreen debris still checks angular phase overflow");
        pixels(WIDE[0], WIDE[1]);
    }
};

auto const SKY_FIELD_REGISTRATION = [] {
    auto location = std::source_location::current();
    return std::ref(
        *testing::RegisterTest("SkyFieldRegression",
                               "StarAndDebrisFieldsFollowSnapshotAcrossDaylightAndResize", nullptr,
                               nullptr, location.file_name(), static_cast<int>(location.line()),
                               [] { return std::make_unique<SkyFieldRegression>().release(); }));
}();

TEST_F(VulkanRendererRegression, EnvironmentPreservesOrbiterOrderAndFlash) {
    TileTestAssets fixture;
    fixture.write_png(logger, "moon.png", Image::filled({8, 8}, {0, 255, 0, 255}));
    auto root = fixture.open_root();
    auto painter = checked(EnvironmentPainter::create(*root, renderer));
    auto definition = std::make_shared<SkyRenderDefinition>();
    definition->settings = json(R"({
        "satellite":{"area":[320,180],"planetScale":1,"moonScale":1},
        "spaceDebrisFields":[],
        "sun":{"image":"/moon.png","radius":300}
    })");
    auto& moon = definition->parameters.nearbyMoons.emplace_back();
    moon.position = {1, 1};
    moon.layers.emplace_back("/moon.png", 1.0f);
    SkyRenderData sky{};
    sky.definition = definition;
    sky.type = SkyType::Atmosphereless;
    sky.dayLength = 120;
    sky.dayLevel = 1;
    sky.topRectColor = sky.bottomRectColor = Color::rgb(0, 0, 255);
    sky.flashColor = Color::PALETTE_CLEAR;

    using Order = EnvironmentPainter::BackOrbiters;
    auto draw = [&](Order order) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render_environment({WIDTH, HEIGHT}, 1, 1, sky, order));
        return pixels();
    };
    expect_pixel(draw(Order::BehindHorizon), WIDTH, WIDTH / 2, HEIGHT / 2, {0, 0, 255, 255});
    expect_pixel(draw(Order::InFrontOfSky), WIDTH, WIDTH / 2, HEIGHT / 2, {0, 255, 0, 255});
    sky.flashColor = Color::rgb(255, 0, 0);
    expect_pixel(draw(Order::BehindHorizon), WIDTH, WIDTH / 2, HEIGHT / 2, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, FailedGlyphDoesNotLeakIntoTheNextLine) {
    TileTestAssets fixture;
    fixture.install_font();
    auto root = fixture.open_root();
    auto painter =
        checked(TextPainter::create(*root, renderer, checked(renderer->create_texture_group())));
    painter->set_font_size(20);
    painter->set_font_color(Vec4B::filled(255));
    checked(renderer->start_frame());
    select("internal");
    renderer->render(RenderQuad(RectF(0, 0, 4, 4), Vec4B::filled(255)));
    auto const prior = renderer->immediate_primitives().size();
    TextPositioning origin({8, 8});
    checked(painter->apply_commands("noshadow"));
    EXPECT_FALSE(painter->render_line("A☀", origin));
    EXPECT_EQ(renderer->immediate_primitives().size(), prior);
    checked(painter->apply_commands("shadow"));
    EXPECT_FALSE(painter->render_line("B☀", origin));
    checked(painter->render_line(" C", TextPositioning({48, 8})));
    EXPECT_EQ(renderer->immediate_primitives().size(), prior + 2);
    auto frame = pixels();
    expect_pixel(frame, WIDTH, 2, 2, {255, 255, 255, 255});
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 8; x < 48; ++x)
            EXPECT_EQ(frame[y * WIDTH + x][0], 0);
}

TEST_F(VulkanRendererRegression, ThreadedFailedGlyphPreservesEarlierDrawsAndTextStyles) {
    TileTestAssets fixture;
    fixture.install_font();
    auto root = fixture.open_root();
    MainThreadDispatcher dispatcher;
    auto threaded = std::make_shared<ThreadedRenderer>(renderer, dispatcher);
    auto group =
        checked(threaded->create_texture_group(TextureGroupSize::Small, TextureFiltering::Nearest));
    auto painter = checked(TextPainter::create(*root, threaded, std::move(group)));
    painter->set_font_size(20);
    painter->set_font_color({0, 255, 0, 255});
    checked(painter->apply_commands("noshadow,set"));
    painter->set_font_color(Vec4B::filled(255));

    checked(threaded->start_frame());
    ASSERT_TRUE(checked(threaded->switch_effect_config("internal")));
    threaded->render(RenderQuad(RectF(0, 0, 4, 4), Vec4B::filled(255)));
    // Cold B forces the frontend to capture any immediate primitives queued for A.
    EXPECT_FALSE(painter->render_line("^#ff0000,set;AB☀", TextPositioning({8, 8})));

    TextPositioning limited({48, 8});
    limited.charLimit = 1;
    checked(painter->render_line("C^#0000ff,set;X", limited));
    checked(painter->render_line("D", TextPositioning({64, 8})));
    checked(painter->render_line("^reset;E", TextPositioning({80, 8})));
    checked(threaded->finish_frame());
    auto ticket = threaded->frame_ticket();
    checked(threaded->consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded->retire(ticket));

    expect_pixel(frame, WIDTH, 2, 2, {255, 255, 255, 255});
    auto peak = [&](unsigned left, unsigned right) {
        Pixel rgb{};
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = left; x < right; ++x)
                for (unsigned c = 0; c < 3; ++c)
                    rgb[c] = std::max(rgb[c], frame[y * WIDTH + x][c]);
        return rgb;
    };
    EXPECT_EQ(peak(8, 48), Pixel{});
    for (auto white : {peak(48, 60), peak(64, 80)}) {
        EXPECT_GT(white[0], 0);
        EXPECT_EQ(white[0], white[1]);
        EXPECT_EQ(white[1], white[2]);
    }
    auto green = peak(80, WIDTH);
    EXPECT_EQ(green[0], 0);
    EXPECT_GT(green[1], 0);
    EXPECT_EQ(green[2], 0);
}

TEST_F(VulkanRendererRegression, GlyphCacheTracksCoverageAndSkipsEmptyBitmaps) {
    TileTestAssets fixture;
    auto root = fixture.open_root();
    auto library = checked(FontLibrary::create());
    auto face =
        checked(Font::load(library, String(STAR_BUNDLED_FONTS "/font/spacemono/spacemono.woff2")));
    FontTextureGroup group(*root, checked(renderer->create_texture_group(TextureGroupSize::Small)));
    FontTextureGroup::FontSet fonts;
    checked(fonts.insert_or_assign("mono", face));
    checked(group.replace_fonts(std::move(fonts), "mono", "", ""));
    checked(renderer->start_frame());
    select("internal");
    auto glyph = [&](char32_t c, unsigned size) {
        return checked(group.glyph_texture(c, size)).get().texture;
    };
    EXPECT_GT(checked(group.glyph_width(U' ', 24)), 0u);
    EXPECT_FALSE(glyph(U' ', 24));
    auto tiny = glyph(U'A', 0);
    EXPECT_EQ(tiny, glyph(U'A', 1));
    auto smooth = glyph(U'A', 24);
    face->set_alpha_threshold(128);
    auto binary = glyph(U'A', 24);
    ASSERT_NE(smooth, binary);
    group.cleanup(std::numeric_limits<std::int64_t>::max());
    EXPECT_EQ(binary, glyph(U'A', 24));
    group.cleanup(-1);
    EXPECT_NE(binary, glyph(U'A', 24));
    renderer->render(RenderQuad(smooth, Vec2F(8, 16), 1.f, Vec4B::filled(255), 0.f));
    renderer->render(RenderQuad(binary, Vec2F(56, 16), 1.f, Vec4B::filled(255), 0.f));
    auto image = pixels();
    bool antialiased = false;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH / 2; ++x) {
            auto value = image[y * WIDTH + x][0];
            antialiased |= value != 0 && value != 255;
            EXPECT_EQ(image[y * WIDTH + x + WIDTH / 2][0], value >= 128 ? 255 : 0);
        }
    }
    EXPECT_TRUE(antialiased);
}

void write_world_painter_assets(String const& overlay) {
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    writeAsset("preload.config", "[]");
    writeAsset("metamaterials.config", "[]");
    writeAsset("client.config", R"({"defaultFootstepSound":""})");
    writeAsset("highlights.config", R"({"highlightDirectives":{}})");
    writeAsset("interface.config",
               R"({"font":{"defaultFont":"pixelhobo","fallbackFont":"","emojiFont":""}})");
    checked(File::copy(STAR_BUNDLED_FONTS "/font/pixelhobo.woff2",
                       File::relative_to(overlay, "pixelhobo.woff2")));
    writeAsset("rendering.config", R"({
    "backgroundLayerColor":[255,255,255,255], "foregroundLayerColor":[255,255,255,255],
    "liquidDrawLevels":[0,1], "chunkCacheTimeout":600000, "textureTimeout":600000,
    "entityBarOffset":[0,0], "entityBarSpacing":[0,1], "entityBarSize":[2,1], "entityBarIconOffset":[0,1],
    "lightMapMultiplier":1.0,
    "preloadTextureChance":0, "textParticleFontSize":10, "particleRenderWindowPadding":8
  })");
    writeAsset("liquids.config", R"({
    "liquidEngineParameters":{
      "lateralMoveFactor":0, "spreadOverfillUpFactor":0, "spreadOverfillLateralFactor":0,
      "spreadOverfillDownFactor":0, "pressureEqualizeFactor":0, "pressureMoveFactor":0,
      "maximumPressureLevelImbalance":0, "minimumLivenPressureChange":0, "minimumLivenLevelChange":0,
      "minimumLiquidLevel":0, "interactTransformationLevel":0
    }, "backgroundDrain":0
  })");
}

std::unique_ptr<Root> world_painter_test_root(String const& directory, String const& overlay) {
    Root::Settings settings{};
    settings.assetSources = {overlay};
    settings.assetsSettings.assetTimeToLive = 600;
    settings.assetsSettings.allowRemoteAssets = false;
    settings.defaultConfiguration = JsonObject{};
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.logLevel = LogLevel::Error;
    return checked(Root::create(std::move(settings)));
}

TEST_F(VulkanRendererRegression, WorldLightFollowsGenerationAndPreviewWithoutNewBase) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    checked(File::write_file(String(R"({
      "liquidId":1,"name":"tint","tickDelta":1,"texture":"/tint.png","color":[255,255,255,0],
      "bottomLightMix":[28,100,190],"textureMovementFactor":0
    })"),
                             File::relative_to(overlay, "tint.liquid")));
    checked(File::write_file(String(R"({
      "liquidId":2,"name":"warm","tickDelta":1,"texture":"/tint.png","color":[255,255,255,0],
      "bottomLightMix":[240,20,45],"textureMovementFactor":0
    })"),
                             File::relative_to(overlay, "warm.liquid")));
    Buffer png;
    checked(Image::filled({1, 1}, Vec4B::filled(255)).write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "tint.png")));
    auto root = world_painter_test_root(directory, overlay);
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));

    constexpr Vec2I A{-4, 24}, B{2, 24};
    constexpr Vec2U LIGHT_SIZE{14, 10};
    constexpr Vec3B PREVIEW_COLOR{191, 64, 155};
    WorldRenderData frame;
    frame.geometry = WorldGeometry(128, 128);
    frame.tileMinPosition = {-24, 0};
    checked(frame.tiles.set_size({48, 48}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    auto tileAt = [&](Vec2I position) -> RenderTile& {
        auto index = position - frame.tileMinPosition;
        return frame.tiles(index.x(), index.y());
    };
    tileAt(A).liquidId = 1;
    tileAt(A).liquidLevel = 255;
    frame.skyRenderData.dayLevel = frame.skyRenderData.skyAlpha = 1;
    frame.skyRenderData.topRectColor = frame.skyRenderData.bottomRectColor = Color::PALETTE_BLACK;
    frame.skyRenderData.flashColor = Color::PALETTE_CLEAR;
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    painter->set_camera_position(frame.geometry, {0, 24});
    for (auto site : {A, B}) {
        Particle marker;
        marker.type = Particle::Type::Ember;
        marker.layer = Particle::Layer::Front;
        marker.position = Vec2F(site) + Vec2F::filled(0.5f);
        marker.size = 6;
        frame.particles.push_back(std::move(marker));
    }

    auto baseColor = [](int x, int y) {
        return Vec3F(0.18f + x * 0.021f, 0.49f - x * 0.013f + y * 0.005f, 0.37f + y * 0.012f);
    };
    frame.lightMap = Lightmap(LIGHT_SIZE.x(), LIGHT_SIZE.y());
    for (unsigned y = 0; y < LIGHT_SIZE.y(); ++y)
        for (unsigned x = 0; x < LIGHT_SIZE.x(); ++x)
            checked(frame.lightMap.set(x, y, baseColor(x, y)));
    frame.lightMinPosition = {-7, 19};
    frame.lightMapRevision = LightmapRevision{1, 1};
    std::vector<float> const pristine(std::from_range, frame.lightMap.span());

    // Pixel centers are not texel centers. Evaluate separate cubic weights,
    // including neighboring base texels, the full liquid tint, and the origin.
    auto basis = [](double distance) {
        double d = std::abs(distance);
        if (d < 1.0)
            return (4.0 - 6.0 * d * d + 3.0 * d * d * d) / 6.0;
        return std::pow(std::max(2.0 - d, 0.0), 3.0) / 6.0;
    };
    std::array cool{28.0 / 255, 100.0 / 255, 190.0 / 255};
    auto expectedPixel = [&](Vec2U pixel, Vec2I origin, std::optional<Vec2I> preview,
                             bool previewLiquid, bool lit) {
        if (!lit)
            return Pixel{255, 255, 255, 255};
        // The publication straddles x=0 even when its left edge is closer one period away.
        double scale = TILE_PIXELS * painter->camera().pixel_ratio();
        double x = (pixel.x() + 0.5 - WIDTH / 2.0) / scale - origin.x() - 0.5;
        double y = (pixel.y() + 0.5 - HEIGHT / 2.0) / scale + 24 - origin.y() - 0.5;
        std::array<double, 3> rgb{};
        int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
        constexpr std::array WARM{240.0 / 255, 20.0 / 255, 45.0 / 255};
        for (int j = iy - 1; j <= iy + 2; ++j) {
            for (int i = ix - 1; i <= ix + 2; ++i) {
                auto index = Vec2I(std::clamp(i, 0, static_cast<int>(LIGHT_SIZE.x()) - 1),
                                   std::clamp(j, 0, static_cast<int>(LIGHT_SIZE.y()) - 1));
                auto site = origin + index;
                auto base = baseColor(index.x(), index.y());
                std::array<double, 3> texel{base.x(), base.y(), base.z()};
                if (preview == site)
                    for (unsigned c = 0; c != rgb.size(); ++c)
                        texel[c] = PREVIEW_COLOR[c] / 255.0;
                auto mean = (texel[0] + texel[1] + texel[2]) / 3;
                auto weight = basis(x - i) * basis(y - j);
                for (unsigned c = 0; c != rgb.size(); ++c) {
                    if (site.x() == A.x() || (site == B && previewLiquid)) {
                        auto const& tile = tileAt(site);
                        auto const& mix = tile.liquidId == 2 ? WARM : cool;
                        texel[c] *= 1 - (1 - mean) * (1 - mix[c]) * tile.liquidLevel / 255.0;
                    }
                    rgb[c] += texel[c] * weight;
                }
            }
        }
        return Pixel{quantize_byte(rgb[0]), quantize_byte(rgb[1]), quantize_byte(rgb[2]), 255};
    };
    auto draw = [&](std::string const& phase, bool fresh, bool lit,
                    std::optional<Vec2I> preview = {}, bool previewLiquid = false) {
        SCOPED_TRACE(phase);
        checked(renderer->start_frame());
        select("world");
        checked(
            painter->render(frame, [fresh] { return std::expected<bool, StarException>(fresh); }));
        select("interface");  // Present the world effect's main framebuffer.
        auto image = pixels();
        std::string receipt;
        for (auto site : {A, B}) {
            auto pixel =
                Vec2U(painter->camera().world_to_screen(Vec2F(site) + Vec2F::filled(0.5f)));
            expect_pixel(image, WIDTH, pixel.x(), pixel.y(),
                         expectedPixel(pixel, frame.lightMinPosition, preview, previewLiquid, lit),
                         2);
            auto value = image[pixel.y() * WIDTH + pixel.x()];
            receipt += std::format("{:02x}{:02x}{:02x} ", value[0], value[1], value[2]);
        }
        RecordProperty(phase, receipt);
        EXPECT_TRUE(std::ranges::equal(pristine, frame.lightMap.span()));
    };

    draw("base", true, true);
    draw("same_generation_idle", false, true);
    tileAt(A).liquidLevel = 64;
    draw("snapshot_lowered", false, true);
    tileAt(A).liquidId = 2;
    draw("snapshot_replaced", false, true);
    tileAt(A) = air;
    draw("snapshot_drained", false, true);
    tileAt(A).liquidId = 1;
    tileAt(A).liquidLevel = 255;
    draw("snapshot_refilled", false, true);
    frame.lightPreviews.push_back({{A.x() + 128, A.y()}, PREVIEW_COLOR, 0});
    draw("preview_a", false, true, A);
    frame.lightPreviews.front() = {B, PREVIEW_COLOR, 1};
    tileAt(B).liquidId = 1;
    tileAt(B).liquidLevel = 255;
    draw("preview_b", false, true, B, true);
    draw("preview_b_idle", false, true, B, true);
    // Vary levels inside a column and switch liquid IDs twice before the preview.
    for (int y = 22; y <= 26; ++y) {
        auto& tile = tileAt({A.x(), y});
        tile.liquidId = y == 25 ? 2 : 1;
        tile.liquidLevel = y == 24 ? 255 : 128;
    }
    draw("mixed_tint_runs", false, true, B, true);
    for (int y = 22; y <= 26; ++y)
        if (y != A.y())
            tileAt({A.x(), y}) = air;
    frame.lightPreviews.front().color.reset();
    draw("liquid_only", false, true, std::nullopt, true);
    frame.lightPreviews.clear();
    tileAt(B) = air;
    draw("preview_withdrawn", false, true);

    // Same tile, tint key and pristine lightmap. Only the liquid catalog changed.
    checked(File::write_file(String(R"({
      "liquidId":1,"name":"tint","tickDelta":1,"texture":"/tint.png","color":[255,255,255,0],
      "bottomLightMix":[255,5,10],"textureMovementFactor":0
    })"),
                             File::relative_to(overlay, "tint.liquid")));
    checked(root->hot_reload());
    cool = {1.0, 5.0 / 255, 10.0 / 255};
    draw("reloaded_tint", false, true);

    frame.isFullbright = true;
    draw("fullbright", false, false);
    frame.isFullbright = false;
    frame.lightMapRevision.reset();  // Retire the generation, not its allocated pixels.
    draw("exit_fullbright_pending", false, false);
    frame.lightMapRevision = LightmapRevision{1, 2};
    draw("relit_before_stop", true, true);
    frame.lightMapRevision.reset();
    draw("first_frame_after_stop", false, false);
    frame.geometry = WorldGeometry(96, 128);
    painter->set_camera_position(frame.geometry, {0, 24});
    draw("replacement_before_first_publication", false, false);
    frame.lightMinPosition = {-9, 18};
    frame.lightMapRevision = LightmapRevision{2, 1};
    draw("replacement_shifted_origin", true, true);

    frame.geometry = WorldGeometry(16, 128);
    frame.tileMinPosition = {-8, 0};
    frame.tiles.fill(air);
    tileAt(A).liquidId = 1;
    tileAt(A).liquidLevel = 255;
    painter->set_camera_position(frame.geometry, {0, 24});
    frame.lightMapRevision = LightmapRevision{3, 1};
    draw("narrow_previous_publication", true, true);
    tileAt(A).liquidLevel = 96;
    draw("narrow_snapshot_lowered", false, true);
}

TEST_F(VulkanRendererRegression, EmberComputeMatchesOrderedQuadsThroughThreadedFrames) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    std::vector<EmberPose> poses;
    for (unsigned i = 0; i < 2049; ++i)
        poses.push_back({{float(i % 47) - 23, float((i / 47) % 31) - 15},
                         i % 2 ? -2.f : 3.f,
                         Vec4B(i % 256, 64, 255 - i % 256, 120),
                         i % 2});
    poses.back() = {{0, 0}, 4.f, {255, 0, 0, 255}, 0};
    auto paint = [&](bool gpu, bool measure = false) {
        checked(threaded.start_frame());
        checked(threaded.switch_effect_config("world"));
        using Clock = std::chrono::steady_clock;
        auto start = Clock::now();
        if (gpu)
            checked(threaded.render_embers(poses, {48, 32}, 2.f, 1.5f));
        else
            checked(threaded.Renderer::render_embers(poses, {48, 32}, 2.f, 1.5f));
        checked(threaded.switch_effect_config("interface"));
        checked(threaded.finish_frame());
        auto ticket = threaded.frame_ticket();
        checked(threaded.consume_frame(ticket));
        if (measure)
            std::fprintf(stderr, "ember_gpu=%d cpu_us=%.3f\n", int(gpu),
                         std::chrono::duration<double, std::micro>(Clock::now() - start).count());
        auto image = present_pixels();
        checked(threaded.retire(ticket));
        return image;
    };
    auto reference = paint(false);
    expect_pixel(reference, WIDTH, 48, 32, {255, 0, 0, 255});
    EXPECT_EQ(paint(true), reference);
    if (vk.computeQueue)
        EXPECT_EQ(vk.dispatches, 1u);
    if (std::getenv("ASTERBOUND_VK_STATS"))
        for (unsigned i = 0; i < 24; ++i)
            EXPECT_EQ(paint(i % 2, true), reference);
    poses.resize(511);
    poses.back().offset = {-24, 0};
    EXPECT_EQ(paint(true), paint(false));
}

TEST_F(VulkanRendererRegression, ParticleLayersKeepSubmissionOrderAndWrappedGeometry) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    checked(File::write_file(String(R"({"frameList":{"0":[0,0,8,4]}})"),
                             File::relative_to(overlay, "particle.frames")));
    Buffer png;
    auto sprite = Image::filled({8, 4}, {255, 255, 255, 255});
    for (unsigned y = 0; y < sprite.height(); ++y)
        checked(sprite.set_rgb(1, y, {0, 255, 0, 255}));
    checked(sprite.write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "particle.png")));
    auto root = world_painter_test_root(directory, overlay);
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    painter->set_camera_position(frame.geometry, {0, 24});
    using Layer = Particle::Layer;
    using Type = Particle::Type;
    auto particle = [](Type type, Layer layer, Vec2F position, float size, Color color) {
        Particle value;
        value.type = type;
        value.layer = layer;
        value.position = position;
        value.size = size;
        value.color = color;
        return value;
    };
    Vec2F const wrapped{127, 24};  // x = 40, y = 32 in the viewport.
    auto ember = [&](Layer layer, float size, Color color) {
        return particle(Type::Ember, layer, wrapped, size, color);
    };
    auto const red = Color::rgb(255, 0, 0);
    auto const orange = Color::rgb(255, 128, 0);
    auto const green = Color::rgb(0, 255, 0);
    auto const cyan = Color::rgb(0, 255, 255);
    auto const blue = Color::rgb(0, 0, 255);
    auto const white = Color::PALETTE_WHITE;
    frame.particles = {ember(Layer::Front, 16, blue),  ember(Layer::Middle, 24, green),
                       ember(Layer::Back, 36, red),    ember(Layer::Front, 8, white),
                       ember(Layer::Back, 32, orange), ember(Layer::Middle, 20, cyan)};
    auto texture = particle(Type::Textured, Layer::Middle, {123.5f, 21.5f}, 1, white);
    texture.image = AssetPath("/particle.png");
    frame.particles.push_back(std::move(texture));
    auto bordered = particle(Type::Textured, Layer::Front, {3, 21}, 1, white);
    bordered.image = AssetPath("/particle.png");
    bordered.flip = true;
    bordered.directives = DirectivesGroup(String("?border=1;ff0000"));
    frame.particles.push_back(std::move(bordered));
    auto animated = particle(Type::Animated, Layer::Front, {2, 24}, 1, Color::rgb(128, 0, 255));
    animated.animation =
        checked(Animation::create(*root, json(R"({"frames":"/particle.png","offset":[2,1]})")));
    frame.particles.push_back(std::move(animated));
    auto streak = particle(Type::Streak, Layer::Back, {4.5f, 22}, 4, Color::rgb(255, 0, 255));
    streak.velocity = {1, 0};
    streak.length = 8;
    frame.particles.push_back(std::move(streak));
    auto rich = particle(Type::Text, Layer::Front, {3.25f, 27}, 1, white);
    rich.string = "^font=pixelhobo,#00ff00;X";
    frame.particles.push_back(std::move(rich));
    auto text = particle(Type::Text, Layer::Front, {124.75f, 27}, 1, white);
    text.string = "X";
    frame.particles.push_back(std::move(text));
    auto outside = particle(Type::Textured, Layer::Back, {112, 24}, 1, white);
    outside.image = AssetPath("/not-visible.png");  // Must be culled before asset access.
    frame.particles.push_back(std::move(outside));
    std::array<std::pair<unsigned, Color>, 6> const rings{
        {{18, red}, {16, orange}, {12, green}, {10, cyan}, {8, blue}, {4, white}}};

    checked(renderer->load_config(json(R"({})")));
    std::vector<Pixel> firstFrame;
    for (unsigned pass = 0; pass != 2; ++pass) {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render(frame, {}));
        auto image = pixels();
        // The complete row checks all six nested edges and the topmost color
        // at every overlap, independent of the interleaved source order.
        for (unsigned x = 0; x < WIDTH; ++x) {
            Color expected = Color::PALETTE_BLACK;
            for (auto const& [radius, color] : rings) {
                if (x >= 40 - radius && x < 40 + radius)
                    expected = color;
            }
            auto rgba = expected.to_rgba();
            expect_pixel(image, WIDTH, x, 32, {rgba[0], rgba[1], rgba[2], rgba[3]}, 0);
        }
        expect_pixel(image, WIDTH, 8, 10, {255, 255, 255, 255}, 0);
        expect_pixel(image, WIDTH, 9, 10, {0, 255, 0, 255}, 0);
        // Border growth preserves the center and the green stripe flips to the right.
        expect_pixel(image, WIDTH, 66, 8, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 67, 8, {255, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 69, 8, {255, 255, 255, 255}, 0);
        expect_pixel(image, WIDTH, 74, 8, {0, 255, 0, 255}, 0);
        expect_pixel(image, WIDTH, 76, 8, {255, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 77, 8, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 16, 12, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 76, 38, {128, 0, 255, 255}, 0);
        expect_pixel(image, WIDTH, 84, 40, {0, 0, 0, 255}, 0);
        expect_pixel(image, WIDTH, 64, 32, {0, 0, 0, 255}, 0);  // Untranslated animation anchor.
        expect_pixel(image, WIDTH, 76, 14, {255, 0, 255, 255}, 0);
        expect_pixel(image, WIDTH, 84, 16, {0, 0, 0, 255}, 0);
        auto textRegion = std::span(image).subspan(51 * WIDTH, 12 * WIDTH);
        EXPECT_TRUE(
            std::ranges::any_of(textRegion, [](Pixel const& pixel) { return pixel[0] != 0; }));
        // The same glyph with inline color must not tint the following plain particle.
        for (unsigned y = 51; y < 63; ++y) {
            for (unsigned x = 16; x < 28; ++x) {
                auto const& plain = image[y * WIDTH + x];
                auto const& tinted = image[y * WIDTH + x + 52];
                EXPECT_EQ(plain[0], plain[1]);
                EXPECT_EQ(tinted[0], 0);
                EXPECT_EQ(tinted[1], plain[1]);
            }
        }
        if (pass == 0)
            firstFrame = std::move(image);
        else
            EXPECT_EQ(firstFrame, image);
    }

    // Every visible particle below has its anchor beyond the eight-pixel padding.
    frame.particles.clear();
    frame.particles.push_back(particle(Type::Ember, Layer::Back, {120.5f, 25}, 32, red));
    auto longTrail = particle(Type::Streak, Layer::Middle, {7.5f, 21}, 4, cyan);
    longTrail.velocity = {1, 0};
    longTrail.length = 28;
    frame.particles.push_back(std::move(longTrail));
    auto wideTrail = particle(Type::Streak, Layer::Front, {1, 18.5f}, 28, blue);
    wideTrail.velocity = {1, 0};
    wideTrail.length = 16;
    frame.particles.push_back(std::move(wideTrail));
    auto scaled = particle(Type::Textured, Layer::Front, {7.5f, 24.5f}, 4, white);
    scaled.image = AssetPath("/particle.png");
    frame.particles.push_back(std::move(scaled));
    auto shifted = particle(Type::Animated, Layer::Front, {118, 23.5f}, 2, white);
    shifted.animation = checked(Animation::create(
        *root, json(R"({"frames":"/particle.png","offset":[-3,-1],"angle":1.5707963267948966})")));
    shifted.flip = true;
    shifted.rotation = std::numbers::pi_v<float> / 2;
    frame.particles.push_back(std::move(shifted));
    auto distant = particle(Type::Animated, Layer::Back, {112, 24}, 1, white);
    distant.animation = checked(Animation::create(*root, json(R"({"frames":"/not-visible.png"})")));
    frame.particles.push_back(std::move(distant));
    frame.particles.push_back(particle(Type::Animated, Layer::Front, {0, 24}, 1, white));
    auto clipped = particle(Type::Text, Layer::Front, {120.5f, 27.5f}, 1, white);
    clipped.string = "XXXXXXXX";
    frame.particles.push_back(std::move(clipped));

    checked(renderer->start_frame());
    select("internal");
    checked(painter->render(frame, {}));
    auto image = pixels();
    expect_pixel(image, WIDTH, 3, 40, {255, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 4, 40, {0, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 79, 8, {0, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 80, 8, {0, 255, 255, 255}, 0);
    expect_pixel(image, WIDTH, 44, 1, {0, 0, 255, 255}, 0);
    expect_pixel(image, WIDTH, 44, 2, {0, 0, 0, 255}, 0);
    expect_pixel(image, WIDTH, 92, 36, {255, 255, 255, 255}, 0);
    // Rotation, flip, rotation and scaling move (-3,-1) to (6,-2), mirroring the stripe.
    expect_pixel(image, WIDTH, 16, 12, {255, 255, 255, 255}, 0);
    expect_pixel(image, WIDTH, 20, 12, {0, 255, 0, 255}, 0);
    expect_pixel(image, WIDTH, 48, 32, {0, 0, 0, 255}, 0);  // Not yet initialized.
    EXPECT_TRUE(std::ranges::any_of(std::span(image).subspan(57 * WIDTH),
                                    [](Pixel const& pixel) { return pixel[1] != 0; }));
}

TEST_F(VulkanRendererRegression, DenseVisibilityTracksZoomAndWrappedReentry) {
    TileTestAssets assets;
    write_world_painter_assets(assets.directory());
    assets.write_asset("wall.material", R"({
      "materialId":1, "materialName":"wall", "category":"test",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/wall.config", "renderParameters":{}
    })");
    assets.write_asset("wall.config", R"({
      "texture":"/wall.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]]]}]]]
    })");
    assets.write_png(logger, "wall.png", Image::filled({8, 8}, {0, 0, 255, 255}));
    assets.write_png(logger, "marker.png", Image::filled({8, 8}, Vec4B::filled(255)));
    auto root = assets.open_root();
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    checked(renderer->load_config(json(R"({})")));
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    WorldRenderData frame{};
    frame.geometry = WorldGeometry(256, 256);
    frame.isFullbright = true;
    frame.skyRenderData.dayLevel = frame.skyRenderData.skyAlpha = 1;
    frame.skyRenderData.topRectColor = frame.skyRenderData.bottomRectColor = Color::PALETTE_BLACK;
    frame.skyRenderData.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {-64, 64};
    checked(frame.tiles.set_size({128, 128}));
    RenderTile wall{};
    wall.foreground = EMPTY_MATERIAL_ID;
    wall.background = 1;
    wall.foregroundMod = wall.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(wall);

    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    auto marker = checked(Drawable::make_image(*metadata, "/marker.png", 1.f / TILE_PIXELS, false,
                                               {}, Color::rgb(255, 0, 0)));
    frame.entityDrawables.resize(4096);
    for (unsigned i = 0; i < frame.entityDrawables.size(); ++i) {
        marker.position = {float(2 * (i % 64) + 1), float(2 * (i / 64) + 65)};
        frame.entityDrawables[i].layers.append(RENDER_LAYER_PLAYER, Drawable(marker));
    }
    // Same path, different transform. The anchor is clipped at high zoom;
    // only the transformed sprite enters through the wrapped left edge.
    marker.position = {254, 128};
    marker.image_part().transformation.translate({1, 0});
    marker.color = Color::rgb(0, 255, 0);
    frame.entityDrawables.back().layers.append(RENDER_LAYER_PLAYER, std::move(marker));
    using Clock = std::chrono::steady_clock;
    auto paint = [&](float ratio, float x, bool measure = false) {
        painter->camera().set_pixel_ratio(ratio);
        painter->set_camera_position(frame.geometry, {x, 128});
        checked(renderer->start_frame());
        select("internal");
        auto start = measure ? Clock::now() : Clock::time_point{};
        checked(painter->render(frame, {}));
        checked(renderer->finish_frame());
        if (measure) {
            auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start);
            std::fprintf(stderr, "dense_zoom=%g cpu_us=%.3f\n", ratio, elapsed.count());
        }
        return present_pixels();
    };
    for (float zoom : {0.125f, 1.f, 8.f}) {
        SCOPED_TRACE(zoom);
        auto initial = paint(zoom, 0);
        expect_pixel(initial, WIDTH, 47, 32, {0, 255, 0, 255});
        expect_pixel(initial, WIDTH, 48, 32, {0, 0, 255, 255});
        if (zoom <= 1)
            expect_pixel(initial, WIDTH, 48 + 8 * zoom, 32 + 8 * zoom, {255, 0, 0, 255});
        auto away = paint(zoom, 8);
        expect_pixel(away, WIDTH, 47, 32, {0, 0, 255, 255});
        EXPECT_EQ(paint(zoom, 0), initial);
        if (std::getenv("ASTERBOUND_VK_STATS"))
            for (unsigned i = 0; i < 16; ++i)
                EXPECT_EQ(paint(zoom, 0, true), initial);
    }
    // An edit inside the same visible chunk set must invalidate its draw list.
    frame.tiles(64, 64).background = EMPTY_MATERIAL_ID;
    expect_pixel(paint(1, 0), WIDTH, 50, 34, {0, 0, 0, 255});
    frame.tiles(64, 64) = wall;
    expect_pixel(paint(1, 0), WIDTH, 50, 34, {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, WorldBarsAndHighlightsPreserveLayerBoundaries) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    auto config = File::relative_to(overlay, "highlights.config");
    checked(File::write_file(String(R"({"highlightDirectives":{
        "interactive":{"underlay":"?multiply=0000ff","overlay":"?multiply=00ff00"},
        "interesting":{"overlay":"?multiply=ff0000"}}})"),
                             config));
    Buffer png;
    checked(Image::filled({8, 4}, {255, 255, 255, 255}).write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "marker.png")));
    auto root = world_painter_test_root(directory, overlay);
    auto makePainter = [&] {
        auto painter = checked(WorldPainter::create(*root));
        checked(painter->render_init(renderer));
        painter->camera().set_screen_size({WIDTH, HEIGHT});
        painter->camera().set_pixel_ratio(1.0f);
        painter->set_camera_position(WorldGeometry(128, 128), {32, 24});
        return painter;
    };
    auto painter = makePainter();
    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    frame.skyRenderData.dayLevel = frame.skyRenderData.skyAlpha = 1;
    frame.skyRenderData.topRectColor = frame.skyRenderData.bottomRectColor = Color::PALETTE_BLACK;
    frame.skyRenderData.flashColor = Color::PALETTE_CLEAR;
    checked(renderer->load_config(json(R"({})")));
    auto paint = [&] {
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render(frame, {}));
        return pixels();
    };
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    auto marker = [&](Vec2F pos) {
        return checked(Drawable::make_image(*metadata, AssetPath("/marker.png"), 1.f / TILE_PIXELS,
                                            false, pos));
    };

    // A one-tile extent vanishes if added to this float anchor before projection.
    // At 6.5 px/tile the anchor projects to x = -4 and two pixels remain in view.
    constexpr float ANCHOR = 16'777'240.f;
    frame.geometry = WorldGeometry(33'554'432, 128);
    painter->camera().set_pixel_ratio(6.5f / TILE_PIXELS);
    painter->set_camera_position(frame.geometry, {ANCHOR + 8, 24});
    frame.foregroundOverlays.push_back(
        Drawable::make_poly(PolyF(RectF(0, 0, 1, 1)), Color::rgb(0, 255, 0), {ANCHOR, 24}));
    frame.foregroundOverlays.push_back(marker({ANCHOR, 22}));
    auto large = paint();
    expect_pixel(large, WIDTH, 1, 33, {0, 255, 0, 255});
    expect_pixel(large, WIDTH, 3, 33, {0, 0, 0, 255});
    expect_pixel(large, WIDTH, 1, 19, {255, 255, 255, 255});
    expect_pixel(large, WIDTH, 3, 19, {0, 0, 0, 255});

    frame.foregroundOverlays.clear();
    frame.geometry = WorldGeometry(128, 128);
    painter->camera().set_pixel_ratio(1.0f);
    painter->set_camera_position(frame.geometry, {32, 24});
    // Same image and anchor: only the expanded pose crosses the left screen edge.
    frame.entityDrawables.resize(1);
    auto& sprites = frame.entityDrawables.front().layers;
    sprites.append(RENDER_LAYER_PLAYER, marker({24.5f, 26}));
    auto wide = marker({24.5f, 26});
    wide.image_part().transformation.scale(2.f);
    sprites.append(RENDER_LAYER_PLAYER, std::move(wide));
    auto posed = paint();
    expect_pixel(posed, WIDTH, 1, 49, {255, 255, 255, 255});
    expect_pixel(posed, WIDTH, 5, 49, {0, 0, 0, 255});
    frame.entityDrawables.clear();

    frame.entityDrawables.resize(2);
    frame.entityDrawables[0].highlightEffect = {EntityHighlightEffectType::Interactive, 1.f};
    frame.entityDrawables[0].layers.append(RENDER_LAYER_PLAYER, marker({31, 24}));
    frame.entityDrawables[1].highlightEffect = {EntityHighlightEffectType::Interesting, 1.f};
    frame.entityDrawables[1].layers.append(RENDER_LAYER_PLAYER, marker({31.5f, 24}));
    frame.entityDrawables[1].layers.append(RENDER_LAYER_OVERLAY,
                                           Drawable::make_poly(PolyF(RectF(0, 0, .5f, 1)),
                                                               Color::rgb(0, 0, 255), {30, 22}));
    frame.foregroundOverlays.push_back(marker({24.5f, 26}));
    frame.foregroundOverlays.push_back(marker({26, 23}));
    auto withoutBars = paint();
    {
        WorldFrames frames;
        auto frozen = checked(
            frames.publish({}, {painter->camera().render_transform(), PresentationContext(.25f, 7)},
                           [&](WorldRenderData& output) -> std::expected<void, StarException> {
                               output.geometry = frame.geometry;
                               output.isFullbright = true;
                               output.skyRenderData = frame.skyRenderData;
                               output.entityDrawables = frame.entityDrawables;
                               output.foregroundOverlays = frame.foregroundOverlays;
                               return {};
                           }));
        frames.reset();
        painter->set_camera_position(frame.geometry, {64, 24});
        checked(renderer->start_frame());
        select("internal");
        checked(painter->render(*frozen));
        EXPECT_EQ(pixels(), withoutBars);
        EXPECT_EQ(painter->camera().center_world_position(), Vec2F(64, 24));
        painter->set_camera_position(frame.geometry, {32, 24});
    }
    expect_pixel(withoutBars, WIDTH, 41, 33, {0, 255, 0, 255});
    expect_pixel(withoutBars, WIDTH, 45, 33, {255, 0, 0, 255});
    expect_pixel(withoutBars, WIDTH, 25, 17, {0, 0, 0, 255});
    expect_pixel(withoutBars, WIDTH, 0, 49, {0, 0, 0, 255});
    expect_pixel(withoutBars, WIDTH, 4, 25, {255, 255, 255, 255});
    frame.overheadBars.emplace_back(std::nullopt, 1.f, Color::rgb(255, 128, 0), false);
    frame.overheadBars.back().entityPosition = {29, 22};
    frame.overheadBars.emplace_back(String("/marker.png"), 1.f, Color::rgb(255, 0, 255), false);
    frame.overheadBars.back().entityPosition = {29, 22};
    frame.overheadBars.emplace_back(std::nullopt, .5f, Color::rgb(0, 255, 255), false);
    frame.overheadBars.back().entityPosition = {25.5f, 21};
    auto withBars = paint();
    expect_pixel(withBars, WIDTH, 25, 17, {255, 128, 0, 255});
    expect_pixel(withBars, WIDTH, 33, 17, {0, 0, 255, 255});  // Overlay covers the first bar.
    expect_pixel(withBars, WIDTH, 25, 25, {255, 0, 255, 255});
    expect_pixel(withBars, WIDTH, 16, 24, {255, 255, 255, 255});  // Second bar's icon.
    expect_pixel(withBars, WIDTH, 3, 25, {0, 255, 255, 255});     // Partially visible fill.
    expect_pixel(withBars, WIDTH, 4, 25, {0, 0, 0, 255});         // Empty part hides white.
    frame.overheadBars.clear();
    EXPECT_EQ(paint(), withoutBars);

    // Out-of-range percentages extend the colored segment past either endpoint.
    // A detail-only bar still draws its icon but neither segment.
    frame.foregroundOverlays.push_back(marker({34, 22}));
    frame.overheadBars.emplace_back(std::nullopt, 1.5f, Color::rgb(255, 128, 0), false);
    frame.overheadBars.emplace_back(std::nullopt, -.5f, Color::rgb(0, 255, 255), false);
    frame.overheadBars.emplace_back(String("/marker.png"), 1.f, Color::rgb(255, 0, 255), true);
    for (auto& bar : frame.overheadBars)
        bar.entityPosition = {34, 21};
    auto extended = paint();
    expect_pixel(extended, WIDTH, 86, 9, {255, 128, 0, 255});
    expect_pixel(extended, WIDTH, 89, 9, {0, 0, 0, 255});
    expect_pixel(extended, WIDTH, 59, 17, {0, 255, 255, 255});
    expect_pixel(extended, WIDTH, 66, 17, {0, 0, 0, 255});
    expect_pixel(extended, WIDTH, 56, 24, {255, 255, 255, 255});
    expect_pixel(extended, WIDTH, 66, 25, {0, 0, 0, 255});
    frame.foregroundOverlays.pop_back();
    frame.overheadBars.clear();

    // Reuse this painter and its existing drawables, including both directive variants.
    Buffer replacement;
    checked(Image::filled({16, 4}, {73, 91, 127, 255}).write_png(logger, replacement));
    checked(File::write_file(replacement.take_data(), File::relative_to(overlay, "marker.png")));
    auto old = root->content().capture();
    checked(renderer->start_frame());
    select("internal");
    checked(painter->render(frame, [&]() -> std::expected<bool, StarException> {
        // Publish after culling metadata and tiles have been acquired, before
        // later layers resolve their texture paths and directive variants.
        checked(root->hot_reload());
        EXPECT_EQ(root->assets_generation(), old.publication());
        return true;
    }));
    EXPECT_EQ(pixels(), withoutBars);
    auto reloaded = paint();
    expect_pixel(reloaded, WIDTH, 41, 33, {0, 91, 0, 255});
    expect_pixel(reloaded, WIDTH, 45, 33, {73, 0, 0, 255});
    // Anchor x = -12: the old image was culled, but the new one reaches x = 4.
    expect_pixel(reloaded, WIDTH, 3, 49, {73, 91, 127, 255});
    expect_pixel(reloaded, WIDTH, 4, 49, {0, 0, 0, 255});
    {
        auto binding = old.bind();
        EXPECT_EQ(paint(), withoutBars);
    }
    EXPECT_EQ(paint(), reloaded);

    auto expectFailure = [&] {
        checked(renderer->start_frame());
        select("internal");
        EXPECT_FALSE(painter->render(frame, {}));
        pixels();
    };
    auto rendering = checked(checked(root->assets())->json("/rendering.config"));
    auto writeRendering = [&](Json const& settings) {
        checked(File::write_file(checked(settings.repr(0, false)),
                                 File::relative_to(overlay, "rendering.config")));
    };
    // A bad reload cannot silently resume with stale settings on the next frame.
    writeRendering(checked(rendering.set("entityBarSize", false)));
    checked(root->hot_reload());
    expectFailure();
    expectFailure();

    // Replace one directive and remove another. A fullbright frame must not inspect
    // the light map multiplier, even when the particle and bar settings are refreshed.
    checked(File::write_file(String(R"({"highlightDirectives":{
        "interesting":{"overlay":"?multiply=0000ff"}}})"),
                             config));
    rendering = checked(rendering.set("entityBarOffset", json("[1,0]")));
    rendering = checked(rendering.set("lightMapMultiplier", false));
    writeRendering(rendering);
    checked(root->hot_reload());
    frame.overheadBars.emplace_back(std::nullopt, 1.f, Color::rgb(255, 128, 0), false);
    frame.overheadBars.back().entityPosition = {34, 21};
    auto refreshed = paint();
    expect_pixel(refreshed, WIDTH, 41, 33, {73, 91, 127, 255});
    expect_pixel(refreshed, WIDTH, 45, 33, {0, 0, 127, 255});
    expect_pixel(refreshed, WIDTH, 66, 9, {0, 0, 0, 255});
    expect_pixel(refreshed, WIDTH, 74, 9, {255, 128, 0, 255});
    frame.overheadBars.clear();

    writeRendering(checked(rendering.set("textParticleFontSize", false)));
    checked(root->hot_reload());
    expectFailure();
    writeRendering(rendering);
    checked(root->reload());
    expect_pixel(paint(), WIDTH, 45, 33, {0, 0, 127, 255});

    // Even an ordinary entity group must surface an invalid multiplier, but an empty scene
    // never needed that setting.
    checked(File::write_file(String(R"({"maxHighlightLevel":false,"highlightDirectives":{}})"),
                             config));
    checked(root->hot_reload());
    expectFailure();
    painter = makePainter();
    frame.entityDrawables.clear();
    frame.foregroundOverlays.clear();
    auto empty = paint();
    expect_pixel(empty, WIDTH, 45, 33, {0, 0, 0, 255});
    frame.entityDrawables.resize(1);
    frame.entityDrawables.front().layers.append(RENDER_LAYER_PLAYER, marker({31, 24}));
    expectFailure();
}

TEST_F(VulkanRendererRegression, RekeyedLayersPreserveOverlappingPixelsAndEntityOrder) {
    DrawablePainter painter(renderer, {});
    WorldRenderData frame;
    frame.entityDrawables.resize(2);
    FrameLayers<EntityDrawableGroup> routes;
    checked(renderer->load_config(json(R"({})")));
    solid("layers", R"({"includeVBTextures":false})");
    for (unsigned vehicleLayer : {10u, 30u, 5u}) {
        frame.prepare_frame();
        auto& first = frame.entityDrawables[0].layers;
        auto& second = frame.entityDrawables[1].layers;
        first.append(20u, Drawable::make_poly(PolyF(RectF(10, 10, 80, 50)), Color::rgb(0, 255, 0)));
        first.append(vehicleLayer,
                     Drawable::make_poly(PolyF(RectF(0, 0, WIDTH, HEIGHT)), Color::rgb(255, 0, 0)));
        second.append(20u,
                      Drawable::make_poly(PolyF(RectF(25, 20, 70, 40)), Color::rgb(0, 0, 255)));
        route_entity_drawables(routes, frame.entityDrawables);
        checked(renderer->start_frame());
        select("layers");
        for (auto const& [key, groups] : routes)
            for (auto const& group : groups)
                for (auto const& drawable : group.drawables.get())
                    checked(painter.draw_drawable_projected(drawable, drawable.position, 1, 1));
        auto image = pixels();
        Pixel const red{255, 0, 0, 255};
        expect_pixel(image, WIDTH, 5, 5, red);
        expect_pixel(image, WIDTH, 15, 15, vehicleLayer > 20u ? red : Pixel{0, 255, 0, 255});
        expect_pixel(image, WIDTH, 45, 32, vehicleLayer > 20u ? red : Pixel{0, 0, 255, 255});
    }
}

TEST_F(VulkanRendererRegression, ProjectedSpriteKeepsMirroredUvsAndEmission) {
    TileTestAssets assets;
    assets.write_png(logger, "sprite.png", Image::filled({7, 3}, Vec4B::filled(255)));
    auto root = assets.open_root();
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    auto drawable = checked(Drawable::make_image(*metadata, "/sprite.png", 1.f, false, {}));
    auto& matrix = drawable.image_part().transformation;
    matrix.scale({-1.5f, 2.f});
    matrix[0][1] = 0.25f;
    matrix.translate({4, -1});
    auto original = drawable;
    DrawablePainter
        painter(renderer,
                std::make_shared<AssetTextureGroup>(*root,
                                                    checked(renderer->create_texture_group())));
    auto tint = Color::rgba(40, 80, 120, 200);
    using enum Drawable::SpriteEmission;
    for (auto emission : {FromFullbright, LightSource, IgnoreFullbright}) {
        for (bool bright : {false, true}) {
            drawable.spriteEmission = emission;
            drawable.fullbright = bright;
            checked(painter.draw_drawable_projected(drawable, {20, 10}, 2, 1, tint));
            auto& submitted = renderer->immediate_primitives();
            ASSERT_EQ(submitted.size(), 1u);
            auto const& quad = std::get<RenderQuad>(submitted.back());
            EXPECT_EQ(quad.a.screenCoordinate, Vec2F(28, 8));
            EXPECT_EQ(quad.b.screenCoordinate, Vec2F(7, 8));
            EXPECT_EQ(quad.c.screenCoordinate, Vec2F(8.5f, 20));
            EXPECT_EQ(quad.d.screenCoordinate, Vec2F(29.5f, 20));
            EXPECT_EQ(quad.b.textureCoordinate, Vec2F(7, 0));
            EXPECT_EQ(quad.d.textureCoordinate, Vec2F(0, 3));
            EXPECT_EQ(quad.c.color, tint.to_rgba());
            float expected =
                bright ? (emission == IgnoreFullbright ? 0.f : -RenderVertex::EMISSIVE_MAGNITUDE)
                       : (emission == LightSource ? RenderVertex::EMISSIVE_MAGNITUDE : 1.f);
            EXPECT_EQ(quad.a.param1, expected);
            EXPECT_EQ(drawable.image_part(), original.image_part());
            EXPECT_EQ(drawable.color, original.color);
            submitted.clear();
        }
    }
}

TEST_F(VulkanRendererRegression, ProjectedDrawableEdgesAndVertices) {
    DrawablePainter painter(renderer, {});
    RectF const viewport(0, 0, WIDTH, HEIGHT);
    auto const red = Color::rgb(255, 0, 0);
    auto const green = Color::rgb(0, 255, 0);
    auto const blue = Color::rgb(0, 0, 255);
    auto const yellow = Color::rgb(255, 255, 0);
    checked(renderer->load_config(json(R"({})")));
    solid("geometry", R"({"includeVBTextures":false})");

    for (float zoom : {1.0f, 2.0f}) {
        SCOPED_TRACE(testing::Message() << "zoom " << zoom);
        checked(renderer->start_frame());
        select("geometry");
        quad(WIDTH, HEIGHT, {0, 0, 0, 255});
        checked(renderer->flush());
        auto& submitted = renderer->immediate_primitives();
        ASSERT_TRUE(submitted.empty());
        auto stroke = [&](Vec2F start, Vec2F end, Color const& color, bool fullbright,
                          std::optional<Color> tail = {}, float width = 8.0f) {
            float scale = TILE_PIXELS * zoom;
            Drawable::LinePart part{Line2F({}, (end - start) / scale), width, tail};
            painter.draw_projected_line(part, color, fullbright, start, scale, zoom,
                                        std::cref(viewport));
        };
        // All three centerlines miss the viewport; the projected strokes do not.
        stroke({12, -1}, {72, -1}, red, false, blue);
        stroke({WIDTH + 1, 12}, {WIDTH + 1, 52}, green, true);
        stroke({30, HEIGHT + 1}, {70, HEIGHT + 11}, blue, false, {}, -8.0f);
        stroke({12, -1 - 4 * zoom}, {72, -1 - 4 * zoom}, red, true);
        stroke({-10, 20}, {-1, 20}, red, true);  // Broad bound overlaps, but the butt cap misses.
        stroke({-400, 20}, {-390, 20}, red, true);  // Fully outside even the broad bound.
        ASSERT_EQ(submitted.size(), 3u);
        auto const& gradient = std::get<RenderQuad>(submitted[0]);
        auto expectCorner = [](RenderVertex const& vertex, float x, float y) {
            EXPECT_FLOAT_EQ(vertex.screenCoordinate.x(), x);
            EXPECT_FLOAT_EQ(vertex.screenCoordinate.y(), y);
        };
        expectCorner(gradient.a, 12, -1 + 4 * zoom);
        expectCorner(gradient.b, 12, -1 - 4 * zoom);
        expectCorner(gradient.c, 72, -1 - 4 * zoom);
        expectCorner(gradient.d, 72, -1 + 4 * zoom);
        EXPECT_EQ(gradient.a.color, red.to_rgba());
        EXPECT_EQ(gradient.b.color, red.to_rgba());
        EXPECT_EQ(gradient.c.color, blue.to_rgba());
        EXPECT_EQ(gradient.d.color, blue.to_rgba());
        EXPECT_EQ(gradient.a.param1, 1.0f);
        EXPECT_EQ(std::get<RenderQuad>(submitted[1]).a.param1, 0.0f);

        auto polygon = Drawable::make_poly(PolyF{{-2, -2}, {3, -1}, {2, 2}, {-3, 1}}, yellow);
        polygon.fullbright = false;  // Polygons retain their historical fixed zero light parameter.
        checked(painter.draw_drawable_projected(polygon, {48, 34}, 4, zoom));
        ASSERT_EQ(submitted.size(), 4u);
        auto const& poly = std::get<RenderPoly>(submitted[3]);
        EXPECT_FALSE(poly.texture);
        std::array<Vec2F, 4> const expected{{{40, 26}, {60, 30}, {56, 42}, {36, 38}}};
        ASSERT_EQ(poly.vertexes.size(), expected.size());
        for (std::size_t i = 0; i != expected.size(); ++i) {
            EXPECT_EQ(poly.vertexes[i].screenCoordinate, expected[i]);
            EXPECT_EQ(poly.vertexes[i].textureCoordinate, Vec2F());
            EXPECT_EQ(poly.vertexes[i].color, yellow.to_rgba());
            EXPECT_EQ(poly.vertexes[i].param1, 0.0f);
        }
        auto image = pixels();
        expect_pixel(image, WIDTH, 42, 0, {125, 0, 130, 255});
        expect_pixel(image, WIDTH, 42, static_cast<unsigned>(4 * zoom - 1), {0, 0, 0, 255});
        expect_pixel(image, WIDTH, WIDTH - 1, 30, {0, 255, 0, 255});
        expect_pixel(image, WIDTH, 32, HEIGHT - 1, {0, 0, 255, 255});
        expect_pixel(image, WIDTH, 48, 34, {255, 255, 0, 255});
    }
}

TEST_F(VulkanRendererRegression, UnsupportedOutputKeepsLastGoodModeAndFrame) {
    checked(renderer->load_config(json(R"({})")));
    solid("window", R"({"includeVBTextures":false})");
    RenderPreferences prefs;
    RenderOutputSettings previous{RenderOutputMode::Legacy, 1, 250, 900};
    checked(prefs.apply_output(*renderer, previous));
    auto saved = json(
        R"({"renderOutput":"hdr10","renderExposure":2,"hdrPaperWhite":250,"hdrPeakLuminance":900,"vsync":true,"renderFpsLimit":0})");
    checked(prefs.observe(saved));
    auto rejected = prefs.apply_output(*renderer, prefs.output);
    ASSERT_FALSE(rejected);
    EXPECT_TRUE(rejected.error().is<OutputPreferenceRejected>());
    EXPECT_FALSE(prefs.outputNotice.empty());
    checked(prefs.observe(saved));
    EXPECT_EQ(prefs.output, previous);
    checked(prefs.apply_output(*renderer, prefs.output));
    checked(renderer->start_frame());
    select("window");
    pattern(WIDTH, HEIGHT);
    expect_pattern(pixels());
}

TEST_F(VulkanRendererRegression, OutputChangeInsideFrameIsNotAPreferenceRejection) {
    RenderPreferences prefs;
    checked(renderer->start_frame());
    auto rejected = prefs.apply_output(*renderer, {RenderOutputMode::Sdr});
    ASSERT_FALSE(rejected);
    EXPECT_FALSE(rejected.error().is<OutputPreferenceRejected>());
    EXPECT_TRUE(prefs.outputNotice.empty());
    quad(WIDTH, HEIGHT, {255, 0, 0, 255});
    expect_pixel(pixels(), WIDTH, 2, 2, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, NativeAllocationFailureCleansUpAndAllowsRecreation) {
    renderer.reset();
    // A fresh allocator cannot satisfy the first image with an existing block.
    // Fail every native attempt, including VMA's smaller-block and memory-type fallbacks.
    vk.failDeviceAllocations = true;
    auto failed = VulkanRenderer::create(logger, *window, false);
    vk.failDeviceAllocations = false;
    ASSERT_GT(vk.failedDeviceAllocations, 0u);
    ASSERT_FALSE(failed);
    EXPECT_TRUE(failed.error().is<RendererException>());
    EXPECT_TRUE(std::string_view(failed.error().what()).starts_with("(VulkanAllocationFailure)"))
        << failed.error().what();
    EXPECT_EQ(vk.device, VK_NULL_HANDLE);
    EXPECT_EQ(vk.messenger, VK_NULL_HANDLE);

    renderer = checked(VulkanRenderer::create(logger, *window, false));
    checked(renderer->set_screen_size({WIDTH, HEIGHT}));
    checked(renderer->start_frame());
    quad(WIDTH, HEIGHT, {255, 0, 0, 255});
    expect_pixel(pixels(), WIDTH, 2, 2, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, DeviceSamplersPreserveSamplingAndRetry) {
    using TA = TextureAddressing;
    using TF = TextureFiltering;
    constexpr std::array MODES{std::pair{TA::Clamp, TF::Nearest}, std::pair{TA::Wrap, TF::Nearest},
                               std::pair{TA::Clamp, TF::Linear}, std::pair{TA::Wrap, TF::Linear}};
    constexpr std::array<std::array<unsigned char, 3>, 4> EXPECTED{{
        {0, 255, 255},
        {0, 0, 0},
        {64, 255, 255},
        {64, 64, 128},
    }};
    constexpr unsigned STRIPE = WIDTH / MODES.size();
    Image image(2, 2);
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 2; ++x)
            image.set32(x, y, Vec4B(x * 255, y * 255, 73, 255));

    for (unsigned generation = 0; generation < 2; ++generation) {
        SCOPED_TRACE(generation);
        EXPECT_EQ(vk.createdSamplers, generation * 4 + 1);
        vk.failNextSampler = true;
        auto failed = renderer->create_texture(image, TA::Wrap, TF::Linear);
        ASSERT_FALSE(failed);
        EXPECT_TRUE(
            std::string_view(failed.error().what()).starts_with("(VulkanAllocationFailure)"))
            << failed.error().what();
        EXPECT_EQ(vk.failedSamplers, generation + 1);

        for (unsigned repeat = 0; repeat < 64; ++repeat)
            for (auto [addressing, filtering] : MODES)
                checked(renderer->create_texture(image, addressing, filtering));

        renderer->set_multi_texturing_enabled(false);
        effect("samplerPixels", json("{}"), R"(
            float stripe = fract(uv.x * 4.0);
            float coord = stripe < 0.333333 ? 0.375 : stripe < 0.666667 ? 1.375 : 1.0;
            outColor = texture(texture0, vec2(coord));
        )");
        checked(renderer->start_frame());
        select("samplerPixels");
        TexturePtr retained;
        for (unsigned mode = 0; mode < MODES.size(); ++mode) {
            auto [addressing, filtering] = MODES[mode];
            retained = checked(renderer->create_texture(image, addressing, filtering));
            renderer->render(
                RenderQuad(retained, RectF(mode * STRIPE, 0, (mode + 1) * STRIPE, HEIGHT)));
        }
        auto frame = pixels();
        for (unsigned mode = 0; mode < EXPECTED.size(); ++mode) {
            for (unsigned sample = 0; sample < EXPECTED[mode].size(); ++sample) {
                auto value = EXPECTED[mode][sample];
                unsigned x = mode * STRIPE + (2 * sample + 1) * STRIPE / 6;
                expect_pixel(frame, WIDTH, x, HEIGHT / 2, {value, value, 73, 255});
            }
        }

        EXPECT_EQ(vk.createdSamplers, (generation + 1) * 4);
        renderer.reset();
        EXPECT_NE(vk.device, VK_NULL_HANDLE);  // The outstanding image still owns the device.
        EXPECT_EQ(vk.destroyedSamplers, generation * 4);
        retained.reset();
        EXPECT_EQ(vk.device, VK_NULL_HANDLE);
        EXPECT_EQ(vk.destroyedSamplers, (generation + 1) * 4);
        if (generation == 0) {
            renderer = checked(VulkanRenderer::create(logger, *window, false));
            checked(renderer->set_screen_size({WIDTH, HEIGHT}));
        }
    }
}

TEST_F(VulkanRendererRegression, NativeReadbackReturnsCoherentRgbaPixels) {
    checked(renderer->load_config(json(R"({})")));
    solid("window", R"({"includeVBTextures":false})");
    checked(renderer->start_frame());
    select("window");
    pattern(WIDTH, HEIGHT);
    checked(renderer->finish_frame());
    ImDrawData empty;
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    auto image = checked(native.capture_frame(empty, {WIDTH, HEIGHT}));
    ASSERT_EQ(image.size(), Vec2U(WIDTH, HEIGHT));
    EXPECT_EQ(image.get32(WIDTH / 4, HEIGHT / 4), Vec4B(255, 0, 0, 255));
    EXPECT_EQ(image.get32(WIDTH * 3 / 4, HEIGHT / 4), Vec4B(0, 255, 0, 255));
    EXPECT_EQ(image.get32(WIDTH * 3 / 4, HEIGHT * 3 / 4), Vec4B(0, 0, 255, 255));
}

TEST_F(VulkanRendererRegression, UploadWrapAndSpillKeepEarlierDrawsAndDynamicUniforms) {
    effect("shade", json(R"({"includeVBTextures":false,
        "effectParameters":{"amount":{"uniform":"amount","type":"float","default":1.0}}})"),
           "outColor = vec4(amount, 0, 1.0 - amount, 1);");
    // More than one ring of uploads in a single command buffer. Alternate
    // large and small frames to reuse both command slots and wrap the cursor.
    constexpr unsigned STRIPE = WIDTH / 4;
    for (unsigned round = 0; round < 6; ++round) {
        SCOPED_TRACE(round);
        checked(renderer->start_frame());
        auto size = round % 2 ? Vec2U(512, 512) : Vec2U(1024, 1025);
        for (unsigned i = 0; i < 2; ++i) {
            bool green = (round + i) % 2;
            auto texture = checked(renderer->create_texture(
                Image::filled(size, green ? Vec4B(0, 255, 0, 255) : Vec4B(255, 0, 0, 255))));
            renderer->render(RenderQuad(texture, RectF(i * STRIPE, 0, (i + 1) * STRIPE, HEIGHT)));
            checked(renderer->flush());
        }
        select("shade");
        for (unsigned i = 2; i < 4; ++i) {
            checked(renderer->set_effect_parameter("amount", float((round + i) % 2)));
            renderer->render(RenderQuad(RectF(i * STRIPE, 0, (i + 1) * STRIPE, HEIGHT)));
            checked(renderer->flush());
        }
        auto image = pixels();
        for (unsigned i = 0; i < 4; ++i) {
            bool odd = (round + i) % 2;
            Pixel red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255};
            expect_pixel(image, WIDTH, i * STRIPE + STRIPE / 2, HEIGHT / 2,
                         i < 2 ? (odd ? green : red) : (odd ? red : blue));
        }
    }
}

TEST_F(VulkanRendererRegression, DeferredTextureUploadsOwnTheirPixelData) {
    for (auto format : {PixelFormat::RGBA32, PixelFormat::RGBA_F, PixelFormat::RGB24,
                        PixelFormat::BGR24, PixelFormat::BGRA32, PixelFormat::RGB_F}) {
        Image source(1, 1, format);
        auto bytes = source.span();
        if (format == PixelFormat::RGB_F || format == PixelFormat::RGBA_F) {
            constexpr std::array<float, 4> COLOR{1, 0, 0, 1};
            std::memcpy(bytes.data(), COLOR.data(), bytes.size());
        } else {
            std::ranges::fill(bytes, 0);
            bytes[format == PixelFormat::BGR24 || format == PixelFormat::BGRA32 ? 2 : 0] = 255;
            if (bytes.size() == 4)
                bytes[3] = 255;
        }
        auto texture = checked(renderer->create_texture(source));
        std::ranges::fill(bytes, 0);
        checked(renderer->start_frame());
        renderer->render(RenderQuad(texture, RectF(0, 0, WIDTH, HEIGHT)));
        expect_pixel(pixels(), WIDTH, WIDTH / 2, HEIGHT / 2, {255, 0, 0, 255});
    }
    auto empty = checked(renderer->create_texture(Image{}));
    checked(renderer->start_frame());
    renderer->render(render_flat_rect(RectF(0, 0, WIDTH, HEIGHT), {0, 255, 0, 255}));
    renderer->render(RenderQuad(empty, RectF(0, 0, WIDTH, HEIGHT)));
    expect_pixel(pixels(), WIDTH, WIDTH / 2, HEIGHT / 2, {0, 255, 0, 255});
}

TEST_F(VulkanRendererRegression, SpriteSubmissionOrderAndReuse) {
    constexpr std::array<Pixel, 8> COLORS{{
        {255, 0, 0, 255},
        {0, 255, 0, 255},
        {0, 0, 255, 255},
        {255, 255, 0, 255},
        {255, 0, 255, 255},
        {0, 255, 255, 255},
        {255, 128, 0, 255},
        {255, 255, 255, 255},
    }};
    constexpr Vec4B HALF{255, 255, 255, 128};
    renderer->set_multi_texturing_enabled(true);
    std::array<TexturePtr, COLORS.size()> textures;
    for (unsigned i = 0; i < COLORS.size(); ++i) {
        auto const& [r, g, b, a] = COLORS[i];
        textures[i] = checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(r, g, b, a))));
    }

    auto retained = checked(renderer->create_render_buffer());
    List<RenderPrimitive> sprites{RenderQuad(textures[0], RectF(0, 0, 24, 16), HALF)};
    checked(retained->set(sprites));
    auto other = checked(renderer->create_render_buffer());
    List<RenderPrimitive> replacement{RenderQuad(textures[1], RectF(24, 0, 48, 16))};
    checked(other->set(replacement));
    auto top = Mat3F::identity();
    top.translate(Vec2F(0, 48));
    auto middle = top;
    middle.translate(Vec2F(24, 0));
    auto right = middle;
    right.translate(Vec2F(24, 0));

    auto over = [](Pixel source, Pixel destination) {
        for (unsigned c = 0; c < 3; ++c)
            destination[c] = (128 * source[c] + 127 * destination[c] + 127) / 255;
        return destination;
    };

    using Clock = std::chrono::steady_clock;
    constexpr unsigned WARMUP = 2;
    unsigned const frames = std::getenv("ASTERBOUND_VK_STATS") ? WARMUP + 24 : 1;
    for (unsigned frame = 0; frame < frames; ++frame) {
        SCOPED_TRACE(frame);
        checked(renderer->start_frame());
        auto start = frame >= WARMUP ? Clock::now() : Clock::time_point{};
        for (unsigned row = 0; row < 8; ++row) {
            for (unsigned column = 0; column < 24; ++column) {
                unsigned x = column * 4, y = row * 6;
                renderer->render(RenderQuad(textures[(row + column) % textures.size()],
                                            RectF(x, y, x + 4, y + 6)));
            }
        }

        // The same red stripe goes below all eight verticals, then above them.
        // Grouping by texture across an intersection reverses one of the two.
        renderer->render(RenderQuad(textures[0], RectF(0, 12, WIDTH, 18), HALF));
        for (unsigned i = 0; i < textures.size(); ++i) {
            unsigned x = 12 * i + 4;
            renderer->render(RenderQuad(textures[i], RectF(x, 0, x + 4, 48), HALF));
        }
        renderer->render(RenderQuad(textures[0], RectF(0, 30, WIDTH, 36), HALF));
        renderer->render(RenderQuad(textures[2], RectF(0, 48, WIDTH, HEIGHT)));
        checked(renderer->flush());

        // Repeated translucent draws must accumulate even with identical bindings.
        for (unsigned i = 0; i < 3; ++i) {
            renderer->render(RenderQuad(textures[0], RectF(0, 0, 24, 16), HALF));
            checked(renderer->flush(top));
        }
        checked(renderer->render_buffer(retained, middle));
        checked(renderer->render_buffer(retained, middle));
        checked(renderer->render_buffer(retained, right));
        checked(renderer->render_buffer(other, right));
        checked(renderer->finish_frame());
        if (frame >= WARMUP) {
            auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start);
            std::fprintf(stderr, "sprite_us=%.3f\n", elapsed.count());
        }

        auto image = present_pixels();
        for (unsigned row = 0; row < 8; ++row) {
            for (unsigned column = 0; column < 24; ++column) {
                Pixel expected = COLORS[(row + column) % COLORS.size()];
                if (row == 2)
                    expected = over(COLORS[0], expected);
                if (column % 3 == 1)
                    expected = over(COLORS[column / 3], expected);
                if (row == 5)
                    expected = over(COLORS[0], expected);
                expect_pixel(image, WIDTH, column * 4 + 2, row * 6 + 3, expected, 2);
            }
        }
        expect_pixel(image, WIDTH, 12, 56, {224, 0, 31, 255});
        expect_pixel(image, WIDTH, 36, 56, {192, 0, 63, 255});
        expect_pixel(image, WIDTH, 60, 56, {128, 0, 127, 255});
        expect_pixel(image, WIDTH, 84, 56, COLORS[1]);
    }
}

TEST_F(VulkanRendererRegression, SpriteOrderAcrossShaderUniformScissorAndPrimitiveChanges) {
    renderer->set_multi_texturing_enabled(true);
    // The shader folds the right half onto the left. Disjoint input rectangles
    // are not evidence of independent fragments for an arbitrary mod effect.
    auto config = json(R"({"effectParameters":{
        "gain":{"uniform":"gain","type":"float","default":1.0}}})");
    checked(renderer->load_effect_config("fold", config,
                                         {{"vertex", R"(#version 450
layout(location=0) in vec2 vertexPosition;
layout(location=2) in vec4 vertexColor;
layout(location=0) out vec4 tint;
void main() {
    vec2 p = vertexPosition;
    if (p.x >= screenSize.x * 0.5) p.x -= screenSize.x * 0.5;
    gl_Position = vec4(p / screenSize * 2.0 - 1.0, 0, 1);
    tint = vertexColor;
}
)"},
                                          {"fragment", R"(#version 450
layout(location=0) in vec4 tint;
layout(location=0) out vec4 outColor;
void main() { outColor = vec4(tint.rgb * gain, tint.a); }
)"}}));
    constexpr Vec4B RED{255, 0, 0, 255}, GREEN{0, 255, 0, 255}, BLUE{0, 0, 255, 255};
    auto a = checked(renderer->create_texture(Image::filled({1, 1}, RED)));
    auto b = checked(renderer->create_texture(Image::filled({1, 1}, BLUE)));

    checked(renderer->start_frame());
    quad(WIDTH, HEIGHT, {16, 32, 64, 255});
    renderer->render(RenderQuad(a, RectF(0, 0, 48, 24)));
    renderer->render(RenderTriangle({0, 0}, {48, 0}, {0, 24}, GREEN));
    renderer->render(RenderQuad(a, RectF(12, 0, 24, 24)));
    checked(renderer->set_scissor_rect(RectI(6, 36, 42, 60)));
    select("fold");
    checked(renderer->set_effect_parameter("gain", 0.5f));
    renderer->render(RenderQuad(a, RectF(4, 32, 20, 44), RED));
    checked(renderer->set_effect_parameter("gain", 0.5f));
    renderer->render(RenderQuad(a, RectF(28, 32, 44, 44), GREEN));
    checked(renderer->set_effect_parameter("gain", 0.25f));
    renderer->render(RenderQuad(b, RectF(60, 32, 84, 44), BLUE));
    checked(renderer->set_effect_parameter("gain", 1.0f));
    renderer->render(RenderQuad(a, RectF(4, 48, 20, 64), RED));
    renderer->render(RenderQuad(b, RectF(60, 48, 84, 64), BLUE));
    renderer->render(RenderQuad(a, RectF(28, 48, 44, 64), RED));
    checked(renderer->set_scissor_rect({}));
    renderer->render(RenderQuad(a, RectF(4, 24, 44, 28), GREEN));

    auto image = pixels();
    expect_pixel(image, WIDTH, 4, 4, {0, 255, 0, 255});
    expect_pixel(image, WIDTH, 16, 4, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 36, 20, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 4, 26, {0, 255, 0, 255});
    expect_pixel(image, WIDTH, 8, 40, {128, 0, 0, 255});
    expect_pixel(image, WIDTH, 16, 40, {0, 0, 64, 255});
    expect_pixel(image, WIDTH, 32, 40, {0, 0, 64, 255});
    expect_pixel(image, WIDTH, 40, 40, {0, 128, 0, 255});
    expect_pixel(image, WIDTH, 16, 52, {0, 0, 255, 255});
    expect_pixel(image, WIDTH, 32, 52, {255, 0, 0, 255});
    for (auto [x, y] : std::array{std::pair{5u, 40u}, std::pair{42u, 40u}, std::pair{16u, 35u},
                                  std::pair{32u, 60u}, std::pair{72u, 52u}})
        expect_pixel(image, WIDTH, x, y, {16, 32, 64, 255});
}

TEST_F(VulkanRendererRegression, VertexTextureSlotsKeepWhiteFallbackAndDistinctPixels) {
    constexpr Pixel WHITE{255, 255, 255, 255};
    constexpr std::array<Pixel, 4> COLORS{{
        {255, 0, 0, 255},
        {0, 255, 0, 255},
        {0, 0, 255, 255},
        {255, 255, 0, 255},
    }};
    constexpr unsigned STRIPE = WIDTH / COLORS.size();
    renderer->set_multi_texturing_enabled(true);
    effect("slots", json("{}"), R"(
        int slot = int(uv.x * 4.0);
        vec2 point = vec2(0.5);
        outColor = slot == 0 ? texture(texture0, point)
                 : slot == 1 ? texture(texture1, point)
                 : slot == 2 ? texture(texture2, point)
                             : texture(texture3, point);
    )");
    std::array<TexturePtr, COLORS.size()> textures;
    for (unsigned slot = 0; slot < COLORS.size(); ++slot) {
        auto const& [r, g, b, a] = COLORS[slot];
        textures[slot] =
            checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(r, g, b, a))));
    }

    checked(renderer->start_frame());
    select("slots");
    quad(WIDTH, HEIGHT / 4);
    checked(renderer->flush());
    renderer->render(RenderQuad(textures[0], RectF(0, HEIGHT / 4, WIDTH, HEIGHT / 2)));
    checked(renderer->flush());
    for (unsigned slot = 0; slot < COLORS.size(); ++slot)
        renderer->render(RenderQuad(textures[slot],
                                    RectF(slot * STRIPE, HEIGHT / 2, (slot + 1) * STRIPE, HEIGHT)));

    auto image = pixels();
    for (unsigned slot = 0; slot < COLORS.size(); ++slot) {
        auto x = slot * STRIPE + STRIPE / 2;
        expect_pixel(image, WIDTH, x, HEIGHT / 8, WHITE);
        expect_pixel(image, WIDTH, x, 3 * HEIGHT / 8, slot == 0 ? COLORS[0] : WHITE);
        expect_pixel(image, WIDTH, x, 3 * HEIGHT / 4, COLORS[slot]);
    }
}

TEST_F(VulkanRendererRegression, AtlasAcceptsNewPixelsBetweenBatchesInOneFrame) {
    auto group =
        checked(renderer->create_texture_group(TextureGroupSize::Small, TextureFiltering::Nearest));
    auto first = checked(group->create(Image::filled({8, 8}, Vec4B(255, 0, 0, 255))));
    checked(renderer->start_frame());
    renderer->render(RenderQuad(first, RectF(0, 0, WIDTH / 2, HEIGHT)));
    checked(renderer->flush());

    // This queues another patch on the same atlas page after the first draw.
    auto second = checked(group->create(Image::filled({8, 8}, Vec4B(0, 255, 0, 255))));
    renderer->render(RenderQuad(second, RectF(WIDTH / 2, 0, WIDTH, HEIGHT)));
    auto image = pixels();
    expect_pixel(image, WIDTH, WIDTH / 4, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 3 * WIDTH / 4, HEIGHT / 2, {0, 255, 0, 255});
}

TEST_F(VulkanRendererRegression, ThreadedEffectTextureRejectsMalformedViewsInOrder) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "upload", json(R"({
        "effectTextures":{"map":{"textureUniform":"sampleMap"}},
        "effectParameters":{"mode":{"type":"int","uniform":"probeMode","default":1}}
    })"),
           R"(
        vec4 sampleValue = texelFetch(sampleMap, ivec2(0), 0);
        outColor = vec4(sampleValue.rgb + (1.0 - sampleValue.a) * vec3(1, 0, 1), 1);
    )");
    constexpr unsigned STRIPE = WIDTH / 4;
    auto draw = [&](unsigned stripe) {
        threaded.render(RenderQuad(RectF(stripe * STRIPE, 0, (stripe + 1) * STRIPE, HEIGHT),
                                   Vec4B::filled(255)));
    };
    auto red = Image::filled({1, 1}, {255, 0, 0, 255});
    auto green = Image::filled({1, 1}, {0, 255, 0, 255});
    checked(threaded.start_frame());
    ASSERT_TRUE(checked(threaded.switch_effect_config("upload")));
    checked(threaded.set_effect_texture("map", red));
    draw(0);

    constexpr std::array<std::uint8_t, 5> BROKEN{0, 0, 255, 255, 0};
    ImageView invalid(red);
    invalid.data = BROKEN;
    auto oversized = threaded.set_effect_texture("map", invalid);
    ASSERT_FALSE(oversized);
    EXPECT_NE(oversized.error().what().find("byte count"), std::string::npos);
    invalid.data = std::span(BROKEN).first(3);
    EXPECT_FALSE(threaded.set_effect_texture("map", invalid));
    invalid.size = {0, 1};
    EXPECT_FALSE(threaded.set_effect_texture("map", invalid));
    invalid.data = {};
    constexpr unsigned MAX = std::numeric_limits<unsigned>::max();
    invalid.size = {MAX, MAX};
    auto overflow = threaded.set_effect_texture("map", invalid);
    ASSERT_FALSE(overflow);
    EXPECT_NE(overflow.error().what().find("addressable storage"), std::string::npos);
    draw(1);

    checked(threaded.set_effect_texture("map", green));
    draw(2);
    ImageView empty;
    empty.size = {0, 3};
    checked(threaded.set_effect_texture("map", empty));
    draw(3);
    checked(threaded.finish_frame());
    auto ticket = threaded.frame_ticket();
    checked(threaded.consume_frame(ticket));
    auto frame = present_pixels();
    checked(threaded.retire(ticket));
    expect_pixel(frame, WIDTH, STRIPE / 2, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 3 * STRIPE / 2, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 5 * STRIPE / 2, HEIGHT / 2, {0, 255, 0, 255});
    expect_pixel(frame, WIDTH, 7 * STRIPE / 2, HEIGHT / 2, {255, 0, 255, 255});

    ASSERT_TRUE(checked(threaded.switch_effect_config("upload")));
    checked(threaded.set_effect_parameter("mode", 1.5f));
    auto failure = threaded.drain();
    ASSERT_FALSE(failure);
    ASSERT_NE(failure.error().what().find("parameter type mismatch"), std::string::npos);
    auto rejectedAfterFailure = threaded.set_effect_texture("map", invalid);
    ASSERT_FALSE(rejectedAfterFailure);
    EXPECT_EQ(rejectedAfterFailure.error().what(), failure.error().what());

    ThreadedRenderer released(renderer, dispatcher);
    checked(released.release_resources());
    auto rejectedAfterRelease = released.set_effect_texture("map", invalid);
    ASSERT_FALSE(rejectedAfterRelease);
    EXPECT_NE(rejectedAfterRelease.error().what().find("released"), std::string::npos);
}

TEST_F(VulkanRendererRegression, ThreadedEffectTextureSnapshotsSlotLayoutChanges) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "upload", json(R"({"effectTextures":{"map":{"textureUniform":"sampleMap"}}})"),
           R"(
        ivec2 point = ivec2(textureSize(sampleMap, 0).x - 1, 0);
        outColor = texelFetch(sampleMap, point, 0);
    )");
    auto verifyUpload = [&](Image source, Pixel expected) {
        checked(threaded.start_frame());
        ASSERT_TRUE(checked(threaded.switch_effect_config("upload")));
        checked(threaded.set_effect_texture("map", source));
        threaded.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
        checked(threaded.finish_frame());
        // Reuse and then free the producer's memory before main replays the command.
        std::ranges::fill(source.span(), 0);
        source = Image();
        auto ticket = threaded.frame_ticket();
        checked(threaded.consume_frame(ticket));
        auto frame = present_pixels();
        checked(threaded.retire(ticket));
        expect_pixel(frame, WIDTH, WIDTH / 2, HEIGHT / 2, expected);
    };
    auto wide = Image::filled({2, 1}, {255, 0, 0, 255});
    wide.set32(1, 0, {0, 255, 0, 255});
    verifyUpload(Image::filled({1, 1}, {255, 0, 0, 255}), {255, 0, 0, 255});
    verifyUpload(std::move(wide), {0, 255, 0, 255});
    verifyUpload(Image::filled({1, 1}, {0, 0, 255, 255}), {0, 0, 255, 255});
    verifyUpload(Image::filled({1, 1}, {255, 255, 0, 255}), {255, 255, 0, 255});
    verifyUpload(float_image({1, 1}, std::array<RgbF, 1>{RgbF{0, 1, 1}}), {0, 255, 255, 255});
    verifyUpload(Image::filled({1, 1}, {255, 0, 0, 255}, PixelFormat::BGRA32), {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, EffectTextureReplacementPreservesTheEarlierBatch) {
    effect("replacement", json(R"({"effectTextures":{"map":{"textureUniform":"sampleMap"}}})"),
           "outColor = texture(sampleMap, uv);");
    auto first = Image::filled({1, 1}, Vec4B(255, 0, 0, 255));
    auto second = Image::filled({1, 1}, Vec4B(0, 0, 255, 255));
    checked(renderer->start_frame());
    select("replacement");
    checked(renderer->set_effect_texture("map", ImageView(first)));
    renderer->render(RenderQuad(RectF(0, 0, WIDTH / 2, HEIGHT), Vec4B::filled(255)));
    checked(renderer->set_effect_texture("map", ImageView(second)));
    renderer->render(RenderQuad(RectF(WIDTH / 2, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
    auto image = pixels();
    expect_pixel(image, WIDTH, WIDTH / 4, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, 3 * WIDTH / 4, HEIGHT / 2, {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, LightMapUploadsTrackPhysicalImageHistory) {
    effect("lighting", json(R"({"effectTextures":{"lightMap":{"textureUniform":"map"}}})"),
           "outColor = texture(map, uv);");
    constexpr unsigned W = 12, H = 8;
    constexpr RgbF RED{1, 0, 0}, GREEN{0, 1, 0}, BLUE{0, 0, 1};
    std::array<RgbF, W * H> texels;
    texels.fill(RED);
    texels[0] = BLUE;
    texels[W * H - 1] = GREEN;
    auto& copies = vk.lightMapUploads.emplace();
    std::size_t uploaded = 0, full = 0;
    auto draw = [&](unsigned x, unsigned y, unsigned w, unsigned h) {
        SCOPED_TRACE(testing::Message() << x << ',' << y << " + " << w << 'x' << h);
        checked(renderer->start_frame());
        select("lighting");
        copies.clear();
        checked(renderer->set_effect_texture("lightMap", float_image({W, H}, texels)));
        EXPECT_EQ(copies.size(), w ? 1u : 0u);
        VkImage target = VK_NULL_HANDLE;
        if (!copies.empty()) {
            target = copies.front().image;
            auto const& region = copies.front().region;
            EXPECT_EQ(region.imageOffset.x, static_cast<int>(x));
            EXPECT_EQ(region.imageOffset.y, static_cast<int>(y));
            EXPECT_EQ(region.imageExtent.width, w);
            EXPECT_EQ(region.imageExtent.height, h);
            uploaded += region.imageExtent.width * region.imageExtent.height * sizeof(RgbaF);
        }
        full += W * H * sizeof(RgbaF);
        quad(WIDTH, HEIGHT);
        auto frame = pixels();
        for (unsigned row = 0; row < H; ++row)
            for (unsigned col = 0; col < W; ++col) {
                auto const& rgb = texels[row * W + col];
                expect_pixel(frame, WIDTH, col * 8 + 4, row * 8 + 4,
                             {quantize_byte(rgb[0]), quantize_byte(rgb[1]), quantize_byte(rgb[2]),
                              255});
            }
        return target;
    };

    auto first = draw(0, 0, W, H);
    texels[2 * W + 6] = GREEN;
    auto second = draw(0, 0, W, H);
    EXPECT_NE(first, second);
    texels[4 * W + 4] = BLUE;
    texels[3 * W + 5] = GREEN;
    // The first image also needs the previous frame's edit at (6, 2).
    EXPECT_EQ(draw(4, 2, 3, 3), first);
    texels[4 * W + 4] = texels[3 * W + 5] = texels[2 * W + 6] = RED;
    EXPECT_EQ(draw(6, 2, 1, 1), second);
    draw(0, 0, 0, 0);  // Identical to the pinned binding.
    texels[2 * W + 6] = texels[3 * W + 5] = GREEN;
    texels[4 * W + 4] = BLUE;
    draw(0, 0, 0, 0);  // Identical only to the recycled first image.
    texels[4 * W + 4] = texels[3 * W + 5] = texels[2 * W + 6] = RED;
    texels[W * (H - 1)] = texels[W * H - 1] = BLUE;
    EXPECT_EQ(draw(0, H - 1, W, 1), second);
    if (std::getenv("ASTERBOUND_VK_STATS"))
        std::fprintf(stderr, "lightmap_upload_bytes=%zu full_bytes=%zu\n", uploaded, full);
}

TEST_F(VulkanRendererRegression, LightMapReplacementRetriesAndHonorsBudgets) {
    effect("lighting", json(R"({
        "effectTextures":{"lightMap":{"textureUniform":"map","textureAddressing":"wrap"}}
    })"),
           "outColor = texture(map, uv);");
    ResourceBudget budget;
    auto ledger = std::make_shared<ResourceLedger>();
    checked(renderer->set_resource_budget(budget, ledger));
    auto red = float_image({2, 1}, std::array<RgbF, 2>{{{1, 0, 0}, {1, 0, 0}}});
    auto blue = float_image({2, 1}, std::array<RgbF, 2>{{{0, 0, 1}, {0, 0, 1}}});
    checked(renderer->start_frame());
    select("lighting");
    vk.failNextSampler = true;
    EXPECT_FALSE(renderer->set_effect_texture("lightMap", red));
    EXPECT_EQ(vk.failedSamplers, 1u);
    EXPECT_EQ(ledger->usage().imageBytes, 0u);
    checked(renderer->set_effect_texture("lightMap", red));
    ImageView invalid(blue);
    invalid.data = invalid.data.first(invalid.data.size() - 1);
    EXPECT_FALSE(renderer->set_effect_texture("lightMap", invalid));
    quad(WIDTH / 2, HEIGHT);
    checked(renderer->set_effect_texture("lightMap", blue));
    renderer->render(RenderQuad(RectF(WIDTH / 2, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
    auto frame = pixels();
    expect_pixel(frame, WIDTH, WIDTH / 4, HEIGHT / 2, {255, 0, 0, 255});
    expect_pixel(frame, WIDTH, 3 * WIDTH / 4, HEIGHT / 2, {0, 0, 255, 255});
    EXPECT_EQ(ledger->usage().imageBytes, red.size_bytes() + blue.size_bytes());

    auto replacement = std::make_shared<ResourceLedger>();
    budget.imageBytes = 0;
    checked(renderer->set_resource_budget(budget, replacement));
    EXPECT_EQ(ledger->usage().imageBytes, 0u);
    checked(renderer->start_frame());
    select("lighting");
    auto& copies = vk.lightMapUploads.emplace();
    checked(renderer->set_effect_texture("lightMap", blue));
    ASSERT_EQ(copies.size(), 1u);
    EXPECT_EQ(copies.front().region.imageExtent.width, 2u);
    EXPECT_EQ(replacement->usage().imageBytes, 0u);
    quad(WIDTH, HEIGHT);
    expect_pixel(pixels(), WIDTH, 4, 4, {0, 0, 255, 255});
}

TEST_F(VulkanRendererRegression, LightMapPendingAndRgbaWritesInvalidateTheSameImage) {
    effect("lighting", json(R"({"effectTextures":{"lightMap":{"textureUniform":"map"}}})"),
           "vec4 v = texture(map, uv); outColor = vec4(v.r, v.g, 1.0 - v.a, 1);");
    auto red = float_image({1, 1}, std::array<RgbF, 1>{RgbF{1, 0, 0}});
    auto green = float_image({1, 1}, std::array<RgbF, 1>{RgbF{0, 1, 0}});
    auto transparent = float_image({1, 1}, std::array<RgbaF, 1>{RgbaF{0, 0, 0, 0}});
    auto show = [&](Image const& image, Pixel color) {
        checked(renderer->start_frame());
        select("lighting");
        checked(renderer->set_effect_texture("lightMap", image));
        quad(WIDTH, HEIGHT);
        expect_pixel(pixels(), WIDTH, 4, 4, color);
        // Leave the effect unbound on the other slot so the next setter can reuse the image.
        checked(renderer->start_frame());
        pixels();
    };
    show(red, {255, 0, 0, 255});
    checked(renderer->set_screen_size({0, 0}));
    checked(renderer->start_frame());
    select("lighting");
    checked(renderer->set_effect_texture("lightMap", green));
    checked(renderer->finish_frame());
    ImDrawData empty;
    EXPECT_FALSE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(renderer->set_screen_size({WIDTH, HEIGHT}));
    // An old red shadow must not skip replacing the queued green upload.
    show(red, {255, 0, 0, 255});
    show(transparent, {0, 0, 255, 255});
    show(red, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, LightMapSkippedFramesOwnAndReplacePendingPixels) {
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "lighting",
           json(R"({"effectTextures":{"lightMap":{"textureUniform":"map"}}})"),
           "outColor = texture(map, uv);");
    auto begin = [&] {
        checked(threaded.start_frame());
        EXPECT_TRUE(checked(threaded.switch_effect_config("lighting")));
    };
    auto consume = [&] {
        checked(threaded.finish_frame());
        auto ticket = threaded.frame_ticket();
        checked(threaded.consume_frame(ticket));
        return ticket;
    };
    auto show = [&](Pixel bottom, Pixel top) {
        threaded.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B::filled(255)));
        auto ticket = consume();
        auto frame = present_pixels();
        checked(threaded.retire(ticket));
        expect_pixel(frame, WIDTH, WIDTH / 2, HEIGHT / 4, bottom);
        expect_pixel(frame, WIDTH, WIDTH / 2, 3 * HEIGHT / 4, top);
    };
    auto red = float_image({2, 1}, std::array<RgbF, 2>{{{1, 0, 0}, {1, 0, 0}}});
    begin();
    checked(threaded.set_effect_texture("lightMap", red));
    show({255, 0, 0, 255}, {255, 0, 0, 255});

    checked(threaded.set_screen_size({0, 0}));
    begin();
    ImageView tall(red);
    tall.size = {1, 2};
    checked(threaded.set_effect_texture("lightMap", tall));
    checked(threaded.set_effect_texture("lightMap",
                                        float_image({1, 2},
                                                    std::array<RgbF, 2>{{{0, 1, 0}, {0, 0, 1}}})));
    auto ticket = consume();
    ImDrawData empty;
    EXPECT_FALSE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(threaded.retire(ticket));

    checked(threaded.set_screen_size({WIDTH, HEIGHT}));
    begin();
    // No new upload command: the last skipped replacement must survive slot reuse.
    show({0, 255, 0, 255}, {0, 0, 255, 255});
    checked(threaded.release_resources());
}

TEST_F(VulkanRendererRegression, PrimitiveCornersKeepPixelUvsVertexColorsAndBlendOrder) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("interface", bundled_effect_config("interface"));

    constexpr std::array<Vec4B, 6> TEXELS{{
        {255, 0, 0, 255},
        {0, 255, 0, 255},
        {0, 0, 255, 255},
        {0, 255, 255, 255},
        {255, 0, 255, 255},
        {255, 255, 0, 255},
    }};
    Image image(3, 2);
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 3; ++x)
            image.set32(x, y, TEXELS[y * 3 + x]);
    auto texture = checked(renderer->create_texture(image));
    constexpr Vec4B TINT{128, 192, 255, 255};
    constexpr Vec4B BACKGROUND{16, 32, 64, 255};

    checked(renderer->start_frame());
    select("interface");
    renderer->render(render_flat_rect(RectF(0, 0, WIDTH, HEIGHT), BACKGROUND));
    renderer->render(RenderQuad(texture, Vec2F(4, 6), 8.0f, TINT));
    renderer->render(RenderQuad(texture, Vec2F(30, 58), -8.0f, TINT));
    renderer->render(RenderQuad(texture, RectF(34, 8, 70, 28), TINT));
    // Crop the right two columns and mirror them horizontally.
    renderer->render(RenderQuad(std::move(texture), {40, 40}, {3, 0}, {64, 40}, {1, 0}, {64, 56},
                                {1, 2}, {40, 56}, {3, 2}, TINT));
    constexpr Vec4B RED{255, 0, 0, 128}, GREEN{0, 255, 0, 128};
    renderer->render(RenderQuad({}, RenderVertex{{58, 14}, {}, RED, 0.0f},
                                RenderVertex{{82, 14}, {}, GREEN, 0.0f},
                                RenderVertex{{82, 24}, {}, GREEN, 0.0f},
                                RenderVertex{{58, 24}, {}, RED, 0.0f}));
    renderer->render(RenderTriangle({82, 40}, {94, 40}, {82, 56}, {61, 97, 149, 255}));

    auto frame = pixels();
    auto texel = [&](unsigned x, unsigned y) -> Pixel {
        auto color = TEXELS[y * 3 + x];
        constexpr std::uint8_t ZERO = 0;
        return {color[0] ? TINT[0] : ZERO, color[1] ? TINT[1] : ZERO, color[2] ? TINT[2] : ZERO,
                255};
    };
    for (unsigned y = 0; y < 2; ++y) {
        for (unsigned x = 0; x < 3; ++x) {
            expect_pixel(frame, WIDTH, 8 + x * 8, 10 + y * 8, texel(x, y));
            expect_pixel(frame, WIDTH, 25 - x * 8, 53 - y * 8, texel(x, y));
            expect_pixel(frame, WIDTH, 40 + x * 12, 10 + y * 16, texel(x, y));
        }
        expect_pixel(frame, WIDTH, 46, 44 + y * 8, texel(2, y));
        expect_pixel(frame, WIDTH, 58, 44 + y * 8, texel(1, y));
    }
    constexpr Pixel BACKGROUND_PIXEL{BACKGROUND[0], BACKGROUND[1], BACKGROUND[2], BACKGROUND[3]};
    for (auto [x, y] : std::array{std::pair{3u, 10u}, std::pair{28u, 10u}, std::pair{30u, 50u},
                                  std::pair{70u, 10u}, std::pair{64u, 44u}, std::pair{92u, 54u}})
        expect_pixel(frame, WIDTH, x, y, BACKGROUND_PIXEL);
    expect_pixel(frame, WIDTH, 84, 42, {61, 97, 149, 255});

    // Compare interpolation and source-over independently both on the blue
    // bottom-right texel and over background beyond the textured rectangle.
    auto blended = [](unsigned x, Pixel dst) -> Pixel {
        double fraction = (x + 0.5 - 58) / 24;
        constexpr double ALPHA = 128.0 / 255.0;
        return {quantize_byte((1 - fraction) * ALPHA + dst[0] / 255.0 * (1 - ALPHA)),
                quantize_byte(fraction * ALPHA + dst[1] / 255.0 * (1 - ALPHA)),
                quantize_byte(dst[2] / 255.0 * (1 - ALPHA)), 255};
    };
    expect_pixel(frame, WIDTH, 65, 16, blended(65, texel(2, 0)));
    expect_pixel(frame, WIDTH, 76, 16, blended(76, BACKGROUND_PIXEL));
}

TEST_F(VulkanRendererRegression, DeferredClearSurvivesHistoryAndClippedCopies) {
    checked(renderer->load_config(json(R"({"frameBuffers":{
        "source":{}, "history":{"clear":false}}})")));
    solid("paint", R"({"frameBuffer":"history"})");
    solid("reset", R"({"frameBuffer":"history","blitFrameBuffer":"source"})");
    solid("show", R"({"blitFrameBuffer":"history"})");
    solid("window", "{}");
    constexpr Pixel RED{255, 0, 0, 255}, BLACK{0, 0, 0, 255};

    checked(renderer->start_frame());
    select("paint");
    quad(WIDTH, HEIGHT, RED);
    select("show");
    expect_pixel(pixels(), WIDTH, 16, 12, RED);

    checked(renderer->start_frame());
    select("window");
    quad(WIDTH, HEIGHT, RED);
    select("reset");
    expect_pixel(pixels(), WIDTH, 16, 12, RED);

    checked(renderer->start_frame());
    select("window");
    quad(WIDTH, HEIGHT, RED);
    checked(renderer->set_scissor_rect(RectI(0, 0, WIDTH / 2, HEIGHT)));
    select("show");
    checked(renderer->set_scissor_rect({}));
    auto image = pixels();
    expect_pixel(image, WIDTH, 16, 12, BLACK);
    expect_pixel(image, WIDTH, 74, 12, RED);

    checked(renderer->start_frame());
    expect_pixel(pixels(), WIDTH, 74, 12, BLACK);
}

TEST_F(VulkanRendererRegression, RepeatedPingPongPassesSamplePreviousResult) {
    repeated_passes();
}

TEST_F(VulkanRendererRegression, TransientPassesReleaseSkippedInputsAndRetainSignedValues) {
    auto ledger = std::make_shared<ResourceLedger>();
    checked(renderer->set_resource_budget(ResourceBudget{}, ledger));
    auto samplers = vk.createdSamplers;
    checked(renderer->load_config(json(R"({"frameBuffers":{"scratch":{
        "sizeDiv":2, "transient":true, "singleChannel":true, "clear":false,
        "textureFiltering":"linear", "textureAddressing":"wrap"
    }}})")));
    effect("produce", json(R"({"frameBuffer":"scratch","fullOverwrite":true,
                                "includeVBTextures":false,"postProcess":true})"),
           "outColor = vec4(-2, 0, 0, 0);");
    auto read = json(R"({"includeVBTextures":false,"postProcess":true,
        "frameBufferTextures":[{"framebuffer":"scratch","texture":"input"}],
        "effectTextures":{"input":{"textureUniform":"source","textureSizeUniform":"extent"}}})");
    effect("consumer", read, "outColor = vec4(extent / 128.0, -texture(source, uv).r / 4.0, 1);");
    effect("onlyWhenActive", read, "outColor = vec4(texture(source, uv).rrr, 1);");
    auto draw = [&](bool enabled) {
        checked(renderer->start_frame());
        select("produce");
        if (enabled) {
            quad(WIDTH / 2, HEIGHT / 2);
            select("onlyWhenActive");
            quad(WIDTH, HEIGHT);
        }
        select("consumer");
        quad(WIDTH, HEIGHT);
        return pixels();
    };
    constexpr Pixel EMPTY{2, 2, 0, 255}, PRODUCED{96, 64, 128, 255};
    expect_pixel(draw(false), WIDTH, 30, 35, EMPTY);
    EXPECT_EQ(vk.createdSamplers, samplers);
    expect_pixel(draw(true), WIDTH, 30, 35, PRODUCED);
    auto retired = ledger->usage().retired;
    expect_pixel(draw(false), WIDTH, 30, 35, EMPTY);
    // Recycle the producing frame slot. Even the omitted consumer must
    // release its image reference, without pooling this transient allocation.
    expect_pixel(draw(false), WIDTH, 30, 35, EMPTY);
    EXPECT_GT(ledger->usage().retired, retired);
    expect_pixel(draw(true), WIDTH, 30, 35, PRODUCED);
}

TEST_F(VulkanRendererRegression, OverwriteRequiresFullCoverageAndKeepsPersistentHistory) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"history":{
        "size":[1,1], "singleChannel":true, "clear":false, "double":true
    }}})")));
    effect("advance", json(R"({"frameBuffer":"history","fullOverwrite":true,"postProcess":true,
        "frameBufferTextures":[{"framebuffer":"history","texture":"previous"}],
        "effectTextures":{"previous":{"textureUniform":"previous"}}})"),
           "outColor = vec4(texelFetch(previous, ivec2(0), 0).r + 0.25, 0, 0, 0);");
    effect("display", json(R"({"fullOverwrite":true,"postProcess":true,
        "frameBufferTextures":[{"framebuffer":"history","texture":"input"}],
        "effectTextures":{"input":{"textureUniform":"source"}}})"),
           "outColor = vec4(texture(source, uv).r, float(STAR_FRAME_TIME), "
           "float(starColorState.z > 0), 0);");
    solid("overlay", R"({"fullOverwrite":true,"postProcess":true})");
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    native.set_gpu_timing_enabled(true);
    for (unsigned frame = 0; frame < 2; ++frame) {
        checked(renderer->start_frame());
        select("advance");
        quad(1, 1);
        select("display");
        quad(WIDTH, HEIGHT);
        select("overlay");
        quad(WIDTH / 2, HEIGHT, {0, 0, 0, 128});
        checked(renderer->set_scissor_rect(RectI(0, 0, WIDTH, HEIGHT / 2)));
        quad(WIDTH, HEIGHT, {0, 0, 0, 128});
        checked(renderer->set_scissor_rect({}));
        auto image = pixels();
        Pixel base{static_cast<unsigned char>(64 * (frame + 1)), 255,
                   static_cast<unsigned char>(frame * 255), 255};
        expect_pixel(image, WIDTH, WIDTH - 4, HEIGHT - 4, base);
        expect_pixel(image, WIDTH, 4, HEIGHT - 4,
                     {static_cast<unsigned char>(base[0] / 2), 127,
                      static_cast<unsigned char>(base[2] / 2), 255});
        expect_pixel(image, WIDTH, WIDTH - 4, 4,
                     {static_cast<unsigned char>(base[0] / 2), 127,
                      static_cast<unsigned char>(base[2] / 2), 255});
        if (native.gpu_timing_supported()) {
            auto timing = native.gpu_timings();
            ASSERT_TRUE(timing);
            EXPECT_GT(timing->postProcess, 0.0);
            EXPECT_NEAR(timing->total, timing->postProcess + timing->other, 1.0e-5);
        }
    }
}

TEST_F(VulkanRendererRegression, PostProcessSurfaceRequiresCurrentWorldTextureAndGeometry) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{}}})")));
    auto world = json(R"({"frameBuffer":"main",
        "effectTextures":{"materialForeground":{"textureUniform":"foreground"}},
        "effectParameters":{
            "surfaceMapOffset":{"type":"vec2","uniform":"surfaceMapOffset"},
            "surfaceMapScale":{"type":"vec2","uniform":"surfaceMapScale"},
            "enhancedLightingEnabled":{"type":"bool","uniform":"enhancedLightingEnabled"}
        }})");
    effect("world", world, "outColor = color;");
    effect("worldReflection", world, "outColor = color;");
    effect("probe", json(R"({"postProcess":true,"worldSurfaceInput":true,
        "effectTextures":{"terrain":{"textureUniform":"mapInput"}},
        "effectParameters":{
            "terrainOffset":{"type":"vec2","uniform":"tileOrigin"},
            "terrainScale":{"type":"vec2","uniform":"tileSize"}
        }})"),
           R"(
        if (starColorState.w != 0) {
            ivec2 p = ivec2(floor((gl_FragCoord.xy - tileOrigin) / tileSize));
            outColor = vec4(texelFetch(mapInput, p, 0).r, 1, 0, 1);
        } else {
            outColor = vec4(0, 0, 1, 1);
        })");
    std::array<RgbaF, 4> cells{
        {{0.25f, 0, 0, -1}, {0.5f, 0, 0, -2}, {0.75f, 0, 0, -1}, {1, 0, 0, -2}}};
    auto map = float_image({2, 2}, cells);
    auto empty = float_image({1, 1}, std::span(cells).first(1));
    auto draw = [&](char const* source, Image const& terrain, bool geometry, bool enabled) {
        checked(renderer->start_frame());
        select(source);
        checked(renderer->set_effect_parameter("enhancedLightingEnabled", enabled));
        if (enabled)
            checked(renderer->set_effect_texture("materialForeground", terrain));
        if (geometry) {
            checked(renderer->set_effect_parameter("surfaceMapOffset", Vec2F(-4, -6)));
            checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(50, 35)));
        }
        quad(WIDTH, HEIGHT);
        select("probe");
        quad(WIDTH, HEIGHT);
        return pixels();
    };
    constexpr Pixel ABSENT{0, 0, 255, 255};
    auto valid = draw("world", map, true, true);
    expect_pixel(valid, WIDTH, 45, 28, {64, 255, 0, 255});
    expect_pixel(valid, WIDTH, 46, 29, {255, 255, 0, 255});
    expect_pixel(draw("world", map, true, false), WIDTH, 45, 28, ABSENT);
    expect_pixel(draw("worldReflection", map, true, true), WIDTH, 45, 28, ABSENT);
    expect_pixel(draw("world", map, false, true), WIDTH, 45, 28, ABSENT);
    expect_pixel(draw("world", empty, true, true), WIDTH, 45, 28, ABSENT);
    EXPECT_EQ(draw("world", map, true, true), valid);
}

TEST_F(VulkanRendererRegression, BundledWorldLightMatchesCubicReference) {
    bundled_world_light();
}

TEST_F(VulkanRendererRegression, BundledSdrMatchesLinearSceneAndTransferReference) {
    checked(renderer->set_main_hdr(false));
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));
    auto scene =
        checked(renderer->create_texture(float_image({OUTPUT_SAMPLES.size(), 1}, OUTPUT_SAMPLES)));
    Image blackWhite(2, 1);
    blackWhite.set32(0, 0, Vec4B(0, 0, 0, 255));
    blackWhite.set32(1, 0, Vec4B::filled(255));
    auto filtered = checked(
        renderer->create_texture(blackWhite, TextureAddressing::Clamp, TextureFiltering::Linear));
    Vec4B left(10, 11, 12, 255), right(150, 92, 254, 255);
    std::array<double, 3> midpoint;
    for (unsigned c = 0; c != midpoint.size(); ++c)
        midpoint[c] = (srgb_decode_reference(left[c]) + srgb_decode_reference(right[c])) * 0.5;

    for (float ev : {-2.0f, -0.625f, 0.0f, 0.375f, 2.0f}) {
        SCOPED_TRACE(testing::Message() << "EV " << ev);
        checked(renderer->set_output_settings({RenderOutputMode::Sdr, ev}));
        checked(renderer->start_frame());
        select("world");
        renderer->render(RenderQuad(scene, RectF(0, 0, WIDTH, HEIGHT / 2)));
        renderer->render(RenderQuad(filtered, RectF(0, HEIGHT / 2, 55, HEIGHT)));
        auto gradient = RenderQuad(RectF(60, HEIGHT / 2, 81, HEIGHT));
        gradient.a.color = gradient.d.color = left;
        gradient.b.color = gradient.c.color = right;
        renderer->render(std::move(gradient));
        select("interface");
        renderer->render(
            RenderQuad(RectF(WIDTH - 8, HEIGHT - 8, WIDTH, HEIGHT), Vec4B(128, 80, 16, 255)));
        auto image = pixels();
        constexpr unsigned STEP = WIDTH / OUTPUT_SAMPLES.size();
        for (unsigned i = 0; i != OUTPUT_SAMPLES.size(); ++i) {
            auto [r, g, b] = OUTPUT_SAMPLES[i];
            expect_pixel(image, WIDTH, i * STEP + STEP / 2, HEIGHT / 4,
                         sdr_reference({r, g, b}, ev));
        }
        expect_pixel(image, WIDTH, 27, HEIGHT * 3 / 4, sdr_reference({0.5, 0.5, 0.5}, ev));
        expect_pixel(image, WIDTH, 70, HEIGHT * 3 / 4, sdr_reference(midpoint, ev));
        expect_pixel(image, WIDTH, WIDTH - 4, HEIGHT - 4, {128, 80, 16, 255});
    }
}

TEST_F(VulkanRendererRegression, EmbeddedPqMatchesBt2020AndSt2084Reference) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"pq":{"hdr":"Enabled"}}})")));
    // Run the production fragment shader against a linear float input without
    // requesting an HDR swapchain on the isolated test display.
    std::string fragment(vulkan_shaders::OUTPUT_FRAGMENT);
    fragment.insert(fragment.find("void main()"), "#define starOutput regressionOutput\n");
    checked(renderer->load_effect_config("pq", json(R"({
      "frameBuffer":"pq",
      "effectParameters":{"regressionOutput":{"type":"vec4","uniform":"regressionOutput","default":[0,203,0,2]}}
    })"),
                                         {{"vertex", bundled_shader("vulkan/interface.vert")},
                                          {"fragment", String(fragment)}}));
    // Preserve 10-bit output codes through the fixture's ordinary RGBA8 capture.
    effect("readPq", json(R"({
      "includeVBTextures":false,
      "frameBufferTextures":[{"framebuffer":"pq","texture":"input"}],
      "effectTextures":{"input":{"textureUniform":"inputTexture"}}
    })"),
           R"(
      int channel = min(int(uv.y * 3.0), 2);
      int code = int(clamp(texture(inputTexture, uv)[channel], 0.0, 1.0) * 1023.0 + 0.5);
      outColor = vec4(float(code / 256) / 255.0, float(code % 256) / 255.0, 0.0, 1.0);
    )");
    constexpr std::array BOUNDARIES{0, 63, 255, 511, 767, 1022};
    constexpr unsigned SAMPLE_COUNT = OUTPUT_SAMPLES.size() + 2 * BOUNDARIES.size() + 4;
    static_assert(WIDTH % SAMPLE_COUNT == 0);
    constexpr unsigned STEP = WIDTH / SAMPLE_COUNT;
    auto sceneLevel = [](double code, double paperWhite) {
        double p = std::pow(code / 1023.0, 32.0 / 2523.0);
        double normalized =
            std::pow((p - 3424.0 / 4096.0) / (2413.0 / 128.0 - (2392.0 / 128.0) * p),
                     16384.0 / 2610.0);
        return static_cast<float>(normalized * 10000.0 / paperWhite);
    };

    for (float paperWhite : {80.0f, 203.0f, 500.0f}) {
        SCOPED_TRACE(testing::Message() << "paper white " << paperWhite << " nits");
        std::array<RgbF, SAMPLE_COUNT> samples;
        auto extra = std::ranges::copy(OUTPUT_SAMPLES, samples.begin()).out;
        // Invert ST 2084 for neutral inputs on each side of each rounding boundary.
        for (int boundary : BOUNDARIES) {
            for (double offset : {-0.125, 0.125}) {
                float level = sceneLevel(boundary + 0.5 + offset, paperWhite);
                *extra++ = {level, level, level};
            }
        }
        // These clip only R, G, B, or R and G after the Rec. 2020 matrix.
        float peak = 10000.0f / paperWhite;
        *extra++ = {2.0f * peak, 0.0f, 0.0f};
        *extra++ = {0.0f, 2.0f * peak, 0.0f};
        *extra++ = {0.0f, 0.0f, 2.0f * peak};
        *extra = {1.6f * peak, 1.2f * peak, 0.25f * peak};

        auto scene = checked(renderer->create_texture(float_image({SAMPLE_COUNT, 1}, samples)));
        checked(renderer->start_frame());
        select("pq");
        checked(renderer->set_effect_parameter("regressionOutput", Vec4F(0, paperWhite, 0, 2)));
        renderer->render(RenderQuad(scene, RectF(0, 0, WIDTH, HEIGHT)));
        select("readPq");
        quad(WIDTH, HEIGHT);
        auto image = pixels();
        for (unsigned i = 0; i != samples.size(); ++i) {
            for (unsigned c = 0; c != 3; ++c) {
                SCOPED_TRACE(testing::Message() << "sample " << i << ", channel " << c);
                auto sample = image[((2 * c + 1) * HEIGHT / 6) * WIDTH + i * STEP + STEP / 2];
                int code = 256 * sample[0] + sample[1];
                int expected =
                    static_cast<int>(std::lround(1023.0 * pq_reference(samples[i], c, paperWhite)));
                EXPECT_LE(std::abs(code - expected), 1);
            }
        }
    }
}

TEST_F(VulkanRendererRegression, GroupedTextureKeepsPixelsBeyondTheBorderedPageLimit) {
    auto group = checked(renderer->create_texture_group(TextureGroupSize::Small));
    for (unsigned width : {1022u, 1023u}) {
        auto source = Image::filled({width, 1}, {255, 0, 0, 255});
        source.set32(width - 1, 0, {0, 255, 0, 255});
        auto texture = checked(group->create(source));
        EXPECT_EQ(texture->size(), source.size());
        checked(renderer->start_frame());
        renderer->render(RenderQuad(texture, Vec2F(1.0f - width, 0), 1.0f));
        expect_pixel(pixels(), WIDTH, 0, 0, {0, 255, 0, 255});
    }
}

class CellTestAtlas final : public TextureAtlasSet<unsigned> {
public:
    using TextureAtlasSet::TextureAtlasSet;
    unsigned created = 0;
    bool rejectCopy = false;
    Image* copiedPixels = nullptr;
private:
    std::expected<unsigned, StarException> create_atlas_texture(Vec2U const&,
                                                                PixelFormat) override {
        return ++created;
    }
    void destroy_atlas_texture(unsigned const&) override {}
    std::expected<void, StarException> copy_atlas_pixels(unsigned const&, Vec2U const&,
                                                         Image const& pixels) override {
        if (rejectCopy)
            return std::unexpected(StarException("Rejected pixel upload"));
        if (copiedPixels)
            *copiedPixels = pixels;
        return {};
    }
};

TEST(TextureAtlasCells, FailedPlacementLeavesTheNextRegionAvailable) {
    CellTestAtlas atlas(2, 4), foreign(2, 4);
    Image full(8, 8), bordered(6, 6), strip(2, 8);
    EXPECT_FALSE(atlas.add_texture(Image(7, 6)));
    EXPECT_EQ(atlas.created, 0u);
    EXPECT_EQ(atlas.total_atlases(), 0u);
    EXPECT_FALSE(atlas.fits_texture({std::numeric_limits<unsigned>::max(), 1}));
    atlas.rejectCopy = true;
    EXPECT_FALSE(atlas.add_texture(full, false));
    EXPECT_EQ(atlas.total_atlases(), 0u);
    atlas.rejectCopy = false;
    auto first = checked(atlas.add_texture(strip, false));
    EXPECT_EQ(first->atlas_texture_coordinates(), RectU(0, 0, 2, 8));
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 0.25f);
    atlas.rejectCopy = true;
    EXPECT_FALSE(atlas.add_texture(strip, false));
    EXPECT_FALSE(foreign.free_texture(first));
    EXPECT_EQ(atlas.total_textures(), 1u);
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 0.25f);
    atlas.rejectCopy = false;
    auto second = checked(atlas.add_texture(strip, false));
    EXPECT_EQ(second->atlas_texture_coordinates(), RectU(2, 0, 4, 8));
    checked(atlas.free_texture(first));
    EXPECT_FALSE(atlas.free_texture(first));
    checked(atlas.free_texture(second));
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 0.0f);
    auto filled = checked(atlas.add_texture(bordered));
    EXPECT_EQ(filled->atlas_texture_coordinates(), RectU(1, 1, 7, 7));
    EXPECT_FLOAT_EQ(atlas.average_fill_level(), 1.0f);
    EXPECT_EQ(atlas.total_atlases(), 1u);
}

TEST(TextureAtlasCells, CandidateSuffixKeepsItsPageAndFirstFitOrder) {
    CellTestAtlas atlas(1, 8);
    atlas.set_texture_fit_tries(0);
    for (unsigned width : {7u, 6u, 4u, 2u})
        checked(atlas.add_texture(Image(width, 8), false));
    atlas.set_texture_fit_tries(3);
    auto first = checked(atlas.add_texture(Image(1, 8), false));
    EXPECT_EQ(first->atlas_texture(), 2u);
    EXPECT_EQ(first->atlas_texture_coordinates(), RectU(6, 0, 7, 8));
    // Neither seven-column page can fit this strip; the four-column page can.
    auto second = checked(atlas.add_texture(Image(3, 8), false));
    EXPECT_EQ(second->atlas_texture(), 3u);
    EXPECT_EQ(second->atlas_texture_coordinates(), RectU(4, 0, 7, 8));
    EXPECT_EQ(atlas.total_atlases(), 4u);
}

TEST(TextureAtlasCells, UnlockingMovesOnlyMovableAllocationsWithTheirPixels) {
    CellTestAtlas atlas(2, 6);
    auto left = checked(atlas.add_texture(Image(6, 12), false));
    auto right = checked(atlas.add_texture(Image(6, 12), false));
    auto fixed = checked(atlas.add_texture(Image(2, 4), true, CellTestAtlas::Placement::Fixed));
    constexpr std::array<Vec4B, 4> COLORS{Vec4B(255, 0, 0, 255), Vec4B(0, 255, 0, 255),
                                          Vec4B(0, 0, 255, 255), Vec4B(255, 255, 0, 255)};
    auto movable = [&] {
        Image pixels(2, 2);
        for (unsigned y = 0; y < 2; ++y)
            for (unsigned x = 0; x < 2; ++x)
                pixels.set32(x, y, COLORS[y * 2 + x]);
        return checked(atlas.add_texture(pixels));
    }();
    ASSERT_NE(fixed->atlas_texture(), left->atlas_texture());
    ASSERT_EQ(movable->atlas_texture(), fixed->atlas_texture());
    auto fixedPage = fixed->atlas_texture();
    auto fixedCoords = fixed->atlas_texture_coordinates();
    auto originalCoords = movable->atlas_texture_coordinates();
    checked(atlas.free_texture(right));

    Image relocated;
    atlas.copiedPixels = &relocated;
    movable->set_locked(true);
    fixed->set_locked(false);
    checked(atlas.compression_pass());
    EXPECT_EQ(movable->atlas_texture(), fixedPage);
    EXPECT_EQ(movable->atlas_texture_coordinates(), originalCoords);
    EXPECT_EQ(fixed->atlas_texture(), fixedPage);
    EXPECT_EQ(fixed->atlas_texture_coordinates(), fixedCoords);
    EXPECT_TRUE(relocated.empty());

    movable->set_locked(false);
    checked(atlas.compression_pass());
    EXPECT_EQ(movable->atlas_texture(), left->atlas_texture());
    EXPECT_EQ(movable->atlas_texture_coordinates(), RectU(7, 1, 9, 3));
    EXPECT_EQ(movable->image_size(), Vec2U(2, 2));
    EXPECT_EQ(fixed->atlas_texture(), fixedPage);
    EXPECT_EQ(fixed->atlas_texture_coordinates(), fixedCoords);
    ASSERT_EQ(relocated.size(), Vec2U(4, 4));
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 4; ++x)
            EXPECT_EQ(checked(relocated.get_rgb(x, y)), COLORS[(y >= 2) * 2 + (x >= 2)]);

    checked(atlas.free_texture(fixed));
    EXPECT_TRUE(fixed->expired());
    EXPECT_EQ(fixed->image_size(), Vec2U(2, 4));
    EXPECT_EQ(fixed->atlas_texture_coordinates(), fixedCoords);
    atlas.set_texture_fit_tries(1);
    auto replacement =
        checked(atlas.add_texture(Image(2, 4), true, CellTestAtlas::Placement::Fixed));
    EXPECT_EQ(replacement->atlas_texture(), fixedPage);
    EXPECT_EQ(replacement->atlas_texture_coordinates(), fixedCoords);
    atlas.reset();
    EXPECT_TRUE(replacement->expired());
    EXPECT_EQ(replacement->image_size(), Vec2U(2, 4));
    EXPECT_TRUE(movable->expired());
    EXPECT_EQ(movable->image_size(), Vec2U(2, 2));
    EXPECT_EQ(right->image_size(), Vec2U(6, 12));
}

TEST_F(VulkanRendererRegression, ReleasedAtlasUploadsDoNotOverwriteReusedCells) {
    // Both equal and cross-shaped padded extents reuse the first allocation's
    // origin. The latter cannot be repaired by deduplicating exact rectangles.
    for (auto sizes :
         {std::pair{Vec2U(9, 9), Vec2U(9, 9)}, std::pair{Vec2U(13, 7), Vec2U(7, 13)},
          std::pair{Vec2U(7, 13), Vec2U(13, 7)}, std::pair{Vec2U(24, 24), Vec2U(8, 16)}}) {
        auto group = checked(
            renderer->create_texture_group(TextureGroupSize::Small, TextureFiltering::Nearest));
        auto abandoned = checked(
            group->create(Image::filled(sizes.first, Vec4B(255, 0, 0, 255), PixelFormat::RGBA32)));
        abandoned.reset();  // No draw has submitted its pending upload.
        auto replacement = checked(
            group->create(Image::filled(sizes.second, Vec4B(0, 255, 0, 255), PixelFormat::RGBA32)));
        checked(renderer->start_frame());
        renderer->render(RenderQuad(replacement, RectF(0, 0, WIDTH, HEIGHT)));
        auto image = pixels();
        for (auto point : {std::pair{2u, 2u}, std::pair{WIDTH / 2, HEIGHT / 2},
                           std::pair{WIDTH - 3, HEIGHT - 3}})
            expect_pixel(image, WIDTH, point.first, point.second, {0, 255, 0, 255});
        EXPECT_EQ(vk.errors.load(), 0u)
            << "Atlas reuse must also be synchronization-validation clean";
    }
}

TEST_F(VulkanRendererRegression, TargetViewportCoversDividedFixedAndWindowAfterResize) {
    checked(renderer->load_config(
        json(R"({"frameBuffers":{"divided":{"sizeDiv":2},"fixed":{"size":[24,16]}}})")));
    solid("divided", R"({"includeVBTextures":false,"frameBuffer":"divided"})");
    solid("fixed", R"({"includeVBTextures":false,"frameBuffer":"fixed"})");
    solid("dividedToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"divided"})");
    solid("fixedToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"fixed"})");
    solid("window", R"({"includeVBTextures":false})");

    auto draw = [&](Vec2U size) {
        checked(renderer->start_frame());
        select("divided");
        pattern(size[0] / 2, size[1] / 2);
        select("divided");
        pattern(size[0] / 2, size[1] / 2);
        select("dividedToWindow");
        expect_pattern(pixels(size[0], size[1]), size[0], size[1]);

        checked(renderer->start_frame());
        select("fixed");
        pattern(24, 16);
        select("fixedToWindow");
        expect_pattern(pixels(size[0], size[1]), size[0], size[1]);

        checked(renderer->start_frame());
        select("window");
        pattern(size[0], size[1]);
        expect_pattern(pixels(size[0], size[1]), size[0], size[1]);
    };
    draw({WIDTH, HEIGHT});
    resize({80, 48});
    draw({80, 48});
}

TEST_F(VulkanRendererRegression, BlitsScaleBothDirectionsAndRetainMsaaHdr) {
    VkPhysicalDeviceFeatures features;
    vkGetPhysicalDeviceFeatures(vk.physical, &features);
    auto supportsMsaa = [&](bool hdr) {
        VkImageFormatProperties properties;
        return features.sampleRateShading &&
               vkGetPhysicalDeviceImageFormatProperties(vk.physical,
                                                        hdr ? VK_FORMAT_R16G16B16A16_SFLOAT
                                                            : VK_FORMAT_R8G8B8A8_UNORM,
                                                        VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                        VK_IMAGE_USAGE_SAMPLED_BIT |
                                                            VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                            VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                                        hdr ? 0
                                                            : VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT,
                                                        &properties) == VK_SUCCESS &&
               (properties.sampleCounts & VK_SAMPLE_COUNT_4_BIT);
    };
    for (unsigned samples : {0u, 4u}) {
        for (bool hdr : {false, true}) {
            if (samples && !supportsMsaa(hdr))
                continue;
            for (bool fixed : {false, true}) {
                SCOPED_TRACE(testing::Message()
                             << "samples=" << samples << " hdr=" << hdr << " fixed=" << fixed);
                checked(renderer->set_multi_sampling(samples));
                auto config =
                    std::string("{\"frameBuffers\":{\"small\":{\"textureFiltering\":\"linear\",") +
                    (fixed ? "\"size\":[24,16]," : "\"sizeDiv\":2,") + "\"hdr\":\"" +
                    (hdr ? "Enabled" : "Disabled") + "\"},\"large\":{\"hdr\":\"" +
                    (hdr ? "Enabled" : "Disabled") + "\"}}}";
                checked(renderer->load_config(checked(Json::parse(String(config)))));
                solid("small", R"({"includeVBTextures":false,"frameBuffer":"small"})");
                solid("large", R"({"includeVBTextures":false,"frameBuffer":"large"})");
                solid("smallToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"small"})");
                solid(
                    "largeToSmall",
                    R"({"includeVBTextures":false,"frameBuffer":"small","blitFrameBuffer":"large"})");
                solid("largeToWindow", R"({"includeVBTextures":false,"blitFrameBuffer":"large"})");
                checked(renderer->start_frame());
                select("small");
                pattern(fixed ? 24 : 48, fixed ? 16 : 32);
                select("smallToWindow");
                auto enlarged = pixels();
                expect_pattern(enlarged);
                // Copy passes use the white image's nearest sampler, not the source's linear one.
                expect_pixel(enlarged, WIDTH, WIDTH / 2 - 1, HEIGHT / 4, {255, 0, 0, 255});
                expect_pixel(enlarged, WIDTH, WIDTH / 2, HEIGHT / 4, {0, 255, 0, 255});
                checked(renderer->start_frame());
                select("large");
                pattern(WIDTH, HEIGHT);
                select("largeToSmall");
                select("smallToWindow");
                expect_pattern(pixels());
                checked(renderer->start_frame());
                select("large");
                pattern(WIDTH, HEIGHT);
                select("largeToWindow");  // Original same-sized MSAA resolve path.
                expect_pattern(pixels());
            }
        }
    }
}

TEST_F(VulkanRendererRegression, FramebufferSamplerSizeRefreshesAfterResizeAndSameEffectReselect) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"scene":{"sizeDiv":2}}})")));
    solid("seed", R"({"includeVBTextures":false,"frameBuffer":"scene"})");
    auto input = json(
        R"({"includeVBTextures":false,"frameBufferTextures":[{"framebuffer":"scene","texture":"input"}],"effectTextures":{"input":{"textureUniform":"inputTexture","textureSizeUniform":"inputSize"}}})");
    effect("size", input, "outColor = vec4(inputSize / 128.0, texture(inputTexture, uv).b, 1);");
    checked(renderer->start_frame());
    select("seed");
    quad(48, 32, {0, 0, 64, 255});
    select("size");
    quad(WIDTH, HEIGHT);
    expect_pixel(pixels(), WIDTH, 70, 40, {96, 64, 64, 255});

    resize({80, 48});
    checked(renderer->start_frame());
    select("seed");
    quad(40, 24, {0, 0, 128, 255});
    select("size");
    quad(80, 48);
    select("size");  // An ordinary same-effect reselect keeps the resized source.
    quad(80, 48);
    expect_pixel(pixels(80, 48), 80, 60, 36, {80, 48, 128, 255});
}

TEST_F(VulkanRendererRegression, WorldShaderAppliesMetadataOnlyToTerrainWithoutSquaringBaseColor) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"FromSetting"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect("interface", bundled_effect_config("interface"));
    Image light = Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);
    constexpr Vec2U MAP_SIZE{12, 8};

    auto draw = [&](bool enhanced, int layer, Pixel color, RgbaF material, RgbaF response,
                    bool lit = false) {
        std::vector<RgbaF> background(MAP_SIZE[0] * MAP_SIZE[1], material);
        std::vector<RgbaF> foreground(MAP_SIZE[0] * MAP_SIZE[1], material);
        std::vector<RgbaF> responses(MAP_SIZE[0] * MAP_SIZE[1], response);
        auto backgroundImage = float_image(MAP_SIZE, std::span<RgbaF const>(background));
        auto foregroundImage = float_image(MAP_SIZE, std::span<RgbaF const>(foreground));
        auto responseImage = float_image(MAP_SIZE, std::span<RgbaF const>(responses));
        checked(renderer->start_frame());
        select("world");
        checked(renderer->set_effect_texture("materialBackground", ImageView(backgroundImage)));
        checked(renderer->set_effect_texture("materialForeground", ImageView(foregroundImage)));
        checked(renderer->set_effect_texture("materialResponse", ImageView(responseImage)));
        checked(renderer->set_effect_texture("lightMap", ImageView(light)));
        checked(renderer->set_effect_parameter("surfaceMapOrigin", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("surfaceMapOffset", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("surfaceWorldWidth", 128.0f));
        checked(renderer->set_effect_parameter("lightMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("lightMapOffset", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("lightMapEnabled", lit));
        checked(renderer->set_effect_parameter("lightMapMultiplier", 1.0f));
        checked(renderer->set_effect_parameter("enhancedLightingEnabled", enhanced));
        checked(renderer->set_effect_parameter("materialLayer", layer));
        renderer->render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT),
                                    Vec4B(color[0], color[1], color[2], color[3]), 1.0f));
        select("interface");
        return pixels();
    };

    RgbaF const absorbRed{0.5f, 0.0f, 0.0f, 0.0f};
    RgbaF const absorbGreen{0.0f, 0.5f, 0.0f, 0.0f};
    RgbaF const noMetadata{0.0f, 0.0f, 0.0f, -1.0f};
    RgbaF const backgroundChromatic{0.0f, 0.0f, 1.0f, 0.0f};
    RgbaF const foregroundChromatic{1.0f, 0.0f, 0.0f, 0.0f};
    Pixel const base{90, 140, 30, 255};

    // Disabled enhancement and no-metadata tiles retain the exact legacy path.
    expect_pixel(draw(false, 1, base, absorbRed, backgroundChromatic), WIDTH, 40, 32, base, 0);
    expect_pixel(draw(true, 1, base, noMetadata, backgroundChromatic), WIDTH, 40, 32, base, 0);
    // Entities and particles use layer zero and must never read terrain metadata.
    expect_pixel(draw(true, 0, base, absorbRed, backgroundChromatic), WIDTH, 40, 32, base, 0);

    // Per-channel absorption only touches its own channel when chromatic
    // transmission is enabled, for both background and foreground layers.
    auto red = draw(true, 1, {255, 255, 255, 255}, absorbRed, backgroundChromatic);
    auto green = draw(true, 1, {255, 255, 255, 255}, absorbGreen, backgroundChromatic);
    expect_pixel(red, WIDTH, 40, 32, {240, 255, 255, 255}, 1);
    expect_pixel(green, WIDTH, 40, 32, {255, 240, 255, 255}, 1);
    auto foreground = draw(true, 2, {255, 255, 255, 255}, absorbRed, foregroundChromatic);
    expect_pixel(foreground, WIDTH, 40, 32, {240, 255, 255, 255}, 1);

    // Base color is multiplied exactly once: doubling the vertex color doubles
    // the shaped result instead of quadrupling it.
    auto dim = draw(true, 1, {64, 0, 0, 255}, absorbRed, backgroundChromatic);
    auto bright = draw(true, 1, {128, 0, 0, 255}, absorbRed, backgroundChromatic);
    EXPECT_NEAR(2 * dim[32 * WIDTH + 40][0], bright[32 * WIDTH + 40][0], 2);

    // With the shipped dirt/ship-wall coefficients in bright light, dark
    // artwork must retain its color instead of turning black or milky grey.
    auto wall =
        draw(true, 2, {80, 60, 40, 255}, {1.18f, 1.52f, 1.94f, 0.38f}, {0, 0.52f, 0, 0}, true);
    expect_pixel(wall, WIDTH, 40, 32, {73, 54, 36, 255}, 1);
}

TEST_F(VulkanRendererRegression, WaterShaderGatesMapsOpticsReflectionRefractionAndWaves) {
    load_water_surface_config();
    load_water_surface_effects();
    solid("fillBefore", R"({"includeVBTextures":false,"frameBuffer":"waterScene"})");
    solid("fillSurface", R"({"includeVBTextures":false,"frameBuffer":"waterSurface"})");
    solid("fillReflection", R"({"includeVBTextures":false,"frameBuffer":"waterReflection"})");
    auto pattern = [&](char const* name, String const& target) {
        auto config = json(R"({"includeVBTextures":false})");
        config = checked(config.set("frameBuffer", target));
        effect(name, config,
               "float band = floor(uv.x * 96.0);"
               "outColor = vec4(band < 48.0 ? vec3(1, 0, 0) : vec3(0, 0, 1), 1);");
    };
    pattern("beforePattern", "waterScene");
    pattern("surfacePattern", "waterSurface");
    Image light = Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);

    auto draw = [&](Vec2U mapSize, std::vector<RgbaF> const& liquid,
                    std::vector<RgbaF> const& optics, std::vector<RgbaF> const& occlusion,
                    Vec2F origin, Vec2F offset, Pixel beforeColor, Pixel surfaceColor,
                    Pixel reflectionColor, bool patterned, float time, float refraction,
                    float shadowStrength, float reflectStrength, float specular, int emitters = 0,
                    float daylight = 1.0f) {
        checked(renderer->start_frame());
        select(patterned ? "beforePattern" : "fillBefore");
        quad(WIDTH, HEIGHT, beforeColor);
        select(patterned ? "surfacePattern" : "fillSurface");
        quad(WIDTH, HEIGHT, surfaceColor);
        select("fillReflection");
        quad(WIDTH, HEIGHT, reflectionColor);
        checked(renderer->flush());
        auto liquidImage = float_image(mapSize, std::span<RgbaF const>(liquid));
        auto opticsImage = float_image(mapSize, std::span<RgbaF const>(optics));
        auto occlusionImage = float_image(mapSize, std::span<RgbaF const>(occlusion));
        select("water");
        if (emitters > 0) {
            constexpr std::array<RgbaF, 3> LAMP{RgbaF{8.5f, 5.5f, 8.0f, 0.25f},
                                                RgbaF{1.0f, 0.15f, 0.0f, 0.0f}, RgbaF{}};
            auto image = float_image({3, 1}, LAMP);
            checked(renderer->set_effect_texture("waterEmitters", ImageView(image)));
        }
        checked(renderer->set_effect_parameter("waterEmitterCount", emitters));
        checked(renderer->set_effect_parameter("waterDaylight", daylight));
        checked(renderer->set_effect_texture("liquidMap", ImageView(liquidImage)));
        checked(renderer->set_effect_texture("liquidOptics", ImageView(opticsImage)));
        checked(renderer->set_effect_texture("occlusionMap", ImageView(occlusionImage)));
        checked(renderer->set_effect_texture("lightMap", ImageView(light)));
        checked(renderer->set_effect_parameter("surfaceMapOrigin", origin));
        checked(renderer->set_effect_parameter("surfaceMapOffset", offset));
        checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("surfaceWorldWidth", 128.0f));
        checked(renderer->set_effect_parameter("waterTime", time));
        checked(renderer->set_effect_parameter("lightMapEnabled", emitters > 0));
        checked(renderer->set_effect_parameter("lightMapScale", Vec2F(8, 8)));
        checked(renderer->set_effect_parameter("lightMapOffset", Vec2F(0, 0)));
        checked(renderer->set_effect_parameter("lightMapMultiplier", 1.0f));
        checked(renderer->set_effect_parameter("waterShadowDirection", Vec2F(0, 1)));
        checked(renderer->set_effect_parameter("waterShadowStrength", shadowStrength));
        checked(renderer->set_effect_parameter("waterReflectionStrength", reflectStrength));
        checked(renderer->set_effect_parameter("waterRefractionStrength", refraction));
        checked(renderer->set_effect_parameter("waterSpecularStrength", specular));
        quad(WIDTH, HEIGHT);
        select("interface");
        return pixels();
    };
    auto at = [](auto& map, Vec2U size, int x, int y) -> auto& {
        return map[static_cast<std::size_t>(y) * size[0] + x];
    };
    Pixel const black{0, 0, 0, 255};
    Pixel const white{255, 255, 255, 255};
    Pixel const surfaceColor{120, 60, 30, 255};

    // Outside the retained map and non-opted tiles keep the pre-water scene.
    {
        constexpr Vec2U SIZE{6, 8};
        std::vector<RgbaF> liquid(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        for (unsigned y = 0; y != SIZE[1]; ++y)
            for (unsigned x = 0; x != SIZE[0]; ++x) {
                liquid[y * SIZE[0] + x] = RgbaF{1, 8, 1, 8};
                optics[y * SIZE[0] + x] = RgbaF{0, 0, 0, 0};
            }
        liquid[4 * SIZE[0] + 1] = RgbaF{0, 8, 2, 8};  // Different liquid.
        auto frame = draw(SIZE, liquid, optics, occlusion, {}, {}, black, surfaceColor, black,
                          false, 0, 0, 0, 1, 0);
        expect_pixel(frame, WIDTH, 12, 36, surfaceColor, 1);  // R=0 liquid tile.
        expect_pixel(frame, WIDTH, 70, 32, surfaceColor, 1);  // x tile 8 >= map width.
        expect_pixel(frame, WIDTH, 40, 32, surfaceColor, 1);

        // Partial fill: shape A=1 is the legacy centered square for a tile whose
        // lower neighbor has empty foreground and sub-full liquid. A=0 is the
        // bottom-anchored rectangle used when that lower neighbor is full or has
        // a foreground. Only the exact footprint absorbs; the rest is untouched.
        constexpr Vec2U FULL{12, 8};
        std::vector<RgbaF> fillLiquid(FULL[0] * FULL[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> fillOptics(FULL[0] * FULL[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> fillOcclusion(FULL[0] * FULL[1], RgbaF{0, 0, 0, 0});
        at(fillLiquid, FULL, 3, 3) = RgbaF{0.5f, 8, 2, 8};  // Non-opted partial below.
        at(fillOcclusion, FULL, 3, 3) = RgbaF{0, 0, 0, 1};
        at(fillLiquid, FULL, 3, 4) = RgbaF{0.2f, 5, 1, 8};
        at(fillOptics, FULL, 3, 4) = RgbaF{5, 0, 0, 0};
        at(fillOcclusion, FULL, 3, 4) = RgbaF{0, 0, 0, 1};
        at(fillLiquid, FULL, 5, 4) = RgbaF{0.2f, 5, 1, 8};
        at(fillOptics, FULL, 5, 4) = RgbaF{5, 0, 0, 0};
        at(fillOcclusion, FULL, 5, 4) = RgbaF{0, 0, 0, 0};
        auto partial = draw(FULL, fillLiquid, fillOptics, fillOcclusion, {}, {}, black, white,
                            black, false, 0, 0, 0, 0, 0);
        expect_pixel(partial, WIDTH, 24, 39, white, 0);
        EXPECT_LT(partial[36 * WIDTH + 28][0], 64);
        EXPECT_EQ(partial[36 * WIDTH + 28][1], 255);
        expect_pixel(partial, WIDTH, 40, 36, white, 0);
        EXPECT_LT(partial[32 * WIDTH + 40][0], 64);
        EXPECT_EQ(partial[32 * WIDTH + 40][1], 255);
    }

    // Per-channel Beer-Lambert absorption increases with depth and never tints
    // an independent channel. Reflection and specularity are disabled here.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> liquid(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 8});
        std::vector<RgbaF> zero(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> red(SIZE[0] * SIZE[1], RgbaF{0.5f, 0, 0, 0});
        std::vector<RgbaF> green(SIZE[0] * SIZE[1], RgbaF{0, 0.5f, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        auto reference =
            draw(SIZE, liquid, zero, occlusion, {}, {}, black, white, black, false, 0, 0, 0, 0, 0);
        auto redFrame =
            draw(SIZE, liquid, red, occlusion, {}, {}, black, white, black, false, 0, 0, 0, 0, 0);
        auto greenFrame =
            draw(SIZE, liquid, green, occlusion, {}, {}, black, white, black, false, 0, 0, 0, 0, 0);
        expect_pixel(reference, WIDTH, 40, 48, white, 1);
        EXPECT_LT(redFrame[48 * WIDTH + 40][0], 140);
        EXPECT_EQ(redFrame[48 * WIDTH + 40][1], 255);
        EXPECT_EQ(greenFrame[48 * WIDTH + 40][0], 255);
        EXPECT_LT(greenFrame[48 * WIDTH + 40][1], 140);
        // Row 56 is one tile below the surface, row 48 is two tiles below.
        EXPECT_GT(redFrame[56 * WIDTH + 40][0], redFrame[48 * WIDTH + 40][0]);
    }

    // A known open surface reflects only the supplied reflection target.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> known(SIZE[0] * SIZE[1], RgbaF{1, 2, 1, 2});
        // Same absorption level, but no open reflecting surface.
        std::vector<RgbaF> covered(SIZE[0] * SIZE[1], RgbaF{1, -3, 1, 2});
        std::vector<RgbaF> reflect(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 1});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        Pixel const red{255, 0, 0, 255};
        auto reflected =
            draw(SIZE, known, reflect, occlusion, {}, {}, black, black, red, false, 0, 0, 0, 1, 0);
        // Reflection fades with distance below the waterline (y=16); the
        // reflected sprite remains subordinate to the original water color.
        expect_pixel(reflected, WIDTH, 40, 15, {85, 0, 0, 255}, 2);
        expect_pixel(reflected, WIDTH, 40, 8, {47, 0, 0, 255}, 2);
        expect_pixel(reflected, WIDTH, 40, 0, {23, 0, 0, 255}, 2);
        auto noSource = draw(SIZE, known, reflect, occlusion, {}, {}, black, black, black, false, 0,
                             0, 0, 1, 0);
        expect_pixel(noSource, WIDTH, 40, 8, black, 2);
        auto sealed = draw(SIZE, covered, reflect, occlusion, {}, {}, black, black, red, false, 0,
                           0, 0, 1, 1);
        expect_pixel(sealed, WIDTH, 40, 8, black, 2);
    }

    // Refraction moves the pre-water pattern but never across a different
    // liquid type or outside the viewport.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> single(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 8});
        std::vector<RgbaF> split = single;
        for (unsigned y = 0; y != SIZE[1]; ++y)
            for (unsigned x = 6; x != SIZE[0]; ++x)
                split[y * SIZE[0] + x][2] = 2;
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 1, 1, 0});
        bool moved = false, crossedType = false;
        for (float time : {0.0f, 1.0f, 2.0f}) {
            auto plain = draw(SIZE, single, optics, occlusion, {}, {}, black, black, black, true,
                              time, 0, 0, 0, 0);
            auto refracted = draw(SIZE, single, optics, occlusion, {}, {}, black, black, black,
                                  true, time, 10, 0, 0, 0);
            auto splitPlain = draw(SIZE, split, optics, occlusion, {}, {}, black, black, black,
                                   true, time, 0, 0, 0, 0);
            auto splitRefracted = draw(SIZE, split, optics, occlusion, {}, {}, black, black, black,
                                       true, time, 10, 0, 0, 0);
            for (unsigned x = 45; x <= 50; ++x) {
                moved |= plain[32 * WIDTH + x] != refracted[32 * WIDTH + x];
                crossedType |= splitPlain[32 * WIDTH + x] != splitRefracted[32 * WIDTH + x];
            }
        }
        EXPECT_TRUE(moved);
        EXPECT_FALSE(crossedType);
    }

    // Shore distance and a local occluder ray both darken the water. Without a
    // blocker the same setup keeps the original scene.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> clearLiquid(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 8});
        std::vector<RgbaF> shoreLiquid(SIZE[0] * SIZE[1], RgbaF{1, 8, 1, 0.05f});
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> open(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> blocked(SIZE[0] * SIZE[1], RgbaF{1, 0, 0, 0});
        auto clear = draw(SIZE, clearLiquid, optics, open, {}, {}, black, white, black, false, 0, 0,
                          1, 0, 0);
        auto shore = draw(SIZE, shoreLiquid, optics, open, {}, {}, black, white, black, false, 0, 0,
                          1, 0, 0);
        auto occluded = draw(SIZE, clearLiquid, optics, blocked, {}, {}, black, white, black, false,
                             0, 0, 1, 0, 0);
        EXPECT_GT(clear[32 * WIDTH + 40][0], 240);
        EXPECT_LT(shore[32 * WIDTH + 40][0], clear[32 * WIDTH + 40][0]);
        EXPECT_EQ(occluded[32 * WIDTH + 40], black);

        // A straight bank on the left only intersects the outer area rays.
        // It must produce a penumbra rather than a single binary boundary.
        auto bank = open;
        for (unsigned y = 0; y < SIZE.y(); ++y)
            for (unsigned x = 0; x < 4; ++x)
                bank[y * SIZE.x() + x][0] = 1;
        auto bankFrame = draw(SIZE, clearLiquid, optics, bank, {}, {}, black, white, black, false,
                              0, 0, 1, 0, 0);
        auto bankPan = draw(SIZE, clearLiquid, optics, bank, {}, {8, 0}, black, white, black, false,
                            12, 0, 1, 0, 0);
        auto shade = [&](unsigned x) { return bankFrame[24 * WIDTH + x][0]; };
        EXPECT_LT(shade(32), shade(37));
        EXPECT_LT(shade(37), shade(46));
        EXPECT_GT(shade(32), 0);
        for (unsigned x = 31; x < 48; ++x)
            EXPECT_EQ(bankPan[24 * WIDTH + x + 8], bankFrame[24 * WIDTH + x]);
        // At night a red lamp on the right should only lose its own channels
        // to a wall between source and receiver, not to a wall behind it.
        auto lampWall = open;
        for (unsigned y = 0; y < SIZE.y(); ++y)
            lampWall[y * SIZE.x() + 7][0] = 1.0f;
        auto night = [&](auto const& cells, int count) {
            return draw(SIZE, clearLiquid, optics, cells, {}, {}, black, white, black, false, 0, 0,
                        1, 0, 0, count, 0.0f);
        };
        auto lampClear = night(open, 1);
        auto lampBlocked = night(lampWall, 1);
        auto noLamp = night(lampWall, 0);
        auto receiver = 44 * WIDTH + 44;
        EXPECT_LT(lampBlocked[receiver][0], lampClear[receiver][0]);
        EXPECT_EQ(lampBlocked[receiver][2], lampClear[receiver][2]);
        EXPECT_EQ(lampBlocked[44 * WIDTH + 76], lampClear[44 * WIDTH + 76]);
        EXPECT_EQ(noLamp[receiver], white);
    }

    // Waves advance with presentation time but stay anchored to the world
    // origin: translating both the map origin and its screen offset keeps the
    // same world point under the same wave phase.
    {
        constexpr Vec2U SIZE{12, 8};
        std::vector<RgbaF> liquid(SIZE[0] * SIZE[1], RgbaF{1, 2, 1, 8});
        std::vector<RgbaF> optics(SIZE[0] * SIZE[1], RgbaF{0, 0, 0, 0});
        std::vector<RgbaF> occlusion(SIZE[0] * SIZE[1], RgbaF{0, 0, 1, 0});
        auto first = draw(SIZE, liquid, optics, occlusion, {}, {}, black, black, black, false, 0, 0,
                          0, 0, 3);
        auto later = draw(SIZE, liquid, optics, occlusion, {}, {}, black, black, black, false, 1, 0,
                          0, 0, 3);
        auto shifted = draw(SIZE, liquid, optics, occlusion, {1, 0}, {8, 0}, black, black, black,
                            false, 0, 0, 0, 0, 3);
        bool advanced = false, anchored = true;
        for (unsigned y = 1; y != 16; ++y)
            for (unsigned x = 8; x != WIDTH - 8; ++x) {
                advanced |= first[y * WIDTH + x] != later[y * WIDTH + x];
                anchored &= first[y * WIDTH + x] == shifted[y * WIDTH + x];
            }
        EXPECT_TRUE(advanced);
        EXPECT_TRUE(anchored);
    }
}

void write_water_bridge_assets(Logger& logger, String const& overlay) {
    write_world_painter_assets(overlay);
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    Buffer png;
    checked(Image::filled({8, 8}, Vec4B::filled(255)).write_png(logger, png));
    checked(File::write_file(png.take_data(), File::relative_to(overlay, "white.png")));
    writeAsset("bridge.material", R"({
      "materialId":1, "materialName":"bridge", "category":"test", "collisionKind":"Block",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/bridge.config", "renderParameters":{}
    })");
    writeAsset("bridge.config", R"({
      "texture":"/white.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]]]}]]],
      "opticalProperties":{"absorption":[2,0,0]}
    })");
}

TEST_F(VulkanRendererRegression, RainFilmKeepsPoolReflection) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_water_bridge_assets(logger, overlay);
    // Blue measures transmission; only the green backdrop can contribute a reflection.
    auto liquid = [&](int id, String const& name, String const& optics) {
        auto config = String(R"({"tickDelta":1,"texture":"/white.png","color":[0,0,180,255],
            "bottomLightMix":[255,255,255],"textureMovementFactor":0,"name":")") +
                      name + "\",\"liquidId\":" + String(std::to_string(id)) +
                      ",\"opticalProperties\":" + optics + "}";
        checked(File::write_file(config, File::relative_to(overlay, name + ".liquid")));
    };
    liquid(
        1, "water",
        R"({"absorption":[0.1,0.065,0.045],"reflectivity":0.4,"roughness":0.15,"refractionStrength":0.6})");
    liquid(
        2, "swampwater",
        R"({"absorption":[0.32,0.36,0.72],"reflectivity":0.26,"roughness":0.5,"refractionStrength":0.35})");
    liquid(
        3, "tarliquid",
        R"({"absorption":[1.8,2.1,2.0],"reflectivity":0.44,"roughness":0.35,"refractionStrength":0.05})");
    auto root = world_painter_test_root(directory, overlay);
    auto configuration = checked(root->configuration());
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterEffects", true));
    checked(configuration->set("waterSpecularStrength", 0.0));
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    load_water_surface_config();
    load_water_surface_effects();
    checked(renderer->set_output_settings({RenderOutputMode::Sdr, 0.0f}));

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {0, 0};
    checked(frame.tiles.set_size({128, 80}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    frame.backgroundOverlays.push_back(
        Drawable::make_poly(PolyF(RectF(-10, 0, 10, 6)), Color::rgb(0, 255, 0), {64, 32}));
    for (int x = 58; x < 70; ++x) {
        for (int y = 24; y < 32; ++y) {
            frame.tiles(x, y).liquidId = 1 + (x - 58) / 4;
            frame.tiles(x, y).liquidLevel = 255;
        }
    }
    auto& camera = painter->camera();
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(1.0f);
    painter->set_camera_position(frame.geometry, {64, 32});
    constexpr std::array COLUMNS{60, 64, 68};
    auto draw = [&](int level) {
        for (int x : COLUMNS) {
            auto& cap = frame.tiles(x, 32);
            cap = air;
            if (level > 0) {
                cap.liquidId = 1;
                cap.liquidLevel = level;
            }
        }
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select("interface");
        return pixels();
    };
    auto index = [&](int x, float depth) {
        auto p = Vec2U(camera.world_to_screen({x + 0.5f, 32 - depth}));
        return p.y() * WIDTH + p.x();
    };
    auto before = draw(0);
    for (int level : {1, 26, 64, 96, 128, 255}) {
        SCOPED_TRACE(level);
        auto during = draw(level);
        auto after = draw(0);
        EXPECT_EQ(after, before);
        for (int x : COLUMNS) {
            SCOPED_TRACE(x);
            for (float depth : {0.5f, 1.5f, 2.5f}) {
                SCOPED_TRACE(depth);
                auto i = index(x, depth);
                auto a = before[i][1], b = during[i][1];
                EXPECT_GT(a, 0);
                if (level == 1)
                    EXPECT_NEAR(a, b, 2);
                // The farthest mirror also fades at the capture boundary.
                if (level <= 96)
                    EXPECT_GT(b, depth < 2.0f ? a / 2 : 0);
                if (level == 255 && x != 60)
                    EXPECT_EQ(b, 0);
                if (depth == 1.5f)
                    RecordProperty(std::format("level{}_x{}", level, x),
                                   std::format("{}/{}/{}", a, b, after[i][1]));
            }
        }
    }

    // Without reflection, the upper film must not deepen the other liquid.
    checked(configuration->set("waterReflectionStrength", 0.0));
    auto dry = draw(0);
    auto wet = draw(96);
    for (int x : {64, 68}) {
        auto i = index(x, 1.5f);
        EXPECT_EQ(dry[i][1], 0);
        EXPECT_GT(dry[i][2], 0);
        EXPECT_EQ(dry[i], wet[i]);
    }

    // Droplets over a partially filled row don't touch the surface. A solid
    // ceiling over a film, on the other hand, must keep the pool sealed.
    checked(configuration->set("waterReflectionStrength", 1.0));
    for (int x : COLUMNS)
        frame.tiles(x, 31).liquidLevel = 192;
    auto gap = draw(0);
    auto suspended = draw(64);
    for (int x : COLUMNS) {
        auto i = index(x, 1.5f);
        EXPECT_GT(gap[i][1], 0);
        EXPECT_EQ(gap[i], suspended[i]);
        frame.tiles(x, 31).liquidLevel = 255;
        frame.tiles(x, 33).foreground = 1;
    }
    auto sealed = draw(64);
    for (int x : COLUMNS)
        EXPECT_EQ(sealed[index(x, 1.5f)][1], 0);
}

TEST_F(VulkanRendererRegression, WaterAbsorptionFollowsConnectedPoolUnderOverhangs) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_water_bridge_assets(logger, overlay);
    checked(File::write_file(String(R"({
      "liquidId":1, "name":"pool", "tickDelta":1, "texture":"/white.png",
      "color":[255,255,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0.10,0.065,0.045],"reflectivity":0}
    })"),
                             File::relative_to(overlay, "pool.liquid")));
    checked(File::write_file(String(R"({
      "liquidId":2, "name":"clear", "tickDelta":1, "texture":"/white.png",
      "color":[255,255,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0,0,0],"reflectivity":0}
    })"),
                             File::relative_to(overlay, "clear.liquid")));
    auto root = world_painter_test_root(directory, overlay);
    auto configuration = checked(root->configuration());
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterEffects", true));
    checked(configuration->set("waterShadowStrength", 0.0));
    checked(configuration->set("waterSpecularStrength", 0.0));
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    load_water_surface_config();
    load_water_surface_effects();
    checked(renderer->set_output_settings({RenderOutputMode::Sdr, 0.0f}));

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {0, 0};
    checked(frame.tiles.set_size({128, 96}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    auto fill = [&](int x, int top, bool capped, int id = 1) {
        for (int y = 1; y < top; ++y) {
            auto& tile = frame.tiles(x, y);
            tile.liquidId = id;
            tile.liquidLevel = 255;
        }
        if (capped)
            frame.tiles(x, top).foreground = 1;
    };
    auto& camera = painter->camera();
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(0.25f);
    auto paint = [&](float centerY) {
        painter->set_camera_position(frame.geometry, {64, centerY});
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select("interface");
        return pixels();
    };
    auto sample = [&](auto const& image, float x, float y) {
        auto p = Vec2U(camera.world_to_screen({x, y}));
        return image[p.y() * WIDTH + p.x()];
    };
    auto expected = [](double depth) {
        return sdr_reference({std::exp(-0.10 * depth), std::exp(-0.065 * depth),
                              std::exp(-0.045 * depth)},
                             0.0);
    };

    // The first overhang touches the waterline. The second dips four tiles
    // into the pool. A separate capped pool lies beyond a different liquid.
    frame.tiles.fill(air);
    for (int x = 44; x < 84; ++x) {
        if (x < 67)
            fill(x, 44, false);
        else if (x < 70)
            fill(x, 44, true);
        else if (x < 76)
            fill(x, 40, true);
        else
            fill(x, 32, true, x == 76 ? 2 : 1);
    }
    auto image = paint(32);
    for (int y : {36, 28, 20}) {
        auto left = sample(image, 66.75f, y + 0.25f);
        auto right = sample(image, 67.25f, y + 0.25f);
        RecordProperty(std::format("boundary_y{}", y),
                       std::format("{},{},{}/{},{},{}", left[0], left[1], left[2], right[0],
                                   right[1], right[2]));
        EXPECT_EQ(left, right);
        EXPECT_EQ(left, sample(image, 75.75f, y + 0.25f));
        auto p = Vec2U(camera.world_to_screen({66.75f, y + 0.25f}));
        expect_pixel(image, WIDTH, p.x(), p.y(), expected(43.75 - y), 1);
    }
    auto pool = Vec2U(camera.world_to_screen({77.25f, 28.25f}));
    expect_pixel(image, WIDTH, pool.x(), pool.y(), expected(3.75), 1);
    auto clear = Vec2U(camera.world_to_screen({76.25f, 28.25f}));
    expect_pixel(image, WIDTH, clear.x(), clear.y(), expected(0.0), 1);

    // Follow the same pixel as the surface leaves the padded effect map.
    // Finally clip the snapshot exactly at the last known wet row.
    frame.tiles.fill(air);
    for (int x = 44; x < 84; ++x)
        fill(x, 70, x >= 67);
    auto upper = paint(48);
    auto deep = sample(upper, 66.75f, 40.25f);
    auto lower = paint(32);
    EXPECT_EQ(deep, sample(lower, 66.75f, 40.25f));
    EXPECT_EQ(deep, sample(lower, 67.25f, 40.25f));
    checked(frame.tiles.set_size({128, 70}));
    frame.tiles.fill(air);
    for (int x = 44; x < 84; ++x)
        fill(x, 70, false);
    auto clipped = paint(32);
    EXPECT_EQ(deep, sample(clipped, 67.25f, 40.25f));
}

TEST_F(VulkanRendererRegression, NarrowWorldOpticsFollowTerrainAcrossWetAndDryFrames) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_water_bridge_assets(logger, overlay);
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    writeAsset("pool.liquid", R"({
      "liquidId":1, "name":"pool", "tickDelta":1, "texture":"/white.png",
      "color":[0,0,255,255], "bottomLightMix":[255,255,255], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0,0,0.7],"reflectivity":1}
    })");
    auto root = world_painter_test_root(directory, overlay);
    auto configuration = checked(root->configuration());
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterEffects", true));
    checked(configuration->set("waterShadowStrength", 0.0));
    checked(configuration->set("waterSpecularStrength", 0.0));
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    load_water_surface_config();
    load_water_surface_effects();

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(64, 128);
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    frame.tileMinPosition = {-9, 0};
    checked(frame.tiles.set_size({84, 66}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    RenderTile water = air;
    water.liquidId = 1;
    water.liquidLevel = 255;
    // The bridge crosses a chunk seam. Leave one air tile over the water
    // so that its open surface reflects the foreground in both chunks.
    // Visible x=55 aliases x=-9; its second snapshot copy stays air.
    constexpr std::array COLUMNS{-9, 28, 29, 30, 31, 32, 33, 34, 35};
    for (int x : COLUMNS)
        frame.tiles(x - frame.tileMinPosition.x(), 33).foreground = 1;
    auto fillPool = [&](RenderTile const& fill) {
        for (int x : COLUMNS)
            for (int y = 28; y < 32; ++y)
                frame.tiles(x - frame.tileMinPosition.x(), y) = fill;
    };

    auto& camera = painter->camera();
    camera.set_screen_size({WIDTH, HEIGHT});
    camera.set_pixel_ratio(0.25f);
    // Inspect the persistent captures independently of the final composite.
    solid("readReflection", R"({"blitFrameBuffer":"waterReflection"})");
    solid("readSurface", R"({"blitFrameBuffer":"waterSurface"})");
    auto paint = [&](float centerX, char const* output = "interface") {
        // 48 visible tiles plus the border put the map origin at -9, not
        // its nearest wrapped image at 55. Pan by half a tile (one pixel).
        painter->set_camera_position(frame.geometry, {centerX, 32});
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select(output);
        return pixels();
    };
    auto sample = [&](std::vector<Pixel> const& image, float x, float y) {
        auto pixel = Vec2U(camera.world_to_screen({x, y}));
        return image[pixel.y() * WIDTH + pixel.x()];
    };
    auto expectWet = [&](float centerX) {
        SCOPED_TRACE(centerX);
        auto image = paint(centerX);
        // Include the first and last pixel of the bridge after the pan.
        for (float x : {28.25f, 31.5f, 32.5f, 35.75f, 55.5f}) {
            SCOPED_TRACE(x);
            auto bridge = sample(image, x, 33.5f);
            EXPECT_GT(bridge[0], 0);
            EXPECT_LT(bridge[0], bridge[1]);  // Red absorbed by white terrain.
            auto deep = sample(image, x, 29.5f);
            EXPECT_GT(deep[2], 0);
            EXPECT_LT(deep[2], sample(image, x, 31.5f)[2]);  // Blue absorbed with depth.
        }
        for (float x : {31.5f, 32.5f}) {
            // Only the reflected bridge can contribute red and green here.
            auto reflected = sample(image, x, 30.5f);
            EXPECT_GT(reflected[0], 0);
            EXPECT_LT(reflected[0], reflected[1]);
        }
    };
    fillPool(water);
    expectWet(32.0f);

    // After a pan, the old bridge's right edge would be black in a fresh capture.
    checked(configuration->set("waterReflectionStrength", 0.0));
    auto unreflected = paint(34.0f);
    EXPECT_EQ(sample(unreflected, 31.5f, 30.5f)[1], 0);
    EXPECT_LT(sample(unreflected, 31.5f, 29.5f)[2], sample(unreflected, 31.5f, 31.5f)[2]);
    EXPECT_GT(sample(paint(34.0f, "readReflection"), 37.5f, 33.5f)[1], 0);

    checked(configuration->set("waterReflectionStrength", 1.0));
    for (int x : COLUMNS)
        frame.tiles(x - frame.tileMinPosition.x(), 32).foreground = 1;
    EXPECT_GT(sample(paint(34.0f, "readReflection"), 37.5f, 33.5f)[1], 0);
    for (int x : COLUMNS)
        frame.tiles(x - frame.tileMinPosition.x(), 32) = air;

    fillPool(air);
    // The only remaining liquid ends exactly at the bottom viewport edge.
    frame.tiles(31 - frame.tileMinPosition.x(), 15) = water;
    EXPECT_GT(sample(paint(34.0f, "readSurface"), 31.5f, 29.5f)[2], 0);
    frame.tiles(31 - frame.tileMinPosition.x(), 15) = air;
    auto dry = paint(32.0f);
    EXPECT_EQ(sample(dry, 31.5f, 30.5f), (Pixel{0, 0, 0, 255}));
    EXPECT_EQ(sample(dry, 55.5f, 29.5f), (Pixel{0, 0, 0, 255}));
    fillPool(water);
    expectWet(32.5f);

    // An override using the same config can read the reflection even with
    // strength zero and no visible water. Shift the new bridge down four tiles.
    fillPool(air);
    frame.tiles(31 - frame.tileMinPosition.x(), 15) = water;
    checked(configuration->set("waterReflectionStrength", 0.0));
    effect("water", bundled_effect_config("water"),
           "outColor = texelFetch(reflectionScene, min(ivec2(gl_FragCoord.xy) + ivec2(0, 8), "
           "ivec2(screenSize) - 1), 0);");
    painter->invalidate_lighting_texture();
    auto custom = paint(34.0f);
    EXPECT_GT(sample(custom, 28.5f, 29.5f)[1], 0);
    EXPECT_EQ(sample(custom, 37.5f, 29.5f)[1], 0);
}

TEST_F(VulkanRendererRegression, WorldWaterSurfacePreservesForegroundAndNonOptedLiquids) {
    RandomService random(0);
    auto directory = checked(File::temporary_directory(random));
    auto cleanup = make_scope_exit([&] { checked(File::remove_all(directory)); });
    auto overlay = File::relative_to(directory, "assets");
    checked(File::create_directory(overlay));
    write_world_painter_assets(overlay);
    auto writeAsset = [&](String const& name, String const& text) {
        checked(File::write_file(text, File::relative_to(overlay, name)));
    };
    writeAsset("water.liquid", R"({
      "liquidId":1, "name":"water", "tickDelta":1, "texture":"/water.png",
      "color":[24,72,220,200], "bottomLightMix":[20,80,200], "textureMovementFactor":0,
      "opticalProperties":{
        "absorption":[1.8,0.5,0.2], "reflectivity":0.8, "specularity":0.5,
        "refractionStrength":1.5, "roughness":0.15
      }
    })");
    writeAsset("legacy.liquid", R"({
      "liquidId":2, "name":"legacy", "tickDelta":1, "texture":"/legacy.png",
      "color":[190,60,20,210], "bottomLightMix":[180,90,40], "textureMovementFactor":0
    })");
    for (auto const& name : std::array<String, 2>{"water.png", "legacy.png"}) {
        Buffer png;
        checked(Image::filled({8, 8}, Vec4B::filled(255)).write_png(logger, png));
        checked(File::write_file(png.take_data(), File::relative_to(overlay, name)));
    }
    writeAsset("leaf.material", R"({
      "materialId":3, "materialName":"leaf", "category":"test", "collisionKind":"Platform",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/leaf.config", "renderParameters":{}
    })");
    writeAsset("leaf.config", R"({
      "texture":"/leaf.png", "representativePiece":"body", "rules":{},
      "pieces":{"body":{"textureSize":[8,8],"texturePosition":[0,0]}},
      "matches":[["main",[{"matchAllPoints":[],"pieces":[["body",[0,0]]]}]]]
    })");
    Buffer leafPng;
    checked(Image::filled({8, 8}, Vec4B(40, 200, 40, 255)).write_png(logger, leafPng));
    checked(File::write_file(leafPng.take_data(), File::relative_to(overlay, "leaf.png")));
    writeAsset("bank.material", R"({
      "materialId":4, "materialName":"bank", "category":"test", "collisionKind":"Block",
      "damageTable":{"damageFactors":{},"damageRecovery":0},
      "renderTemplate":"/leaf.config", "renderParameters":{}
    })");
    writeAsset("clearwater.liquid", R"({
      "liquidId":3, "name":"clearwater", "tickDelta":1, "texture":"/water.png",
      "color":[255,255,255,0], "bottomLightMix":[0,0,0], "textureMovementFactor":0,
      "opticalProperties":{"absorption":[0,0,0],"reflectivity":0,"refractionStrength":0}
    })");

    Root::Settings settings{};
    settings.assetSources = {overlay};
    settings.assetsSettings.assetTimeToLive = 600;
    settings.assetsSettings.allowRemoteAssets = false;
    settings.defaultConfiguration = json(R"({
      "enhancedLighting": false, "waterEffects": true,
      "waterReflectionStrength": 1, "waterRefractionStrength": 2,
      "waterShadowStrength": 1, "waterShadowDirection": [-0.6, 0.8]
    })");
    settings.storageDirectory = File::relative_to(directory, "storage");
    settings.logLevel = LogLevel::Error;
    auto casterImage = Image::filled({8, 8}, Vec4B(40, 200, 40, 255));
    checked(casterImage.fill_rect({2, 2}, {4, 4}, Vec4B(240, 30, 40, 0)));
    Buffer casterPng;
    checked(casterImage.write_png(logger, casterPng));
    checked(File::write_file(casterPng.take_data(), File::relative_to(overlay, "caster.png")));
    auto root = checked(Root::create(std::move(settings)));
    auto configuration = checked(root->configuration());
    auto painter = checked(WorldPainter::create(*root));
    checked(painter->render_init(renderer));
    load_water_surface_config();
    load_water_surface_effects();

    WorldRenderData frame{};
    frame.geometry = WorldGeometry(128, 128);
    frame.tileMinPosition = {0, 0};
    checked(frame.tiles.set_size({24, 16}));
    RenderTile air{};
    air.foreground = air.background = EMPTY_MATERIAL_ID;
    air.foregroundMod = air.backgroundMod = NO_MOD_ID;
    frame.tiles.fill(air);
    auto tileAt = [&](Vec2I position) -> RenderTile& {
        return frame.tiles(position.x(), position.y());
    };
    for (int x = 6; x < 10; ++x)
        for (int y = 8; y < 11; ++y) {
            auto& tile = tileAt({x, y});
            tile = air;
            tile.liquidId = 1;
            tile.liquidLevel = 255;
        }
    for (int x = 11; x < 14; ++x)
        for (int y = 8; y < 11; ++y) {
            auto& tile = tileAt({x, y});
            tile = air;
            tile.liquidId = 2;
            tile.liquidLevel = 255;
        }
    // A partial opted-in tile over a partial non-opted tile keeps the legacy
    // centered-square shape; the same tile over a full non-opted tile is
    // bottom-anchored. Shape is explicit per tile, so neither depends on the
    // lower liquid's opt-in state.
    tileAt({11, 9}).liquidLevel = 128;
    for (auto position : {Vec2I{11, 10}, Vec2I{12, 10}}) {
        auto& tile = tileAt(position);
        tile = air;
        tile.liquidId = 1;
        tile.liquidLevel = 128;
    }
    // A non-empty, non-blocking foreground below still selects the bottom
    // anchored shape even though its liquid is partial and non-opted.
    tileAt({13, 9}).foreground = 3;
    tileAt({13, 9}).liquidLevel = 128;
    {
        auto& tile = tileAt({13, 10});
        tile = air;
        tile.liquidId = 1;
        tile.liquidLevel = 128;
    }
    frame.isFullbright = true;
    auto& sky = frame.skyRenderData;
    sky.dayLevel = sky.skyAlpha = 1;
    sky.topRectColor = sky.bottomRectColor = Color::PALETTE_BLACK;
    sky.flashColor = Color::PALETTE_CLEAR;
    constexpr Vec2F CENTER{9, 9};
    constexpr Vec2F OVERLAY_POSITION{7.5f, 9.0f};
    frame.foregroundOverlays.push_back(
        Drawable::make_poly(PolyF(RectF(-0.25f, -0.25f, 0.25f, 0.25f)), Color::rgb(255, 0, 255),
                            OVERLAY_POSITION));
    painter->camera().set_screen_size({WIDTH, HEIGHT});
    painter->camera().set_pixel_ratio(1.0f);
    painter->set_camera_position(frame.geometry, CENTER);

    auto paint = [&] {
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, [] { return std::expected<bool, StarException>(true); }));
        select("interface");
        auto size = painter->camera().screen_size();
        return pixels(size.x(), size.y());
    };
    auto sample = [&](std::vector<Pixel> const& image, Vec2F world, unsigned width = WIDTH) {
        auto pixel = painter->camera().world_to_screen(world);
        return image[static_cast<unsigned>(pixel.y()) * width + static_cast<unsigned>(pixel.x())];
    };
    constexpr Vec2F WATER_SAMPLE{6.5f, 9.0f};
    constexpr Vec2F LEGACY_SAMPLE{11.5f, 9.0f};
    constexpr Vec2F DRY_SAMPLE{4.5f, 6.5f};
    constexpr Vec2F CENTERED_INSIDE{11.5f, 10.26f};
    constexpr Vec2F CENTERED_OUTSIDE{11.1f, 10.9f};
    constexpr Vec2F BOTTOM_INSIDE{12.1f, 10.1f};
    constexpr Vec2F PLATFORM_INSIDE{13.1f, 10.1f};

    auto overlayPixel = painter->camera().world_to_screen(OVERLAY_POSITION);
    auto enabled = paint();
    expect_pixel(enabled, WIDTH, overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255}, 0);
    checked(configuration->set("waterEffects", false));
    auto disabled = paint();
    expect_pixel(disabled, WIDTH, overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255}, 0);
    EXPECT_NE(sample(enabled, WATER_SAMPLE), sample(disabled, WATER_SAMPLE));
    EXPECT_EQ(sample(enabled, LEGACY_SAMPLE), sample(disabled, LEGACY_SAMPLE));
    EXPECT_EQ(sample(enabled, DRY_SAMPLE), sample(disabled, DRY_SAMPLE));
    EXPECT_NE(sample(enabled, CENTERED_INSIDE), sample(disabled, CENTERED_INSIDE));
    EXPECT_EQ(sample(enabled, CENTERED_OUTSIDE), sample(disabled, CENTERED_OUTSIDE));
    EXPECT_NE(sample(enabled, BOTTOM_INSIDE), sample(disabled, BOTTOM_INSIDE));
    EXPECT_NE(sample(enabled, PLATFORM_INSIDE), sample(disabled, PLATFORM_INSIDE));

    // Re-enabling and reloading retained effects must not keep a retired mask.
    checked(configuration->set("waterEffects", true));
    EXPECT_EQ(paint(), enabled);
    load_water_surface_effects();
    EXPECT_EQ(paint(), enabled);

    // A real light-map generation exercises the independent world, reflection
    // and water light states. Constant white light keeps the overlay exact.
    frame.isFullbright = false;
    frame.lightMap = Lightmap(4, 4);
    for (unsigned y = 0; y != 4; ++y)
        for (unsigned x = 0; x != 4; ++x)
            checked(frame.lightMap.set(x, y, Vec3F::filled(1.0f)));
    frame.lightMinPosition = {0, 0};
    frame.lightMapRevision = LightmapRevision{1, 1};
    auto litEnabled = paint();
    expect_pixel(litEnabled, WIDTH, overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255}, 2);
    checked(configuration->set("waterEffects", false));
    auto litDisabled = paint();
    EXPECT_NE(sample(litEnabled, WATER_SAMPLE), sample(litDisabled, WATER_SAMPLE));
    EXPECT_EQ(sample(litEnabled, LEGACY_SAMPLE), sample(litDisabled, LEGACY_SAMPLE));
    EXPECT_EQ(sample(litEnabled, CENTERED_OUTSIDE), sample(litDisabled, CENTERED_OUTSIDE));
    EXPECT_NE(sample(litEnabled, BOTTOM_INSIDE), sample(litDisabled, BOTTOM_INSIDE));
    checked(configuration->set("waterEffects", true));
    frame.isFullbright = true;
    frame.lightMapRevision.reset();

    // Resizing allocates new surface targets; the opt-in liquid boundary and the
    // foreground overlay are re-evaluated against the new maps.
    constexpr Vec2U SMALLER{80, 48};
    resize(SMALLER);
    painter->camera().set_screen_size(SMALLER);
    painter->set_camera_position(frame.geometry, CENTER);
    auto resizedEnabled = paint();
    overlayPixel = painter->camera().world_to_screen(OVERLAY_POSITION);
    expect_pixel(resizedEnabled, SMALLER[0], overlayPixel.x(), overlayPixel.y(), {255, 0, 255, 255},
                 0);
    checked(configuration->set("waterEffects", false));
    auto resizedDisabled = paint();
    EXPECT_NE(sample(resizedEnabled, WATER_SAMPLE, SMALLER[0]),
              sample(resizedDisabled, WATER_SAMPLE, SMALLER[0]));
    EXPECT_EQ(sample(resizedEnabled, LEGACY_SAMPLE, SMALLER[0]),
              sample(resizedDisabled, LEGACY_SAMPLE, SMALLER[0]));
    EXPECT_EQ(sample(resizedEnabled, DRY_SAMPLE, SMALLER[0]),
              sample(resizedDisabled, DRY_SAMPLE, SMALLER[0]));
    EXPECT_NE(sample(resizedEnabled, CENTERED_INSIDE, SMALLER[0]),
              sample(resizedDisabled, CENTERED_INSIDE, SMALLER[0]));
    EXPECT_EQ(sample(resizedEnabled, CENTERED_OUTSIDE, SMALLER[0]),
              sample(resizedDisabled, CENTERED_OUTSIDE, SMALLER[0]));
    EXPECT_NE(sample(resizedEnabled, BOTTOM_INSIDE, SMALLER[0]),
              sample(resizedDisabled, BOTTOM_INSIDE, SMALLER[0]));
    EXPECT_NE(sample(resizedEnabled, PLATFORM_INSIDE, SMALLER[0]),
              sample(resizedDisabled, PLATFORM_INSIDE, SMALLER[0]));
    checked(configuration->set("waterEffects", true));
    effect("inspectSpriteMask", json(R"({
        "includeVBTextures": false,
        "frameBufferTextures": [{"framebuffer":"waterSpriteOcclusion", "texture":"maskMap"}],
        "effectTextures": {"maskMap":{"textureUniform":"maskMap", "textureAddressing":"clamp", "textureFiltering":"nearest"}}
    })"),
           "outColor = vec4(texture(maskMap, uv).r, 0, 0, 1);");
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    constexpr Vec2F CASTER_POSITION{7, 11};
    constexpr Vec2F OVERLAY_SPRITE_POSITION{9, 11};
    constexpr Vec2F NON_CASTER_POSITION{11, 11};
    auto sprite = [&](Vec2F position) {
        return checked(Drawable::make_image(*metadata, AssetPath("/caster.png"), 1.f / TILE_PIXELS,
                                            false, position));
    };
    frame.entityDrawables.resize(2);
    auto& caster = frame.entityDrawables[0];
    caster.castsWaterSpriteShadow = true;

    // Neither a distant sprite nor one merely touching the right edge can cast
    // a shadow. Seed the target so consuming an empty mask pass darkens the water.
    caster.layers.append(RENDER_LAYER_PLAYER, sprite({40, 11}));
    caster.layers.append(RENDER_LAYER_PLAYER, sprite({14, 11}));
    solid("seedSpriteMask", R"({"frameBuffer":"waterSpriteOcclusion"})");
    checked(renderer->start_frame());
    select("seedSpriteMask");
    quad(SMALLER.x(), SMALLER.y());
    select("world");
    checked(painter->render(frame, {}));
    select("interface");
    EXPECT_EQ(pixels(SMALLER.x(), SMALLER.y()), resizedEnabled);

    caster.layers.append(RENDER_LAYER_PLAYER, sprite(CASTER_POSITION));
    caster.layers.append(RENDER_LAYER_OVERLAY, sprite(OVERLAY_SPRITE_POSITION));
    frame.entityDrawables[1].layers.append(RENDER_LAYER_PLAYER, sprite(NON_CASTER_POSITION));
    auto paintMask = [&] {
        checked(renderer->start_frame());
        select("world");
        checked(painter->render(frame, {}));
        select("inspectSpriteMask");
        quad(SMALLER[0], SMALLER[1]);
        return pixels(SMALLER[0], SMALLER[1]);
    };
    auto expectMask = [&](std::vector<Pixel> const& image, Vec2F origin, Vec2F offset,
                          Pixel value) {
        auto pixel = painter->camera().world_to_screen(origin) + offset;
        expect_pixel(image, SMALLER[0], pixel.x(), pixel.y(), value, 0);
    };
    constexpr Pixel BLOCKED{255, 0, 0, 255};
    constexpr Pixel OPEN{0, 0, 0, 255};
    auto covered = paintMask();
    expectMask(covered, CASTER_POSITION, {1, 1}, BLOCKED);
    expectMask(covered, CASTER_POSITION, {4, 4}, OPEN);
    expectMask(covered, OVERLAY_SPRITE_POSITION, {1, 1}, OPEN);
    expectMask(covered, NON_CASTER_POSITION, {1, 1}, OPEN);
    auto shadowOn = paint();
    load_water_effect();
    EXPECT_EQ(paint(), shadowOn);
    caster.castsWaterSpriteShadow = false;
    expectMask(paintMask(), CASTER_POSITION, {1, 1}, OPEN);
    auto shadowOff = paint();
    // The exact same sprites were painted into both world captures; only
    // participation in the occlusion pass changed.
    auto low = painter->camera().world_to_screen({7.0f, 9.0f});
    auto high = painter->camera().world_to_screen({9.0f, 11.0f});
    unsigned darkened = 0;
    for (int y = int(low.y()); y < int(high.y()); ++y)
        for (int x = int(low.x()); x < int(high.x()); ++x) {
            auto index = y * SMALLER.x() + x;
            darkened += shadowOn[index][2] < shadowOff[index][2];
        }
    EXPECT_GT(darkened, 0u);

    // The seed effect above is a second writer, so its mask cannot be
    // retained. Start a normal single-writer generation for the cache cases.
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
    load_water_surface_config();
    load_water_surface_effects();

    // A lamp crossing one silhouette moves its shadow to the opposite side.
    // A transparent, optically neutral liquid lets us observe whether the back
    // wall accidentally receives the shadow a second time during composition.
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("waterReflectionStrength", 0.0));
    checked(configuration->set("waterRefractionStrength", 0.0));
    checked(configuration->set("waterSpecularStrength", 0.0));
    frame.isFullbright = false;
    frame.lightMapRevision = LightmapRevision{2, 1};
    sky.dayLevel = 0;
    frame.tiles.fill(air);
    frame.foregroundOverlays.clear();
    frame.entityDrawables.resize(1);
    auto placeActor = [&](float x) {
        caster.layers.prepare_frame();
        for (int row = 0; row < 2; ++row)
            caster.layers.append(RENDER_LAYER_PLAYER, sprite({x, 10.0f + row}));
    };
    placeActor(8.5f);
    for (int x = 0; x < 24; ++x)
        for (int y = 0; y < 16; ++y) {
            auto& t = tileAt({x, y});
            t.background = 4;
            if (x < 9 && y <= 9)
                t.foreground = 4;
            if (x >= 9 && y <= 9) {
                t.liquidId = 3;
                t.liquidLevel = 255;
            }
        }
    frame.surfaceLightEmitterCount = 1;
    auto& torch = frame.surfaceLightEmitters[0];
    torch.color = Vec3F::filled(1.0f);
    torch.range = 12.0f;
    torch.radius = 0.25f;
    auto casterDelta = [&](float lightX) {
        torch.position = {lightX, 13.0f};
        caster.castsWaterSpriteShadow = false;
        auto clear = paint();
        caster.castsWaterSpriteShadow = true;
        auto cast = paint();
        std::array<int, 2> delta{};
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 48; ++x) {
                auto index =
                    (int(painter->camera().world_to_screen({6, 9}).y()) + y) * SMALLER.x() +
                    int(painter->camera().world_to_screen({6, 9}).x()) + x;
                delta[x / 24] += int(clear[index][1]) - int(cast[index][1]);
            }
        return std::pair{delta, std::move(cast)};
    };
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    native.set_gpu_timing_enabled(true);
    auto [leftLamp, wetBacking] = casterDelta(7);
    EXPECT_GT(leftLamp[1], leftLamp[0]);
    auto [rightLamp, landAndWater] = casterDelta(11);
    EXPECT_GT(rightLamp[0], rightLamp[1]);
    // A stationary caster leaves all local light footprints, then re-enters.
    // Neither the old shadow nor the empty mask may survive that transition.
    torch.position = {52, 13};
    auto distant = paint();
    caster.castsWaterSpriteShadow = false;
    EXPECT_EQ(paint(), distant);
    caster.castsWaterSpriteShadow = true;
    torch.position = {11, 13};
    EXPECT_EQ(paint(), landAndWater);
    checked(configuration->set("waterEffects", false));
    auto [dryDelta, dryBacking] = casterDelta(7);
    EXPECT_GT(dryDelta[1], 0);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_TRUE(std::isfinite(timing->total));
        EXPECT_GE(timing->total, 0.0);
        EXPECT_EQ(timing->water, 0.0);
        EXPECT_EQ(timing->worldReflection, 0.0);
        EXPECT_EQ(timing->postProcess, 0.0);
        EXPECT_NEAR(timing->total,
                    timing->terrainShadow + timing->terrainBounce + timing->waterSpriteMask +
                        timing->world + timing->postProcess + timing->other,
                    1.0e-5);
        RecordProperty("gpu_surface_ms",
                       std::format("bounce={} shadow={} mask={} total={}", timing->terrainBounce,
                                   timing->terrainShadow, timing->waterSpriteMask, timing->total));
    }
    ASSERT_TRUE(renderer->can_cache_terrain_pass(false));
    ASSERT_TRUE(renderer->can_cache_terrain_pass(true));
    // The mask clears every frame. Neither it nor the expensive terrain passes
    // should run for the same inputs, even after an identical light publication.
    frame.lightMapRevision = LightmapRevision{2, 2};
    EXPECT_EQ(paint(), dryBacking);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainShadow, 0.0);
        EXPECT_EQ(timing->terrainBounce, 0.0);
        EXPECT_EQ(timing->waterSpriteMask, 0.0);
    }
    // Screen translation is independent of the tile-relative indirect atlas.
    // Compare both seams, a reversal, an unaligned step and a tile crossing.
    auto pan = [&](Vec2F offset) {
        painter->set_camera_position(frame.geometry, CENTER + offset);
        auto moved = paint();
        painter->invalidate_lighting_texture();
        auto fresh = paint();
        if (fresh != moved) {
            auto const mismatch = std::ranges::mismatch(fresh, moved);
            auto index = static_cast<unsigned>(mismatch.in1 - fresh.begin());
            auto size = painter->camera().screen_size();
            auto quality =
                checked(checked(configuration->get("terrainShadowQuality", 1)).as<std::int64_t>());
            ADD_FAILURE() << "pan " << offset.x() << "," << offset.y() << " at " << size.x() << "x"
                          << size.y() << ", divisor " << (4u >> quality) << ", first pixel "
                          << index % size.x() << "," << index / size.x();
        }
    };
    painter->set_camera_position(frame.geometry, CENTER + Vec2F(0.25f, 0.25f));
    auto diagonal = paint();
    EXPECT_NE(diagonal, dryBacking);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainBounce, 0.0);
    }
    painter->invalidate_lighting_texture();
    EXPECT_EQ(paint(), diagonal);
    pan({0, 0});
    pan({0.125f, 0});
    pan({1, 0});
    checked(configuration->set("waterEffects", true));
    pan({0.75f, 0.5f});
    placeActor(8.75f);
    pan({0.5f, 0.25f});
    placeActor(8.5f);
    checked(configuration->set("waterEffects", false));
    pan({0, 0});
    EXPECT_EQ(paint(), dryBacking);

    // Replacing targets without changing the window size loses both cached images.
    load_water_surface_config();
    load_water_surface_effects();
    EXPECT_EQ(paint(), dryBacking);
    checked(configuration->set("terrainShadows", false));
    auto noShadow = casterDelta(7);
    EXPECT_EQ(noShadow.first[0], 0);
    EXPECT_EQ(noShadow.first[1], 0);
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainShadow, 0.0);
        EXPECT_EQ(timing->waterSpriteMask, 0.0);
    }
    checked(configuration->set("terrainBounce", false));
    checked(configuration->set("materialReflection", false));
    auto opticsDisabled = paint();
    if (native.gpu_timing_supported()) {
        auto timing = native.gpu_timings();
        ASSERT_TRUE(timing);
        EXPECT_EQ(timing->terrainBounce, 0.0);
        EXPECT_EQ(timing->terrainShadow, 0.0);
    }
    checked(configuration->set("enhancedLighting", false));
    EXPECT_EQ(paint(), opticsDisabled);
    checked(configuration->set("enhancedLighting", true));
    checked(configuration->set("terrainShadows", true));
    checked(configuration->set("terrainBounce", true));
    checked(configuration->set("materialReflection", true));
    native.set_gpu_timing_enabled(false);
    // Compare the submerged back wall to the same wall without a water pass,
    // away from the bank (including pixels underneath the actor's shadow).
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) {
            auto origin = painter->camera().world_to_screen({9.5f, 9.0f});
            auto index = (int(origin.y()) + y) * SMALLER.x() + int(origin.x()) + x;
            EXPECT_NEAR(wetBacking[index][1], dryBacking[index][1], 1);
        }
    checked(configuration->set("waterEffects", true));
    // Walk across the bank in quarter-tile increments. With the lamp directly
    // overhead the projection remains visible throughout and follows the actor.
    int firstLand = 0;
    for (int step = 0; step <= 8; ++step) {
        float x = 7.5f + step * 0.25f;
        placeActor(x);
        auto delta = casterDelta(x + 0.5f).first;
        EXPECT_GT(delta[0] + delta[1], 0) << x;
        if (step == 0)
            firstLand = delta[0] - delta[1];
        if (step == 8) {
            EXPECT_GT(firstLand, 0);
            EXPECT_GT(delta[1], delta[0]);
        }
    }

    checked(configuration->set("waterEffects", false));
    constexpr Vec2U ODD{95, 63};
    resize(ODD);
    painter->camera().set_screen_size(ODD);
    painter->set_camera_position(frame.geometry, CENTER);
    // Check both ends of each move against an uncached render, including
    // removal, light-map clamping, a second atlas patch and a terrain edit.
    auto compareFull = [&] {
        auto partial = paint();
        painter->invalidate_lighting_texture();
        EXPECT_EQ(paint(), partial);
        return partial;
    };
    for (int quality : {0, 2, 1}) {
        checked(configuration->set("terrainShadowQuality", quality));
        load_water_surface_config(4u >> quality);
        load_water_surface_effects();
        sky.dayLevel = 0.75f;
        frame.surfaceLightEmitterCount = 2;
        frame.surfaceLightEmitters[1] = torch;
        frame.surfaceLightEmitters[1].position = {12, 11};
        torch.position = {7, 13};
        placeActor(8.5f);
        auto before = paint();
        placeActor(9.5f);
        EXPECT_NE(compareFull(), before);
        // Disjoint silhouettes change together, then the second disappears.
        // Both old projections must be cleared, including across the lamp.
        caster.layers.append(RENDER_LAYER_PLAYER, sprite({5.5f, 11.0f}));
        auto separated = compareFull();
        placeActor(10.25f);
        caster.layers.append(RENDER_LAYER_PLAYER, sprite({6.25f, 11.0f}));
        EXPECT_NE(compareFull(), separated);
        // Removing an overlapping footprint must preserve the stationary
        // caster. Compare against its original image, not just the same grid.
        placeActor(9.5f);
        auto alone = compareFull();
        caster.layers.append(RENDER_LAYER_PLAYER, sprite({9.0f, 10.0f}));
        EXPECT_NE(compareFull(), alone);
        placeActor(9.5f);
        EXPECT_EQ(compareFull(), alone);
        caster.castsWaterSpriteShadow = false;
        compareFull();
        caster.castsWaterSpriteShadow = true;
        torch.position = {11, 12};
        compareFull();
        frame.surfaceLightEmitterCount = 1;
        compareFull();
        auto& wall = tileAt({10, 11});
        wall.foreground = 4;
        compareFull();
        wall.foreground = EMPTY_MATERIAL_ID;
        compareFull();
        checked(frame.lightMap.set(3, 3, Vec3F::filled(1.6f)));
        frame.lightMapRevision = LightmapRevision{3, 1};
        compareFull();
        checked(frame.lightMap.set(3, 3, Vec3F::filled(1.0f)));
        frame.lightMapRevision = LightmapRevision{3, 2};
        compareFull();
        pan({0.5f, 0.5f});
        pan({0, 0});
    }
    // A wide penumbra crossing a tile boundary must still see the transparent
    // cutout in the caster. Compare accelerated cells against the ordinary
    // material map and unrestricted alpha sampling, not just a cold cache.
    sky.dayLevel = 0;
    torch.radius = 2;
    torch.position = {5.75f, 12.5f};
    placeActor(7.875f);
    auto left = paint();
    placeActor(10.125f);
    auto right = paint();
    EXPECT_NE(left, right);
    solid("otherMaskWriter", R"({"frameBuffer":"waterSpriteOcclusion"})");
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
    EXPECT_EQ(paint(), right);
    placeActor(7.875f);
    EXPECT_EQ(paint(), left);

    load_water_surface_config();
    load_water_surface_effects();
    effect("customShadowReader", json(R"({
        "includeVBTextures": false,
        "frameBufferTextures": [{"framebuffer":"terrainShadow", "texture":"rawMap"}],
        "effectTextures": {"rawMap":{"textureUniform":"rawMap"}}
    })"),
           "outColor = texture(rawMap, uv);");
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
    load_water_surface_config();
    load_water_surface_effects();
    ASSERT_TRUE(renderer->can_cache_terrain_pass(false));
    effect("terrainShadow", bundled_effect_config("terrainShadow"), "outColor = vec4(1.0);");
    EXPECT_FALSE(renderer->can_cache_terrain_pass(false));
}

TEST_F(VulkanRendererRegression, ThreadedSurfaceHistoryWaitsOnlyForPossibleRebuilds) {
    load_water_surface_config();
    load_water_surface_effects();
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    effect(frontend, "probe", json("{}"), "outColor = color;");
    ASSERT_TRUE(frontend.can_cache_terrain_pass(false));
    auto present = [&] {
        checked(frontend.finish_frame());
        auto ticket = frontend.frame_ticket();
        checked(frontend.consume_frame(ticket));
        auto image = present_pixels();
        checked(frontend.retire(ticket));
        return image;
    };

    checked(frontend.start_frame());
    present();
    ASSERT_FALSE(native.surface_rebuild_pending());
    auto before = frontend.surface_effect_revision();
    checked(frontend.start_frame(!native.surface_rebuild_pending()));
    EXPECT_TRUE(checked(frontend.switch_effect_config("probe")));
    checked(frontend.set_scissor_rect(RectI(0, 0, WIDTH / 2, HEIGHT)));
    EXPECT_EQ(frontend.surface_effect_revision(), before);
    EXPECT_FALSE(native.scissor_rect());
    frontend.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B(255, 0, 0, 255)));
    checked(frontend.set_scissor_rect({}));
    auto image = present();
    expect_pixel(image, WIDTH, 8, 10, {255, 0, 0, 255});
    expect_pixel(image, WIDTH, WIDTH - 8, 10, {0, 0, 0, 255});

    // Returning to the old extent does not cancel an intervening resize.
    checked(frontend.set_screen_size({0, 0}));
    checked(frontend.set_screen_size({WIDTH, HEIGHT}));
    checked(frontend.start_frame(!native.surface_rebuild_pending()));
    EXPECT_NE(frontend.surface_effect_revision(), before);
    EXPECT_EQ(frontend.surface_effect_revision(), native.surface_effect_revision());
    present();

    before = frontend.surface_effect_revision();
    checked(native.set_v_sync_enabled(true));
    ASSERT_TRUE(native.surface_rebuild_pending());
    checked(frontend.start_frame(!native.surface_rebuild_pending()));
    EXPECT_NE(frontend.surface_effect_revision(), before);
    present();
}

TEST_F(VulkanRendererRegression, SkippedThreadedFrameInvalidatesSurfaceHistory) {
    load_water_surface_config();
    load_water_surface_effects();
    MainThreadDispatcher dispatcher;
    ThreadedRenderer frontend(renderer, dispatcher);
    checked(renderer->set_screen_size({0, 0}));
    checked(frontend.start_frame());
    checked(frontend.set_main_hdr(true));
    auto before = frontend.surface_effect_revision();
    checked(frontend.finish_frame());
    auto ticket = frontend.frame_ticket();
    checked(frontend.consume_frame(ticket));
    ImDrawData empty;
    EXPECT_FALSE(checked(static_cast<VulkanRenderer&>(*renderer).present(empty)));
    checked(frontend.retire(ticket));
    EXPECT_NE(frontend.surface_effect_revision(), before);
}

TEST_F(VulkanRendererRegression, ShadowUpsamplingRejectsSamplesAcrossSolidEdges) {
    // A half-size target at an odd resolution straddles this exact tile edge.
    constexpr Vec2U ODD{95, 63};
    resize(ODD);
    load_water_surface_config();
    load_water_surface_effects();
    effect("shadowStep", json(R"({"includeVBTextures":false,"frameBuffer":"terrainShadow"})"),
           "outColor = vec4(vec3(gl_FragCoord.x < 23.0 ? 0.0 : 1.0), 1.0);");
    constexpr Vec2U SIZE{12, 8};
    std::vector<RgbaF> geometry(SIZE.x() * SIZE.y(), RgbaF{0, 0, 0, -1});
    for (unsigned y = 0; y < SIZE.y(); ++y)
        for (unsigned x = 0; x < 6; ++x)
            geometry[y * SIZE.x() + x][3] = -2;
    auto map = float_image(SIZE, std::span<RgbaF const>(geometry));
    auto light = Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGB24);
    checked(renderer->start_frame());
    select("shadowStep");
    quad(ODD.x() / 2, ODD.y() / 2);
    select("world");
    for (String const& name :
         std::array<String, 3>{"materialForeground", "materialBackground", "materialResponse"})
        checked(renderer->set_effect_texture(name, ImageView(map)));
    checked(renderer->set_effect_texture("lightMap", ImageView(light)));
    checked(renderer->set_effect_parameter("surfaceMapScale", Vec2F(8, 8)));
    checked(renderer->set_effect_parameter("surfaceMapOffset", Vec2F(-1, 0)));
    checked(renderer->set_effect_parameter("lightMapEnabled", true));
    checked(renderer->set_effect_parameter("terrainShadowEnabled", true));
    checked(renderer->set_effect_parameter("enhancedLightingEnabled", true));
    checked(renderer->set_effect_parameter("waterDaylight", 1.0f));
    checked(renderer->set_effect_parameter("materialLayer", 2));
    renderer->render(RenderQuad(RectF(0, 0, ODD.x(), ODD.y()), Vec4B::filled(255), 1.0f));
    select("interface");
    auto frame = pixels(ODD.x(), ODD.y());
    expect_pixel(frame, ODD.x(), 46, 20, {0, 0, 0, 255}, 0);
    expect_pixel(frame, ODD.x(), 47, 20, {255, 255, 255, 255}, 0);
    expect_pixel(frame, ODD.x(), 94, 62, {255, 255, 255, 255}, 0);
}

TEST_F(VulkanRendererRegression, SparseBounceDispatchMatchesRasterAndPreservesCleanPatches) {
    load_water_surface_config();
    auto config = bundled_effect_config("terrainBounce");
    auto fragment = checked(bundled_shader("vulkan/terrainBounce.frag")
                                .replace("#include \"surface_receiver.glsl\"",
                                         bundled_shader("vulkan/surface_receiver.glsl")));
    MainThreadDispatcher dispatcher;
    ThreadedRenderer threaded(renderer, dispatcher);
    effect(threaded, "inspectBounce", json(R"({
      "includeVBTextures":false,
      "frameBufferTextures":[{"framebuffer":"terrainBounce","texture":"atlas"}],
      "effectTextures":{"atlas":{"textureUniform":"atlas"}},
      "effectParameters":{"row":{"type":"int","uniform":"row","default":0}}
    })"),
           "outColor = vec4(4.0 * texelFetch(atlas, ivec2(gl_FragCoord.xy) + ivec2(0,row), 0).rgb, "
           "1);");
    constexpr Vec2U SIZE{32, 32};
    std::vector<RgbaF> geometry(32 * 32, {0, 0, 0, -1});
    for (unsigned y = 0; y < 32; ++y)
        for (unsigned x = 0; x < 32; ++x) {
            if ((x + 2) % 7 == 0 || (y == 14 && x % 3))
                geometry[y * 32 + x] = {0, 0, 0, -2};
            if (x == 11)
                geometry[y * 32 + x] = {0.25f, 0.1f, 0.05f, 2.25f};
            if (y == 22)
                geometry[y * 32 + x] = {0, 0, 0, -3};
        }
    auto cells = float_image(SIZE, std::span<RgbaF const>(geometry));
    std::ranges::fill(geometry, RgbaF{0, 0.9f, 0, 0});
    auto response = float_image(SIZE, std::span<RgbaF const>(geometry));
    std::array<RgbaF, 12> lights{{{0.5f, 12.25f, 12, 1},
                                  {1, 0, 0, 0},
                                  {0, 0, 1, 0},
                                  {7.5f, 15.75f, 9, 1},
                                  {0, 1, 0, 1},
                                  {-1, 0, 0.5f, 0},
                                  {16.25f, 18.5f, 8, 1},
                                  {0, 0, 1, 0},
                                  {0, 0, 1, 0},
                                  {31.5f, 10.5f, 11, 1},
                                  {1, 1, 1, 0},
                                  {0, 0, 1, 0}}};
    auto emitters = float_image({3, 4}, std::span<RgbaF const>(lights));
    for (unsigned i = 0; i < 4; ++i)
        lights[3 * i + 1] = {0, 0, 0, 0};
    auto dark = float_image({3, 4}, std::span<RgbaF const>(lights));
    auto& native = static_cast<VulkanRenderer&>(*renderer);
    auto capture = [&](unsigned mask, Image const& sources, bool measure = false) {
        std::vector<Pixel> atlas;
        for (unsigned row = 0; row < 384; row += HEIGHT) {
            checked(threaded.start_frame());
            if (!row) {
                EXPECT_TRUE(checked(threaded.switch_effect_config("terrainBounce")));
                checked(threaded.set_effect_texture("materialForeground", ImageView(cells)));
                checked(threaded.set_effect_texture("materialResponse", ImageView(response)));
                checked(threaded.set_effect_texture("waterEmitters", ImageView(sources)));
                checked(threaded.set_effect_parameter("waterEmitterCount", 4));
                checked(threaded.set_effect_parameter("surfaceWorldWidth", 32.f));
                checked(threaded.render_terrain_bounce(mask));
            }
            EXPECT_TRUE(checked(threaded.switch_effect_config("inspectBounce")));
            checked(threaded.set_effect_parameter("row", int(row)));
            threaded.render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT)));
            checked(threaded.finish_frame());
            auto ticket = threaded.frame_ticket();
            checked(threaded.consume_frame(ticket));
            auto slice = present_pixels();
            checked(threaded.retire(ticket));
            if (measure) {
                if (auto timing = native.gpu_timings())
                    std::fprintf(stderr, "bounce_dispatches=%u bounce_ms=%.6f\n", vk.dispatches,
                                 timing->terrainBounce);
                return slice;
            }
            atlas.insert(atlas.end(), slice.begin(), slice.end());
        }
        return atlas;
    };

    // A replacement vertex must stay on the original authored draw path.
    checked(threaded.load_effect_config("terrainBounce", config,
                                        {{"vertex", String(std::string_view(gVkVertex))},
                                         {"fragment", fragment}}));
    auto reference = capture(15, emitters);
    auto measure = [&] {
        if (std::getenv("ASTERBOUND_VK_STATS") && native.gpu_timing_supported()) {
            native.set_gpu_timing_enabled(true);
            for (unsigned i = 0; i < 12; ++i)
                EXPECT_TRUE(std::ranges::equal(capture(15, emitters, true),
                                               std::span(reference).first(WIDTH * HEIGHT)));
            native.set_gpu_timing_enabled(false);
        }
    };
    measure();
    EXPECT_EQ(vk.dispatches, 0u);
    auto empty = capture(15, dark);
    checked(threaded.load_effect_config("terrainBounce", config,
                                        {{"vertex", bundled_shader("vulkan/water.vert")},
                                         {"fragment", fragment}}));
    auto full = capture(15, emitters);
    EXPECT_EQ(full, reference);
    VkImageFormatProperties properties{};
    bool available =
        vk.computeQueue &&
        vkGetPhysicalDeviceImageFormatProperties(vk.physical, VK_FORMAT_R16G16B16A16_SFLOAT,
                                                 VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                                     VK_IMAGE_USAGE_SAMPLED_BIT |
                                                     VK_IMAGE_USAGE_STORAGE_BIT |
                                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                                 0, &properties) == VK_SUCCESS;
    if (available) {
        EXPECT_EQ(vk.dispatches, 1u);
        EXPECT_EQ(vk.dispatchDepth, 4u);
    }
    measure();
    auto sparse = capture(0b1010, dark);
    if (available)
        EXPECT_EQ(vk.dispatchDepth, 2u);
    for (unsigned i = 0; i < 4; ++i) {
        auto patch = [i](auto const& atlas) {
            return std::span(atlas).subspan(i * 96 * WIDTH, 96 * WIDTH);
        };
        EXPECT_FALSE(std::ranges::equal(patch(reference), patch(empty)));
        EXPECT_TRUE(std::ranges::equal(patch(sparse), patch(i % 2 ? empty : reference)));
    }
    auto submitted = vk.dispatches;
    EXPECT_EQ(capture(0, emitters), sparse);
    EXPECT_EQ(vk.dispatches, submitted);
    EXPECT_EQ(capture(0b1010, emitters), reference);
}

TEST_F(VulkanRendererRegression, TerrainBounceUsesDirectEmittersAndRespectsCaveWalls) {
    load_water_surface_config();
    load_water_surface_effects();

    constexpr Vec2U MAP_SIZE{12, 8};
    constexpr RgbaF AIR{0.0f, 0.0f, 0.0f, -1.0f};
    constexpr RgbaF SOLID{0.0f, 0.0f, 0.0f, -2.0f};
    constexpr RgbaF UNKNOWN{0.0f, 0.0f, 0.0f, -3.0f};
    constexpr Pixel AMBIENT{24, 24, 24, 255};
    constexpr Vec2F SCALE{8.0f, 8.0f};
    std::vector<RgbaF> background(MAP_SIZE[0] * MAP_SIZE[1], AIR);
    std::vector<RgbaF> response(MAP_SIZE[0] * MAP_SIZE[1]);
    auto backImage = float_image(MAP_SIZE, std::span<RgbaF const>(background));
    auto responseImage = float_image(MAP_SIZE, std::span<RgbaF const>(response));
    Image light = Image::filled({1, 1}, Vec4B(24, 24, 24, 255), PixelFormat::RGB24);
    std::array<RgbaF, 3> emitter{{{2.8f, 3.5f, 8.0f, 0.25f}, {1, 0, 0, 0}, {0, 0, 1, 0}}};
    auto emitterImage = float_image({3, 1}, std::span<RgbaF const>(emitter));
    auto draw = [&](bool enhanced, int emitterCount, int materialLayer, RgbaF partition,
                    Vec2F const& offset = Vec2F{}) {
        auto foreground = background;
        for (unsigned y = 0; y < MAP_SIZE[1]; ++y) {
            foreground[y * MAP_SIZE[0] + 1] = SOLID;  // Lit donor facing the left chamber.
            foreground[y * MAP_SIZE[0] + 4] = partition;
            foreground[y * MAP_SIZE[0] + 7] = SOLID;  // Faces the lamp across the partition.
        }
        auto foregroundImage = float_image(MAP_SIZE, std::span<RgbaF const>(foreground));
        checked(renderer->start_frame());
        if (enhanced && emitterCount) {
            select("terrainBounce");
            checked(renderer->set_effect_texture("materialForeground", ImageView(foregroundImage)));
            checked(renderer->set_effect_texture("materialResponse", ImageView(responseImage)));
            checked(renderer->set_effect_texture("waterEmitters", ImageView(emitterImage)));
            checked(renderer->set_effect_parameter("waterEmitterCount", emitterCount));
            quad(96, 96);
        }
        select("world");
        checked(renderer->set_effect_parameter("terrainBounceEnabled", true));
        checked(renderer->set_effect_texture("materialBackground", ImageView(backImage)));
        checked(renderer->set_effect_texture("materialForeground", ImageView(foregroundImage)));
        checked(renderer->set_effect_texture("materialResponse", ImageView(responseImage)));
        checked(renderer->set_effect_texture("waterEmitters", ImageView(emitterImage)));
        checked(renderer->set_effect_texture("lightMap", ImageView(light)));
        checked(renderer->set_effect_parameter("surfaceMapScale", SCALE));
        checked(renderer->set_effect_parameter("surfaceMapOffset", offset));
        checked(renderer->set_effect_parameter("lightMapScale", SCALE));
        checked(renderer->set_effect_parameter("lightMapEnabled", true));
        checked(renderer->set_effect_parameter("lightMapMultiplier", 1.0f));
        checked(renderer->set_effect_parameter("enhancedLightingEnabled", enhanced));
        checked(renderer->set_effect_parameter("materialLayer", materialLayer));
        checked(renderer->set_effect_parameter("waterEmitterCount", emitterCount));
        renderer->render(RenderQuad(RectF(0, 0, WIDTH, HEIGHT), Vec4B::filled(255), 1.0f));
        select("interface");
        return pixels();
    };
    auto pixel = [](std::vector<Pixel> const& frame, unsigned x, unsigned y) {
        return frame[y * WIDTH + x];
    };

    expect_pixel(draw(false, 1, 1, SOLID), WIDTH, 20, 28, AMBIENT);
    expect_pixel(draw(true, 0, 1, SOLID), WIDTH, 20, 28, AMBIENT);
    expect_pixel(draw(true, 1, 0, SOLID), WIDTH, 20, 28, AMBIENT);
    auto closed = draw(true, 1, 1, SOLID);
    auto lit = pixel(closed, 20, 28);
    EXPECT_GT(lit[0], AMBIENT[0] + 14);
    EXPECT_EQ(lit[1], AMBIENT[1]);
    EXPECT_EQ(lit[2], AMBIENT[2]);
    expect_pixel(closed, WIDTH, 44, 28, AMBIENT);
    expect_pixel(draw(true, 1, 1, UNKNOWN), WIDTH, 44, 28, AMBIENT);
    EXPECT_GT(pixel(draw(true, 1, 1, AIR), 44, 28)[0], AMBIENT[0] + 3);

    // Light the exposed face of a foreground tile without lighting its back.
    auto foreground = draw(true, 1, 2, SOLID);
    EXPECT_GT(pixel(foreground, 32, 28)[0], AMBIENT[0] + 8);
    expect_pixel(foreground, WIDTH, 39, 28, AMBIENT);

    // Different donor rows have different irradiance; the tent must suppress a
    // tile boundary step without flattening that gradient or swimming on pan.
    auto red = [&](unsigned y) { return int(pixel(closed, 20, y)[0]); };
    EXPECT_GT(red(28) - red(20), 8);
    EXPECT_LE(std::abs(red(24) - red(23)), 3);
    auto panned = draw(true, 1, 1, SOLID, {3.0f, -2.0f});
    for (unsigned y : {20u, 23u, 24u, 28u})
        expect_pixel(panned, WIDTH, 23, y - 2, pixel(closed, 20, y), 0);
}

TEST_F(VulkanRendererRegression, WorldEmissionCanChangeBetweenBatchesOnTheSameTarget) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    solid("display", R"({"blitFrameBuffer":"main"})");
    checked(renderer->start_frame());
    select("world");
    checked(renderer->set_effect_parameter("lightMapEnabled", false));
    checked(renderer->set_effect_parameter("worldEmissionEnabled", true));
    quad(WIDTH, HEIGHT, {255, 0, 0, 255});
    checked(renderer->set_effect_parameter("worldEmissionEnabled", false));
    quad(WIDTH / 2, HEIGHT, {0, 255, 0, 255});
    checked(renderer->set_scissor_rect(RectI(0, 0, WIDTH, HEIGHT / 2)));
    quad(WIDTH, HEIGHT, {0, 0, 255, 255});
    checked(renderer->set_scissor_rect({}));
    select("display");
    auto image = pixels();
    expect_pixel(image, WIDTH, 10, 10, {0, 0, 255, 255});
    expect_pixel(image, WIDTH, 10, 50, {0, 255, 0, 255});
    expect_pixel(image, WIDTH, 70, 50, {255, 0, 0, 255});
}

TEST_F(VulkanRendererRegression, WorldParticleEmissionMatchesExpandedQuads) {
    checked(renderer->load_config(json(R"({"frameBuffers":{"main":{"hdr":"Disabled"}}})")));
    bundled_effect("world", bundled_effect_config("world"));
    effect("particleEmission", json(R"({
        "includeVBTextures": false,
        "worldEmissionTexture": "emission"
    })"),
           R"(
        outColor = vec4(texelFetch(emission, ivec2(gl_FragCoord.xy), 0).rgb, 1.0);
    )");
    auto green = checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(0, 255, 0, 255))));
    auto blue = checked(renderer->create_texture(Image::filled({1, 1}, Vec4B(0, 0, 255, 254))));
    renderer->set_multi_texturing_enabled(true);
    auto paint = [&](bool expanded) {
        checked(renderer->start_frame());
        select("world");
        checked(renderer->set_effect_parameter("worldEmissionEnabled", true));
        checked(renderer->set_effect_parameter("lightMapEnabled", false));
        renderer->render(RenderQuad(RectF(4, 8, 28, 24), Vec4B(255, 0, 0, 255),
                                    -RenderVertex::EMISSIVE_MAGNITUDE));
        renderer->render(RenderQuad(green, RectF(16, 8, 40, 24), Vec4B(255, 255, 255, 128),
                                    RenderVertex::EMISSIVE_MAGNITUDE));
        renderer->render(RenderQuad(blue, RectF(40, 8, 52, 24)));
        renderer->render(RenderQuad(green, RectF(48, 8, 60, 24)));
        if (expanded) {
            // A nonuniform quad forces the entire pending batch down the vertex path.
            RenderQuad gradient(RectF(-8, -8, -4, -4));
            gradient.a.color = Vec4B(0, 0, 0, 255);
            renderer->render(std::move(gradient));
        }
        select("particleEmission");
        quad(WIDTH, HEIGHT);
        return pixels();
    };
    auto sprites = paint(false);
    EXPECT_EQ(sprites, paint(true));
    expect_pixel(sprites, WIDTH, 8, 16, {255, 0, 0, 255}, 0);
    expect_pixel(sprites, WIDTH, 44, 16, {0, 0, 255, 255}, 0);
    expect_pixel(sprites, WIDTH, 50, 16, {0, 0, 0, 255}, 0);
    auto overlap = sprites[16 * WIDTH + 20];
    EXPECT_GT(overlap[0], 0u);
    EXPECT_GT(overlap[1], 0u);
}

TEST_F(VulkanRendererRegression, SourceAwareBloomSeparatesEquallyBrightWorldPixels) {
    checked(renderer->load_config(json(R"({
        "frameBuffers": {"main": {"hdr": "Disabled"}, "waterReflection": {}}
    })")));
    bundled_effect("world", bundled_effect_config("world"));
    bundled_effect_as("worldReflection", "world", "waterReflection");
    bundled_effect("interface", bundled_effect_config("interface"));
    effect("bloomProbe", json(R"({
        "includeVBTextures": false,
        "worldEmissionTexture": "emission",
        "frameBufferTextures": [{"framebuffer": "main", "texture": "scene"}],
        "effectTextures": {"scene": {"textureUniform": "scene"}}
    })"),
           R"(
        ivec2 pixel = ivec2(gl_FragCoord.xy);
        vec3 glow = vec3(0.0);
        for (int i = -2; i <= 2; ++i) {
            ivec2 p = clamp(pixel + ivec2(i, 0), ivec2(0), ivec2(screenSize) - ivec2(1));
            vec3 sampleColor = starColorState.y != 0.0 ? texelFetch(emission, p, 0).rgb
                                                        : texelFetch(scene, p, 0).rgb;
            glow += max(sampleColor - 0.5, 0.0);
        }
        outColor = vec4(texelFetch(scene, pixel, 0).rgb + glow * 0.2, 1.0);
    )");
    auto lamp = checked(renderer->create_texture(
        Image::filled({1, 1}, Vec4B(255, 255, 255, 254), PixelFormat::RGBA32)));
    auto white = checked(
        renderer->create_texture(Image::filled({1, 1}, Vec4B::filled(255), PixelFormat::RGBA32)));
    constexpr RectF LAMP_RECT(24, 20, 32, 28);
    constexpr RectF COVERED_RECT(48, 20, 56, 28);
    constexpr RectF WALL_RECT(68, 20, 76, 28);
    constexpr RectF REFLECTION_RECT(36, 20, 44, 28);

    TileTestAssets assets;
    assets.write_png(logger, "white.png", Image::filled({1, 1}, Vec4B::filled(255)));
    auto root = assets.open_root();
    auto metadata = checked(root->content().get<ImageMetadataDatabase>());
    DrawablePainter
        painter(renderer,
                std::make_shared<AssetTextureGroup>(*root,
                                                    checked(renderer->create_texture_group())));
    auto fullbright =
        checked(Drawable::make_image(*metadata, AssetPath("/white.png"), 8.0f, false, {8, 20}));
    auto legacyLight =
        checked(Drawable::make_image(*metadata, AssetPath("/white.png"), 6.0f, false, {58, 20}));

    auto paint = [&](Vec2U size, bool sourceAware, bool bloom, bool authoredLamp = true) {
        checked(renderer->start_frame());
        select("world");
        checked(renderer->set_effect_parameter("worldEmissionEnabled", sourceAware));
        checked(renderer->set_effect_parameter("lightMapEnabled", false));
        renderer->render(RenderQuad(authoredLamp ? lamp : white, LAMP_RECT, Vec4B::filled(255), 1));
        renderer->render(RenderQuad(lamp, COVERED_RECT, Vec4B::filled(255), 1));
        renderer->render(RenderQuad(white, COVERED_RECT, Vec4B::filled(255), 1));
        renderer->render(RenderQuad(white, WALL_RECT, Vec4B::filled(255), 1));
        fullbright.fullbright = authoredLamp;
        legacyLight.spriteEmission = authoredLamp ? Drawable::SpriteEmission::LightSource
                                                  : Drawable::SpriteEmission::FromFullbright;
        checked(painter.draw_drawable(fullbright));
        checked(painter.draw_drawable(legacyLight));

        // This effect shares the world shader but draws only into a helper buffer.
        select("worldReflection");
        renderer->render(RenderQuad(lamp, REFLECTION_RECT, Vec4B::filled(255), 1));
        if (bloom) {
            select("bloomProbe");
            quad(size.x(), size.y());
        } else {
            select("interface");
        }
        return pixels(size.x(), size.y());
    };

    constexpr Vec2U SIZE{WIDTH, HEIGHT};
    constexpr Pixel WHITE{255, 255, 255, 255};
    constexpr Pixel BLACK{0, 0, 0, 255};
    auto scene = paint(SIZE, false, false);
    expect_pixel(scene, WIDTH, 26, 24, WHITE, 0);
    expect_pixel(scene, WIDTH, 10, 24, WHITE, 0);
    expect_pixel(scene, WIDTH, 60, 24, WHITE, 0);
    expect_pixel(scene, WIDTH, 70, 24, WHITE, 0);
    auto fallback = paint(SIZE, false, true);
    EXPECT_GT(fallback[24 * WIDTH + 23][0], 10u);
    EXPECT_EQ(fallback[24 * WIDTH + 23], fallback[24 * WIDTH + 67]);

    auto sourceAware = paint(SIZE, true, true);
    EXPECT_GT(sourceAware[24 * WIDTH + 23][0], 10u);
    EXPECT_GT(sourceAware[24 * WIDTH + 7][0], 10u);
    EXPECT_GT(sourceAware[24 * WIDTH + 57][0], 10u);
    expect_pixel(sourceAware, WIDTH, 67, 24, BLACK, 0);
    expect_pixel(sourceAware, WIDTH, 47, 24, BLACK, 0);
    expect_pixel(sourceAware, WIDTH, 35, 24, BLACK, 0);
    // Emission from the last frame must not survive on unmarked geometry.
    auto unmarked = paint(SIZE, true, true, false);
    for (unsigned x : {7u, 23u, 57u})
        expect_pixel(unmarked, WIDTH, x, 24, BLACK, 0);
    EXPECT_EQ(paint(SIZE, false, true), fallback);

    constexpr Vec2U SMALLER{80, 48};
    resize(SMALLER);
    auto resized = paint(SMALLER, true, true);
    EXPECT_GT(resized[24 * SMALLER.x() + 23][0], 10u);
    expect_pixel(resized, SMALLER.x(), 67, 24, BLACK, 0);
}

}  // namespace
