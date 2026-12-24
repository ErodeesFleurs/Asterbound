module;
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_sdl3.h>

import std;
import star.algorithm;
import star.file;
import star.format;
import star.image;
import star.io_device;
import star.logging;
import star.renderer_vulkan;
import star.string;
import star.vector;

module star.tool_window;

namespace Star {
namespace {
// ImGui holds borrowed texture pointers. Keep replaced previews alive until
// the Vulkan backend has retired all frames referencing their descriptors.
struct Previews {
    std::vector<std::shared_ptr<ImTextureData>> textures;

    void retire() {
        std::erase_if(textures, [](auto const& texture) {
            if (texture.use_count() != 1)
                return false;
            if (texture->Status == ImTextureStatus_Destroyed) {
                ImGui::UnregisterUserTexture(texture.get());
                ImGui::GetPlatformIO().Textures.find_erase(texture.get());
                return true;
            }
            texture->WantDestroyNextFrame = true;
            texture->SetStatus(ImTextureStatus_WantDestroy);
            ++texture->UnusedFrames;
            return false;
        });
    }
};

int failure(std::string const& message) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Asterbound tools", message.c_str(), nullptr);
    return 1;
}

void configure_style() {
    ImGui::StyleColorsDark();
    auto& style = ImGui::GetStyle();
    style.WindowPadding = {18, 16};
    style.FramePadding = {9, 6};
    style.ItemSpacing = {10, 9};
    style.FrameRounding = 4;
    style.GrabRounding = 4;
    style.Colors[ImGuiCol_WindowBg] = {0.075f, 0.09f, 0.12f, 1};
    style.Colors[ImGuiCol_FrameBg] = {0.12f, 0.15f, 0.20f, 1};
    style.Colors[ImGuiCol_Button] = {0.12f, 0.32f, 0.51f, 1};
    style.FontSizeBase = 17;
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImFontConfig config;
    config.SizePixels = style.FontSizeBase;
    io.Fonts->AddFontDefaultVector(&config);
    config.MergeMode = true;
    for (auto path : {SDL_getenv("ASTERBOUND_TOOL_FONT"), "C:/Windows/Fonts/msyh.ttc",
                      "/System/Library/Fonts/PingFang.ttc",
                      "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"}) {
        SDL_PathInfo info{};
        if (path && SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE &&
            io.Fonts->AddFontFromFileTTF(path, style.FontSizeBase, &config))
            break;
    }
}
}  // namespace

std::expected<void, StarException> ToolImage::load(Logger& logger, String const& filename) {
    clear();
    auto file = File::open(filename, IOMode::Read);
    if (!file)
        return std::unexpected(std::move(file.error()));
    auto metadata = Image::read_png_metadata(logger, **file);
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto size = std::get<0>(*metadata);
    if (size[0] > 8192 || size[1] > 8192)
        return std::unexpected(ImageException("Preview exceeds 8192 pixels per side"));
    if (auto rewound = (*file)->seek(0); !rewound)
        return std::unexpected(std::move(rewound.error()));
    auto image = Image::read_png(logger, **file);
    if (!image)
        return std::unexpected(std::move(image.error()));
    if (image->pixel_format() != PixelFormat::RGBA32)
        *image = image->convert(PixelFormat::RGBA32);
    texture_ = std::make_shared<ImTextureData>();
    texture_->Create(ImTextureFormat_RGBA32, image->width(), image->height());
    std::memcpy(texture_->GetPixels(), image->span().data(), image->span().size());
    return {};
}

void ToolImage::draw(float maxWidth, float maxHeight) const {
    if (!texture_ || maxWidth <= 0 || maxHeight <= 0)
        return;
    if (!texture_->RefCount) {
        auto& previews = *static_cast<Previews*>(ImGui::GetIO().UserData);
        previews.textures.push_back(texture_);
        ImGui::RegisterUserTexture(texture_.get());
    }
    float scale = std::min(maxWidth / texture_->Width, maxHeight / texture_->Height);
    ImGui::Image(texture_->GetTexRef(), {texture_->Width * scale, texture_->Height * scale}, {0, 1},
                 {1, 0});
}

int run_tool_window(char const* title, int width, int height, std::function<bool()> const& draw) {
    if (!SDL_Init(SDL_INIT_VIDEO))
        return failure(SDL_GetError());
    auto quit = make_scope_exit([] { SDL_Quit(); });
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>
        window(SDL_CreateWindow(title, width, height,
                                SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE |
                                    SDL_WINDOW_HIGH_PIXEL_DENSITY),
               SDL_DestroyWindow);
    if (!window)
        return failure(SDL_GetError());
    Logger logger;
    auto created = VulkanRenderer::create(logger, *window, true);
    if (!created)
        return failure(created.error().what());
    auto& renderer = **created;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto context = make_scope_exit([] { ImGui::DestroyContext(); });
    configure_style();
    if (!ImGui_ImplSDL3_InitForVulkan(window.get()))
        return failure(SDL_GetError());
    auto platform = make_scope_exit([] { ImGui_ImplSDL3_Shutdown(); });
    Previews previews;
    ImGui::GetIO().UserData = &previews;
    auto shutdown = make_scope_exit([&] {
        renderer.shutdown_gui();
        for (auto& texture : previews.textures)
            ImGui::UnregisterUserTexture(texture.get());
        ImGui::GetIO().UserData = nullptr;
    });
    if (auto initialized = renderer.initialize_gui(); !initialized)
        return failure(initialized.error().what());

    for (;;) {
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, 16)) {
            do {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                    return 0;
            } while (SDL_PollEvent(&event));
        }
        if (!SDL_GetWindowSizeInPixels(window.get(), &width, &height))
            return failure(SDL_GetError());
        if (width <= 0 || height <= 0 || SDL_GetWindowFlags(window.get()) & SDL_WINDOW_MINIMIZED)
            continue;
        if (auto sized = renderer.set_screen_size(Vec2U(width, height)); !sized)
            return failure(sized.error().what());
        if (auto started = renderer.start_frame(); !started)
            return failure(started.error().what());
        renderer.new_gui_frame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin(title, nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        bool keepOpen = draw();
        ImGui::End();
        ImGui::Render();
        if (auto finished = renderer.finish_frame(); !finished)
            return failure(finished.error().what());
        auto presented = renderer.present(*ImGui::GetDrawData());
        if (!presented)
            return failure(presented.error().what());
        if (!keepOpen)
            return 0;
        if (*presented)
            previews.retire();
    }
}
}  // namespace Star
