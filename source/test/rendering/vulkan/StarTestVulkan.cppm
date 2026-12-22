module;
#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>
#include "imgui.h"
#include "gtest/gtest.h"
#include "StarTestDisplay.hpp"

export module star.test_vulkan;

import std;
import star.assets;
import star.application;
import star.buffer;
import star.byte_array;
import star.file;
import star.format;
import star.renderer;
import star.resource_budget;
import star.renderer_vulkan;
import star.logging;
import star.json;
import star.string;
import star.image;
import star.vector;
import star.rect;
import star.random;
import star.root;

using namespace Star;

export namespace vulkan_test {
constexpr unsigned WIDTH = 96, HEIGHT = 64;
using Pixel = std::array<unsigned char, 4>;

template <typename T>
T checked(std::expected<T, StarException> result) {
    if (!result)
        GTEST_LOG_(FATAL) << result.error().what();
    if constexpr (!std::is_void_v<T>)
        return std::move(*result);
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
}  // namespace vulkan_test

using namespace vulkan_test;

namespace {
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

export namespace vulkan_test {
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
}  // namespace vulkan_test
