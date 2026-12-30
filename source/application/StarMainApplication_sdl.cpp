#include "SDL3/SDL.h"
#ifdef STAR_ENABLE_STEAM_INTEGRATION
#include "steam/steam_api.h"
#endif
#ifdef STAR_ENABLE_DISCORD_INTEGRATION
#include "discord/discord.h"
#endif
#ifdef STAR_SYSTEM_WINDOWS
#include <windows.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shlobj.h>
#endif
#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"
import std;
import star.imgui_presentation;
import star.optional;
import star.format;
import star.output_proxy;
import star.json;
import star.string;
import star.map;
import star.file;
import star.io_device;
import star.input_event;
import star.application;
import star.vector;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.rect;
import star.application_controller;
import star.standalone_update;
import star.bi_map;
import star.ref_ptr;
import star.renderer;
import star.main_application;
import star.logging;
import star.casting;
import star.texture_atlas;

import star.renderer_vulkan;
import star.ordered_map;
import star.lru_cache;
import star.random;
import star.hash;
import star.ttl_cache;
import star.list;
import star.image_processing;
import star.image_scaling;

import star.platform_services_pc;

import star.signal_handler;
import star.tick_rate_monitor;
import star.fixed_scheduler;
import star.main_thread_dispatcher;
import star.threaded_renderer;
import star.main_thread_services;
import star.thread;

import star.byte_array;
import star.math_common;
import star.algorithm;
namespace Star {

#ifdef STAR_SYSTEM_WINDOWS
static bool copy_dib_to_clipboard(std::span<std::uint8_t const> buf, unsigned int width,
                                  unsigned int height) {
    std::size_t size = (std::size_t)(width * height * 4u);

    BITMAPV5HEADER hV5{};
    hV5.bV5Size = sizeof(hV5);
    hV5.bV5SizeImage = size;
    hV5.bV5Width = width;
    hV5.bV5Height = height;
    hV5.bV5Planes = 1;
    hV5.bV5BitCount = 32;
    hV5.bV5Compression = BI_RGB;
    hV5.bV5RedMask = 0x00FF0000;
    hV5.bV5GreenMask = 0x0000FF00;
    hV5.bV5BlueMask = 0x000000FF;
    hV5.bV5AlphaMask = 0xFF000000;
    hV5.bV5CSType = LCS_WINDOWS_COLOR_SPACE;
    hV5.bV5Intent = LCS_GM_GRAPHICS;
    if (std::unique_ptr<std::remove_pointer_t<HGLOBAL>, decltype(&GlobalFree)>
            handle(GlobalAlloc(GMEM_MOVEABLE, sizeof(hV5) + size), GlobalFree);
        handle) {
        if (auto dst = static_cast<char*>(GlobalLock(handle.get()))) {
            std::memcpy(dst, &hV5, sizeof(hV5));
            unsigned int sizeI = width * height;
            auto data = reinterpret_cast<unsigned int const*>(buf.data());
            unsigned int* rgba = (unsigned int*)(dst + sizeof(hV5));
            for (unsigned int x = 0; x != sizeI; ++x) {
                unsigned int c = data[x];
                unsigned int v = c & 0xFF00FF00;  // a and g
                v |= c << 16 & 0x00FF0000;        // r
                v |= c >> 16 & 0x000000FF;        // b
                rgba[x] = v;
            }
            GlobalUnlock(handle.get());
        } else {
            return false;
        }

        if (!SetClipboardData(CF_DIBV5, handle.get()))
            return false;
        handle.release();
        return true;
    }

    return false;
}

static bool copy_png_to_clipboard(std::span<char const> buf) {
    if (std::unique_ptr<std::remove_pointer_t<HGLOBAL>, decltype(&GlobalFree)>
            handle(GlobalAlloc(GMEM_MOVEABLE, buf.size()), GlobalFree);
        handle) {
        if (auto dst = static_cast<char*>(GlobalLock(handle.get()))) {
            std::memcpy(dst, buf.data(), buf.size());
            GlobalUnlock(handle.get());
        } else {
            return false;
        }
        if (!SetClipboardData(RegisterClipboardFormatA("PNG"), handle.get()))
            return false;
        handle.release();
        return true;
    }
    return false;
}

[[nodiscard]] static std::expected<bool, StarException>
during_clipboard(SDL_Window* window, std::function<std::expected<void, StarException>()> task) {
    auto props = SDL_GetWindowProperties(window);
    auto handle = (HWND)SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (!handle || !OpenClipboard(handle))
        return false;
    EmptyClipboard();
    auto result = task();
    CloseClipboard();
    if (!result)
        return std::unexpected(std::move(result.error()));
    return true;
}

[[nodiscard]] static std::expected<bool, StarException> copy_file_to_clipboard(String const& path) {
    DROPFILES drop{};
    drop.pFiles = sizeof(DROPFILES);
    drop.pt = {0, 0};
    drop.fNC = false;
    drop.fWide = true;
    auto converted = path.to_wstring();
    if (!converted)
        return std::unexpected(std::move(converted.error()));
    auto& wide = *converted;
    wide.push_back(0);
    wide.push_back(0);
    std::size_t wideSize = wide.size() * sizeof(std::wstring::value_type);
    if (std::unique_ptr<std::remove_pointer_t<HGLOBAL>, decltype(&GlobalFree)>
            handle(GlobalAlloc(GMEM_MOVEABLE, sizeof(DROPFILES) + wideSize), GlobalFree);
        handle) {
        if (auto dst = static_cast<char*>(GlobalLock(handle.get()))) {
            std::memcpy(dst, &drop, sizeof(drop));
            std::memcpy(dst + sizeof(DROPFILES), wide.data(), wideSize);
            GlobalUnlock(handle.get());
        } else {
            return false;
        }
        if (!SetClipboardData(CF_HDROP, handle.get()))
            return false;
        handle.release();
        return true;
    }
    return false;
}
#endif

std::optional<Key> key_from_sdl_key_code(SDL_Keycode sym) {
    static HashMap<int, Key> keyCodeMap{{SDLK_BACKSPACE, Key::Backspace},
                                        {SDLK_TAB, Key::Tab},
                                        {SDLK_CLEAR, Key::Clear},
                                        {SDLK_RETURN, Key::Return},
                                        {SDLK_PAUSE, Key::Pause},
                                        {SDLK_ESCAPE, Key::Escape},
                                        {SDLK_SPACE, Key::Space},
                                        {SDLK_EXCLAIM, Key::Exclaim},
                                        {SDLK_DBLAPOSTROPHE, Key::QuotedBL},
                                        {SDLK_HASH, Key::Hash},
                                        {SDLK_DOLLAR, Key::Dollar},
                                        {SDLK_AMPERSAND, Key::Ampersand},
                                        {SDLK_APOSTROPHE, Key::Quote},
                                        {SDLK_LEFTPAREN, Key::LeftParen},
                                        {SDLK_RIGHTPAREN, Key::RightParen},
                                        {SDLK_ASTERISK, Key::Asterisk},
                                        {SDLK_PLUS, Key::Plus},
                                        {SDLK_COMMA, Key::Comma},
                                        {SDLK_MINUS, Key::Minus},
                                        {SDLK_PERIOD, Key::Period},
                                        {SDLK_SLASH, Key::Slash},
                                        {SDLK_0, Key::Zero},
                                        {SDLK_1, Key::One},
                                        {SDLK_2, Key::Two},
                                        {SDLK_3, Key::Three},
                                        {SDLK_4, Key::Four},
                                        {SDLK_5, Key::Five},
                                        {SDLK_6, Key::Six},
                                        {SDLK_7, Key::Seven},
                                        {SDLK_8, Key::Eight},
                                        {SDLK_9, Key::Nine},
                                        {SDLK_COLON, Key::Colon},
                                        {SDLK_SEMICOLON, Key::Semicolon},
                                        {SDLK_LESS, Key::Less},
                                        {SDLK_EQUALS, Key::Equals},
                                        {SDLK_GREATER, Key::Greater},
                                        {SDLK_QUESTION, Key::Question},
                                        {SDLK_AT, Key::At},
                                        {SDLK_LEFTBRACKET, Key::LeftBracket},
                                        {SDLK_BACKSLASH, Key::Backslash},
                                        {SDLK_RIGHTBRACKET, Key::RightBracket},
                                        {SDLK_CARET, Key::Caret},
                                        {SDLK_UNDERSCORE, Key::Underscore},
                                        {SDLK_GRAVE, Key::Backquote},
                                        {SDLK_A, Key::A},
                                        {SDLK_B, Key::B},
                                        {SDLK_C, Key::C},
                                        {SDLK_D, Key::D},
                                        {SDLK_E, Key::E},
                                        {SDLK_F, Key::F},
                                        {SDLK_G, Key::G},
                                        {SDLK_H, Key::H},
                                        {SDLK_I, Key::I},
                                        {SDLK_J, Key::J},
                                        {SDLK_K, Key::K},
                                        {SDLK_L, Key::L},
                                        {SDLK_M, Key::M},
                                        {SDLK_N, Key::N},
                                        {SDLK_O, Key::O},
                                        {SDLK_P, Key::P},
                                        {SDLK_Q, Key::Q},
                                        {SDLK_R, Key::R},
                                        {SDLK_S, Key::S},
                                        {SDLK_T, Key::T},
                                        {SDLK_U, Key::U},
                                        {SDLK_V, Key::V},
                                        {SDLK_W, Key::W},
                                        {SDLK_X, Key::X},
                                        {SDLK_Y, Key::Y},
                                        {SDLK_Z, Key::Z},
                                        {SDLK_DELETE, Key::Delete},
                                        {SDLK_KP_0, Key::Keypad0},
                                        {SDLK_KP_1, Key::Keypad1},
                                        {SDLK_KP_2, Key::Keypad2},
                                        {SDLK_KP_3, Key::Keypad3},
                                        {SDLK_KP_4, Key::Keypad4},
                                        {SDLK_KP_5, Key::Keypad5},
                                        {SDLK_KP_6, Key::Keypad6},
                                        {SDLK_KP_7, Key::Keypad7},
                                        {SDLK_KP_8, Key::Keypad8},
                                        {SDLK_KP_9, Key::Keypad9},
                                        {SDLK_KP_PERIOD, Key::KeypadPeriod},
                                        {SDLK_KP_DIVIDE, Key::KeypadDivide},
                                        {SDLK_KP_MULTIPLY, Key::KeypadMultiply},
                                        {SDLK_KP_MINUS, Key::KeypadMinus},
                                        {SDLK_KP_PLUS, Key::KeypadPlus},
                                        {SDLK_KP_ENTER, Key::KeypadEnter},
                                        {SDLK_KP_EQUALS, Key::KeypadEquals},
                                        {SDLK_UP, Key::Up},
                                        {SDLK_DOWN, Key::Down},
                                        {SDLK_RIGHT, Key::Right},
                                        {SDLK_LEFT, Key::Left},
                                        {SDLK_INSERT, Key::Insert},
                                        {SDLK_HOME, Key::Home},
                                        {SDLK_END, Key::End},
                                        {SDLK_PAGEUP, Key::PageUp},
                                        {SDLK_PAGEDOWN, Key::PageDown},
                                        {SDLK_F1, Key::F1},
                                        {SDLK_F2, Key::F2},
                                        {SDLK_F3, Key::F3},
                                        {SDLK_F4, Key::F4},
                                        {SDLK_F5, Key::F5},
                                        {SDLK_F6, Key::F6},
                                        {SDLK_F7, Key::F7},
                                        {SDLK_F8, Key::F8},
                                        {SDLK_F9, Key::F9},
                                        {SDLK_F10, Key::F10},
                                        {SDLK_F11, Key::F11},
                                        {SDLK_F12, Key::F12},
                                        {SDLK_F13, Key::F13},
                                        {SDLK_F14, Key::F14},
                                        {SDLK_F15, Key::F15},
                                        {SDLK_F16, Key::F16},
                                        {SDLK_F17, Key::F17},
                                        {SDLK_F18, Key::F18},
                                        {SDLK_F19, Key::F19},
                                        {SDLK_F20, Key::F20},
                                        {SDLK_F21, Key::F21},
                                        {SDLK_F22, Key::F22},
                                        {SDLK_F23, Key::F23},
                                        {SDLK_F24, Key::F24},
                                        {SDLK_NUMLOCKCLEAR, Key::NumLock},
                                        {SDLK_CAPSLOCK, Key::CapsLock},
                                        {SDLK_SCROLLLOCK, Key::ScrollLock},
                                        {SDLK_RSHIFT, Key::RShift},
                                        {SDLK_LSHIFT, Key::LShift},
                                        {SDLK_RCTRL, Key::RCtrl},
                                        {SDLK_LCTRL, Key::LCtrl},
                                        {SDLK_RALT, Key::RAlt},
                                        {SDLK_LALT, Key::LAlt},
                                        {SDLK_RGUI, Key::RGui},
                                        {SDLK_LGUI, Key::LGui},
                                        {SDLK_MODE, Key::AltGr},
                                        {SDLK_APPLICATION, Key::Compose},
                                        {SDLK_HELP, Key::Help},
                                        {SDLK_PRINTSCREEN, Key::PrintScreen},
                                        {SDLK_SYSREQ, Key::SysReq},
                                        {SDLK_PAUSE, Key::Pause},
                                        {SDLK_MENU, Key::Menu},
                                        {SDLK_POWER, Key::Power}};

    return keyCodeMap.maybe(sym);
}

std::optional<Key> key_from_sdl_scancode(SDL_Scancode scancode) {
    static HashMap<int, Key> scanCodeMap{
        {SDL_SCANCODE_A, Key::A},
        {SDL_SCANCODE_B, Key::B},
        {SDL_SCANCODE_C, Key::C},
        {SDL_SCANCODE_D, Key::D},
        {SDL_SCANCODE_E, Key::E},
        {SDL_SCANCODE_F, Key::F},
        {SDL_SCANCODE_G, Key::G},
        {SDL_SCANCODE_H, Key::H},
        {SDL_SCANCODE_I, Key::I},
        {SDL_SCANCODE_J, Key::J},
        {SDL_SCANCODE_K, Key::K},
        {SDL_SCANCODE_L, Key::L},
        {SDL_SCANCODE_M, Key::M},
        {SDL_SCANCODE_N, Key::N},
        {SDL_SCANCODE_O, Key::O},
        {SDL_SCANCODE_P, Key::P},
        {SDL_SCANCODE_Q, Key::Q},
        {SDL_SCANCODE_R, Key::R},
        {SDL_SCANCODE_S, Key::S},
        {SDL_SCANCODE_T, Key::T},
        {SDL_SCANCODE_U, Key::U},
        {SDL_SCANCODE_V, Key::V},
        {SDL_SCANCODE_W, Key::W},
        {SDL_SCANCODE_X, Key::X},
        {SDL_SCANCODE_Y, Key::Y},
        {SDL_SCANCODE_Z, Key::Z},
        {SDL_SCANCODE_0, Key::Zero},
        {SDL_SCANCODE_1, Key::One},
        {SDL_SCANCODE_2, Key::Two},
        {SDL_SCANCODE_3, Key::Three},
        {SDL_SCANCODE_4, Key::Four},
        {SDL_SCANCODE_5, Key::Five},
        {SDL_SCANCODE_6, Key::Six},
        {SDL_SCANCODE_7, Key::Seven},
        {SDL_SCANCODE_8, Key::Eight},
        {SDL_SCANCODE_9, Key::Nine},
        {SDL_SCANCODE_MINUS, Key::Minus},
        {SDL_SCANCODE_EQUALS, Key::Equals},
        {SDL_SCANCODE_LEFTBRACKET, Key::LeftBracket},
        {SDL_SCANCODE_RIGHTBRACKET, Key::RightBracket},
        {SDL_SCANCODE_BACKSLASH, Key::Backslash},
        {SDL_SCANCODE_SEMICOLON, Key::Semicolon},
        {SDL_SCANCODE_APOSTROPHE, Key::Quote},
        {SDL_SCANCODE_GRAVE, Key::Backquote},
        {SDL_SCANCODE_COMMA, Key::Comma},
        {SDL_SCANCODE_PERIOD, Key::Period},
        {SDL_SCANCODE_SLASH, Key::Slash},
        {SDL_SCANCODE_BACKSPACE, Key::Backspace},
        {SDL_SCANCODE_TAB, Key::Tab},
        {SDL_SCANCODE_RETURN, Key::Return},
        {SDL_SCANCODE_ESCAPE, Key::Escape},
        {SDL_SCANCODE_SPACE, Key::Space},
        {SDL_SCANCODE_DELETE, Key::Delete},
        {SDL_SCANCODE_INSERT, Key::Insert},
        {SDL_SCANCODE_HOME, Key::Home},
        {SDL_SCANCODE_END, Key::End},
        {SDL_SCANCODE_PAGEUP, Key::PageUp},
        {SDL_SCANCODE_PAGEDOWN, Key::PageDown},
        {SDL_SCANCODE_UP, Key::Up},
        {SDL_SCANCODE_DOWN, Key::Down},
        {SDL_SCANCODE_LEFT, Key::Left},
        {SDL_SCANCODE_RIGHT, Key::Right},
        {SDL_SCANCODE_F1, Key::F1},
        {SDL_SCANCODE_F2, Key::F2},
        {SDL_SCANCODE_F3, Key::F3},
        {SDL_SCANCODE_F4, Key::F4},
        {SDL_SCANCODE_F5, Key::F5},
        {SDL_SCANCODE_F6, Key::F6},
        {SDL_SCANCODE_F7, Key::F7},
        {SDL_SCANCODE_F8, Key::F8},
        {SDL_SCANCODE_F9, Key::F9},
        {SDL_SCANCODE_F10, Key::F10},
        {SDL_SCANCODE_F11, Key::F11},
        {SDL_SCANCODE_F12, Key::F12},
        {SDL_SCANCODE_F13, Key::F13},
        {SDL_SCANCODE_F14, Key::F14},
        {SDL_SCANCODE_F15, Key::F15},
        {SDL_SCANCODE_F16, Key::F16},
        {SDL_SCANCODE_F17, Key::F17},
        {SDL_SCANCODE_F18, Key::F18},
        {SDL_SCANCODE_F19, Key::F19},
        {SDL_SCANCODE_F20, Key::F20},
        {SDL_SCANCODE_F21, Key::F21},
        {SDL_SCANCODE_F22, Key::F22},
        {SDL_SCANCODE_F23, Key::F23},
        {SDL_SCANCODE_F24, Key::F24},
        {SDL_SCANCODE_KP_0, Key::Keypad0},
        {SDL_SCANCODE_KP_1, Key::Keypad1},
        {SDL_SCANCODE_KP_2, Key::Keypad2},
        {SDL_SCANCODE_KP_3, Key::Keypad3},
        {SDL_SCANCODE_KP_4, Key::Keypad4},
        {SDL_SCANCODE_KP_5, Key::Keypad5},
        {SDL_SCANCODE_KP_6, Key::Keypad6},
        {SDL_SCANCODE_KP_7, Key::Keypad7},
        {SDL_SCANCODE_KP_8, Key::Keypad8},
        {SDL_SCANCODE_KP_9, Key::Keypad9},
        {SDL_SCANCODE_KP_PERIOD, Key::KeypadPeriod},
        {SDL_SCANCODE_KP_DIVIDE, Key::KeypadDivide},
        {SDL_SCANCODE_KP_MULTIPLY, Key::KeypadMultiply},
        {SDL_SCANCODE_KP_MINUS, Key::KeypadMinus},
        {SDL_SCANCODE_KP_PLUS, Key::KeypadPlus},
        {SDL_SCANCODE_KP_ENTER, Key::KeypadEnter},
        {SDL_SCANCODE_KP_EQUALS, Key::KeypadEquals},
        {SDL_SCANCODE_LCTRL, Key::LCtrl},
        {SDL_SCANCODE_RCTRL, Key::RCtrl},
        {SDL_SCANCODE_LSHIFT, Key::LShift},
        {SDL_SCANCODE_RSHIFT, Key::RShift},
        {SDL_SCANCODE_LALT, Key::LAlt},
        {SDL_SCANCODE_RALT, Key::RAlt},
        {SDL_SCANCODE_LGUI, Key::LGui},
        {SDL_SCANCODE_RGUI, Key::RGui},
        {SDL_SCANCODE_MODE, Key::AltGr},
        {SDL_SCANCODE_CAPSLOCK, Key::CapsLock},
        {SDL_SCANCODE_NUMLOCKCLEAR, Key::NumLock},
        {SDL_SCANCODE_SCROLLLOCK, Key::ScrollLock},
        {SDL_SCANCODE_PRINTSCREEN, Key::PrintScreen},
        {SDL_SCANCODE_PAUSE, Key::Pause},
        {SDL_SCANCODE_MENU, Key::Menu},
        {SDL_SCANCODE_APPLICATION, Key::Compose},
        {SDL_SCANCODE_POWER, Key::Power},
        {SDL_SCANCODE_HELP, Key::Help},
        {SDL_SCANCODE_SYSREQ, Key::SysReq},
    };

    return scanCodeMap.maybe(scancode);
}

KeyMod key_mods_from_sdl_key_mods(std::uint16_t mod) {
    return static_cast<KeyMod>(mod);
}

MouseButton mouse_button_from_sdl_mouse_button(std::uint8_t button) {
    switch (button) {
        case SDL_BUTTON_LEFT:
            return MouseButton::Left;
        case SDL_BUTTON_MIDDLE:
            return MouseButton::Middle;
        case SDL_BUTTON_RIGHT:
            return MouseButton::Right;
        case SDL_BUTTON_X1:
            return MouseButton::FourthButton;
        default:
            return MouseButton::FifthButton;
    }
}

ControllerAxis controller_axis_from_sdl_controller_axis(std::uint8_t axis) {
    switch (axis) {
        case SDL_GAMEPAD_AXIS_LEFTX:
            return ControllerAxis::LeftX;
        case SDL_GAMEPAD_AXIS_LEFTY:
            return ControllerAxis::LeftY;
        case SDL_GAMEPAD_AXIS_RIGHTX:
            return ControllerAxis::RightX;
        case SDL_GAMEPAD_AXIS_RIGHTY:
            return ControllerAxis::RightY;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
            return ControllerAxis::TriggerLeft;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
            return ControllerAxis::TriggerRight;
        default:
            return ControllerAxis::Invalid;
    }
}

ControllerButton controller_button_from_sdl_controller_button(std::uint8_t button) {
    switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH:
            return ControllerButton::A;
        case SDL_GAMEPAD_BUTTON_EAST:
            return ControllerButton::B;
        case SDL_GAMEPAD_BUTTON_WEST:
            return ControllerButton::X;
        case SDL_GAMEPAD_BUTTON_NORTH:
            return ControllerButton::Y;
        case SDL_GAMEPAD_BUTTON_BACK:
            return ControllerButton::Back;
        case SDL_GAMEPAD_BUTTON_GUIDE:
            return ControllerButton::Guide;
        case SDL_GAMEPAD_BUTTON_START:
            return ControllerButton::Start;
        case SDL_GAMEPAD_BUTTON_LEFT_STICK:
            return ControllerButton::LeftStick;
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
            return ControllerButton::RightStick;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
            return ControllerButton::LeftShoulder;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
            return ControllerButton::RightShoulder;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            return ControllerButton::DPadUp;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            return ControllerButton::DPadDown;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            return ControllerButton::DPadLeft;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            return ControllerButton::DPadRight;
        case SDL_GAMEPAD_BUTTON_MISC1:
            return ControllerButton::Misc1;
        case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1:
            return ControllerButton::Paddle1;
        case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1:
            return ControllerButton::Paddle2;
        case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2:
            return ControllerButton::Paddle3;
        case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2:
            return ControllerButton::Paddle4;
        case SDL_GAMEPAD_BUTTON_TOUCHPAD:
            return ControllerButton::Touchpad;
        default:
            return ControllerButton::Invalid;
    }
}

class SdlPlatform {
    class ImguiContextScope {
    public:
        explicit ImguiContextScope(ImGuiContext* target = nullptr) noexcept
            : previous_(ImGui::GetCurrentContext()) {
            if (target && target != previous_)
                ImGui::SetCurrentContext(target);
        }

        ImguiContextScope(ImguiContextScope const&) = delete;
        ImguiContextScope& operator=(ImguiContextScope const&) = delete;

        ~ImguiContextScope() {
            if (ImGui::GetCurrentContext() != previous_)
                ImGui::SetCurrentContext(previous_);
        }
    private:
        ImGuiContext* previous_;
    };
public:
    explicit SdlPlatform(std::unique_ptr<Application> application)
        : cursorCache_(cursorRandom_),
          application_(std::move(application)) {}

    [[nodiscard]] std::expected<void, StarException> initialize(StringList cmdLineArgs) {
        if (cmdLineArgs.empty())
            return std::unexpected(
                ApplicationException("Application command line is missing its executable path"));
        String applicationPath = std::move(cmdLineArgs.front());
        cmdLineArgs.erase(cmdLineArgs.begin());
        // SDL changes cwd and the platform consumes flags below. Preserve the
        // original launch context only when a packaged updater is actually present.
        standaloneUpdate_.capture_launch(cmdLineArgs);

        String const platformPrefix = "+platform";
        StringList platformArguments;
        auto nextApplicationArgument = cmdLineArgs.begin();
        for (auto it = cmdLineArgs.begin(); it != cmdLineArgs.end(); ++it) {
            auto platformArgument = it->starts_with(platformPrefix);
            if (!platformArgument)
                return std::unexpected(std::move(platformArgument.error()));
            if (*platformArgument) {
                platformArguments.push_back(std::move(*it));
            } else {
                if (nextApplicationArgument != it)
                    *nextApplicationArgument = std::move(*it);
                ++nextApplicationArgument;
            }
        }
        cmdLineArgs.erase(nextApplicationArgument, cmdLineArgs.end());
        if (auto result = cursorRandom_.seed(); !result)
            return result;

        if (auto nativeBase = dispatcher_.invoke([&]() -> std::expected<void, StarException> {
                SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING, "Asterbound");
                SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_IDENTIFIER_STRING,
                                           "io.github.erodeesfleurs.asterbound");
                SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_URL_STRING,
                                           "https://github.com/ErodeesFleurs/Asterbound");
                SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_TYPE_STRING, "game");

                EmergencyLog::info("Application: Initializing SDL");
                if (!SDL_Init(0))
                    return std::unexpected(ApplicationException(
                        Star::format("Couldn't initialize SDL: {}", SDL_GetError())));
                sdlInitialized_ = true;

                if (auto basePath = SDL_GetBasePath()) {
                    if (auto result = File::change_directory(String(std::string_view(basePath)));
                        !result)
                        return result;
                }

                return {};
            });
            !nativeBase)
            return nativeBase;

        auto signalHandler = SignalHandler::create();
        if (!signalHandler)
            return std::unexpected(std::move(signalHandler.error()));
        signalHandler_.emplace(std::move(*signalHandler));

        EmergencyLog::info("Application: startup...");
        if (auto result = application_->startup(cmdLineArgs); !result)
            return std::unexpected(ApplicationException("Application failed during startup",
                                                        ExceptionDiagnostic(result.error())));
        applicationStarted_ = true;
        logger_ = std::ref(application_->logger());

        return dispatcher_.invoke(
            [&] { return initialize_native(applicationPath, std::move(platformArguments)); });
    }

#ifdef STAR_SYSTEM_LINUX
    std::expected<Image, StarException> read_window_icon(String const& path) {
        File device(path);
        if (auto opened = device.open(IOMode::Read); !opened)
            return std::unexpected(std::move(opened.error()));
        auto image = Image::read_png(logger_->get(), device);
        if (!image)
            return image;
        return process_image_operations(List<ImageOperation>{FlipImageOperation{
                                            FlipImageOperation::Mode::FlipY}},
                                        image->convert(PixelFormat::RGBA32));
    }

    static std::expected<bool, StarException> install_xdg_icon(String const& source) {
        auto home = std::getenv("XDG_DATA_HOME");
        std::string_view suffix = "/icons";
        if (!home || !*home) {
            home = std::getenv("HOME");
            suffix = "/.local/share/icons";
        }
        if (!home || !*home)
            return false;
        auto directory = String::join_with("", String(std::string_view(home)), suffix);
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        auto exists = File::is_directory(*directory);
        if (!exists || !*exists)
            return exists;
        auto path = String::join_with("", *directory, "/asterbound.png");
        if (!path)
            return std::unexpected(std::move(path.error()));
        auto installed = File::is_regular_file(*path);
        if (!installed)
            return installed;
        if (*installed)
            return false;
        if (auto copied = File::copy(source, *path); !copied)
            return std::unexpected(std::move(copied.error()));
        return true;
    }

    std::expected<void, StarException> initialize_window_icon() {
        String const path = ".icon/asterbound.png";
        auto present = File::is_regular_file(path);
        if (!present)
            return logger_->get().warn("Could not inspect window icon '{}': {}", path,
                                       present.error().what());
        if (!*present)
            return {};
        auto image = read_window_icon(path);
        if (!image)
            return logger_->get().warn("Could not read window icon '{}': {}", path,
                                       image.error().what());
        std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>
            surface(SDL_CreateSurfaceFrom(static_cast<int>(image->width()),
                                          static_cast<int>(image->height()),
                                          SDL_PIXELFORMAT_ABGR8888, image->span().data(),
                                          static_cast<int>(image->width() *
                                                           image->bytes_per_pixel())),
                    SDL_DestroySurface);
        if (!surface || !SDL_SetWindowIcon(sdlWindow_.get(), surface.get())) {
            if (auto logged =
                    logger_->get().warn("Could not set window icon '{}': {}", path, SDL_GetError());
                !logged)
                return logged;
        }
        auto installed = install_xdg_icon(path);
        if (!installed)
            return logger_->get().warn("Could not install XDG icon '{}': {}", path,
                                       installed.error().what());
        if (*installed)
            return logger_->get().info("Application: Installed Icon to XDG Icons Directory");
        return {};
    }
#endif

    [[nodiscard]] std::expected<void, StarException>
    initialize_native(String const& applicationPath, StringList platformArguments) {
#ifdef STAR_SYSTEM_LINUX
        // Prefer native Wayland even without fifo-v1, but respect explicit driver overrides.
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "wayland,x11", SDL_HINT_DEFAULT);
        SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_SCALE_TO_DISPLAY, "1");
#endif

        if (auto result = logger_->get().info("Application: Initializing SDL Video"); !result)
            return result;
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            return std::unexpected(ApplicationException(
                Star::format("Couldn't initialize SDL Video: {}", SDL_GetError())));

        if (auto result = logger_->get().info("Application: using Video Driver '{}'",
                                              SDL_GetCurrentVideoDriver());
            !result)
            return result;

        if (auto result = logger_->get().info("Application: Initializing SDL Controller"); !result)
            return result;
        gamepadsAvailable_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        if (gamepadsAvailable_) {
            SDL_SetJoystickEventsEnabled(true);
        } else if (auto logged =
                       logger_->get().warn("Controller input unavailable: {}", SDL_GetError());
                   !logged) {
            return std::unexpected(std::move(logged.error()));
        }

        if (auto result = logger_->get().info("Application: Initializing SDL Audio"); !result)
            return result;
        audioAvailable_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (!audioAvailable_) {
            if (auto logged = logger_->get().warn("Audio playback and capture unavailable: {}",
                                                  SDL_GetError());
                !logged)
                return logged;
        } else if (auto logged = logger_->get().info("Application: using Audio Driver '{}'",
                                                     SDL_GetCurrentAudioDriver());
                   !logged) {
            return std::unexpected(std::move(logged.error()));
        }

        auto platformServices = PcPlatformServices::create(logger_->get(), applicationPath,
                                                           std::move(platformArguments));
        if (!platformServices)
            return std::unexpected(std::move(platformServices.error()));
        platformServices_ = std::move(*platformServices);
        if (platformServices_) {
            mainThreadServices_.emplace(
                MainThreadServices::create(dispatcher_, platformServices_->statistics_service(),
                                           platformServices_->p2p_networking_service(),
                                           platformServices_->user_generated_content_service(),
                                           platformServices_->desktop_service()));
            steamIsFlatpak_ = platformServices_->steam_is_flatpak();
        }
        if (!platformServices_)
            if (auto result = logger_->get().info("Application: No platform services available");
                !result)
                return result;

        if (auto result = logger_->get().info("Application: Creating SDL window"); !result)
            return result;
        SDL_WindowFlags windowFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN;
#ifndef STAR_SYSTEM_MACOS
        windowFlags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
        if (!std::in_range<int>(windowSize_.max()))
            return std::unexpected(ApplicationException("Initial window size exceeds SDL limits"));
        auto initialSize = Vec2I(windowSize_);
        sdlWindow_.reset(SDL_CreateWindow(windowTitle_.utf8().c_str(), initialSize.x(),
                                          initialSize.y(), windowFlags));
        if (!sdlWindow_)
            return std::unexpected(
                ApplicationException::format("Application: Could not create SDL Window: {}",
                                             SDL_GetError()));

#ifndef STAR_SYSTEM_MACOS
        displayScale_ = SDL_GetWindowDisplayScale(sdlWindow_.get());
#endif

#ifdef STAR_SYSTEM_LINUX
        if (auto icon = initialize_window_icon(); !icon)
            return icon;

        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_APP_ICON_NAME, "asterbound");
#endif

        SDL_ShowWindow(sdlWindow_.get());
        SDL_RaiseWindow(sdlWindow_.get());

        int width;
        int height;
        if (!SDL_GetWindowSizeInPixels(sdlWindow_.get(), &width, &height))
            return std::unexpected(ApplicationException::format("Window size: {}", SDL_GetError()));
        windowSize_ = Vec2U(width, height);

        SDL_StopTextInput(sdlWindow_.get());

        if (audioAvailable_) {
            if (auto result = logger_->get().info("Application: Opening audio device"); !result)
                return result;
            audioOutputData_.clear();
            SDL_AudioSpec desired = {.format = SDL_AUDIO_S16, .channels = 2, .freq = 44100};
            sdlAudioOutputStream_.reset(SDL_OpenAudioDeviceStream(
                SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired,
                [](void* userdata, SDL_AudioStream* stream, int len, int) {
                    if (len > 0) {
                        auto& sdlPlatform = *static_cast<SdlPlatform*>(userdata);
                        sdlPlatform.audioOutputData_.resize(len / sizeof(std::int16_t));
                        auto result = sdlPlatform.get_audio_data_(sdlPlatform.audioOutputData_);
                        if (!result) {
                            sdlPlatform.record_audio_error_(std::move(result.error()));
                            return;
                        }
                        SDL_PutAudioStreamData(stream, sdlPlatform.audioOutputData_.data(), len);
                    }
                },
                this));
            if (!sdlAudioOutputStream_) {
                if (auto result = logger_->get().error(
                        "Application: Could not open audio device, no sound available!");
                    !result)
                    return result;
            } else {
                if (auto result = logger_->get().info("Application: Opened default audio device "
                                                      "with 44.1khz / 16 bit stereo audio");
                    !result)
                    return result;
                SDL_ResumeAudioDevice(SDL_GetAudioStreamDevice(sdlAudioOutputStream_.get()));
            }
        }

        auto renderer = VulkanRenderer::create(logger_->get(), *sdlWindow_, true);
        if (!renderer)
            return std::unexpected(std::move(renderer.error()));
        vulkanRenderer_ = std::move(*renderer);
        if (auto result = vulkanRenderer_->set_screen_size(windowSize_); !result)
            return result;
        renderer_ = std::make_shared<ThreadedRenderer>(vulkanRenderer_, dispatcher_);

        cursorCache_.set_time_to_live(std::chrono::milliseconds(30000));

        IMGUI_CHECKVERSION();
        savedImguiContext_.emplace();
        imguiContext_.reset(ImGui::CreateContext());
        if (!imguiContext_)
            return std::unexpected(
                ApplicationException("Application: Could not create ImGui context"));
        ImGui::SetCurrentContext(imguiContext_.get());
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigNavCaptureKeyboard = false;

        ImGui::StyleColorsDark();
        ImGuiStyle& style = ImGui::GetStyle();
        float mainScale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
        style.ScaleAllSizes(mainScale);

        imguiSdlInitialized_ = ImGui_ImplSDL3_InitForVulkan(sdlWindow_.get());
        if (!imguiSdlInitialized_)
            return std::unexpected(
                ApplicationException::
                    format("Application: Could not initialize ImGui SDL backend: {}",
                           SDL_GetError()));
        if (!gamepadsAvailable_)
            ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
        install_imgui_platform_callbacks_();
        if (auto initialized = vulkanRenderer_->initialize_gui(); !initialized)
            return initialized;

        renderTicker_.reset();
        focused_.store((SDL_GetWindowFlags(sdlWindow_.get()) & SDL_WINDOW_INPUT_FOCUS) != 0,
                       std::memory_order_relaxed);
        pollingEnabled_ = true;
        return {};
    }

    ~SdlPlatform() {
        release_resources_();
    }

    using AudioCallback = ApplicationController::AudioCallback;
    [[nodiscard]] std::expected<bool, StarException>
    open_audio_input_device(SDL_AudioDeviceID deviceId, int freq, int channels,
                            AudioCallback callback) {
        close_audio_input_device();
        if (!callback) {
            if (auto result =
                    logger_->get().error("Cannot open audio input with an empty callback");
                !result)
                return std::unexpected(std::move(result.error()));
            return false;
        }
        if (!audioAvailable_)
            return false;
        audioInputCallback_ = std::move(callback);
        SDL_AudioSpec desired = {.format = SDL_AUDIO_S16, .channels = channels, .freq = freq};
        sdlAudioInputStream_.reset(SDL_OpenAudioDeviceStream(
            deviceId, &desired,
            [](void* userdata, SDL_AudioStream* stream, int len, int) {
                if (len > 0) {
                    auto& sdlPlatform = *static_cast<SdlPlatform*>(userdata);
                    sdlPlatform.audioInputData_.resize(len);
                    int received =
                        SDL_GetAudioStreamData(stream, sdlPlatform.audioInputData_.data(), len);
                    if (received > 0)
                        sdlPlatform.audioInputCallback_(
                            std::span(sdlPlatform.audioInputData_).first(received));
                    else if (received < 0)
                        if (auto result =
                                sdlPlatform.logger_->get()
                                    .error("Could not read audio input stream: {}", SDL_GetError());
                            !result)
                            sdlPlatform.record_audio_error_(std::move(result.error()));
                }
            },
            this));

        if (!sdlAudioInputStream_) {
            audioInputCallback_ = {};
            if (auto result =
                    logger_->get().warn("Failed to open audio input device: {}", SDL_GetError());
                !result)
                return std::unexpected(std::move(result.error()));
            return false;
        }
        auto id = SDL_GetAudioStreamDevice(sdlAudioInputStream_.get());
        if (!SDL_ResumeAudioDevice(id)) {
            auto logged =
                logger_->get().warn("Failed to start audio input device: {}", SDL_GetError());
            close_audio_input_device();
            if (!logged)
                return std::unexpected(std::move(logged.error()));
            return false;
        }
        auto name = SDL_GetAudioDeviceName(id);
        if (auto result =
                logger_->get().info("Opened audio input device '{}'", name ? name : "(unknown)");
            !result) {
            close_audio_input_device();
            return std::unexpected(std::move(result.error()));
        }
        return true;
    }

    bool close_audio_input_device() {
        if (sdlAudioInputStream_) {
            if (auto result = logger_->get().info("Closing audio input device"); !result)
                EmergencyLog::error("Application: cleanup logging failed: {}",
                                    Star::output_exception(ExceptionDiagnostic(result.error()),
                                                           true));
            // Detaching takes the stream lock and waits for an in-flight callback.
            SDL_SetAudioStreamPutCallback(sdlAudioInputStream_.get(), nullptr, nullptr);
            sdlAudioInputStream_.reset();
            audioInputCallback_ = {};
            return true;
        }
        return false;
    }

    [[nodiscard]] std::expected<void, StarException> cleanup() {
        if (auto result = cursorCache_.find_ref(currentCursor_); !result)
            return std::unexpected(std::move(result.error()));
        cursorCache_.cleanup();
        return {};
    }

    bool failure_reported() const {
        return failureReported_;
    }

    [[nodiscard]] std::expected<void, StarException> run(StringList cmdLineArgs) {
        auto worker = Thread::
            invoke("ClientLogic",
                   [this, arguments = std::move(
                              cmdLineArgs)]() mutable -> std::expected<void, StarException> {
                       auto result = initialize(std::move(arguments));
                       if (result)
                           result = run_owner_();
                       standaloneUpdate_.shutdown();  // EOF cancels preparation on ordinary quit
                       // Cleanup participates in the same owned error channel; log only once
                       // after all native owners that borrow the Root logger have been joined.

                       // Detach and join audio callbacks before the mixer/application disappear.
                       dispatcher_.invoke([&] {
                           pollingEnabled_ = false;
                           close_audio_output_device_();
                           close_audio_input_device();
                       });
                       if (auto error = take_audio_error_(); error && result)
                           result = std::unexpected(std::move(*error));
                       if (applicationStarted_) {
                           if (auto stopped = application_->shutdown(); !stopped && result)
                               result = std::unexpected(std::move(stopped.error()));
                       }
                       // Application destruction releases its last frontend handles on this
                       // owner. Drain those retirements while main still pumps native calls.
                       if (renderer_) {
                           if (auto drained = renderer_->drain(); !drained && result)
                               result = std::unexpected(std::move(drained.error()));
                       }
                       // SDK callbacks and native diagnostics borrow the Root logger. Join/release
                       // their native owners while the worker is paused and Root is still alive.
                       auto nativeReleased =
                           dispatcher_.invoke([&]() -> std::expected<void, StarException> {
                               dispatcher_.close_schedulers();
                               mainThreadServices_.reset();
                               platformServices_.reset();
                               auto released = renderer_ ? renderer_->release_resources()
                                                         : std::expected<void, StarException>{};
                               release_native_renderer_();
                               return released;
                           });
                       if (!nativeReleased && result)
                           result = std::unexpected(std::move(nativeReleased.error()));
                       if (!result && logger_) {
                           if (auto logged = logger_->get().error_exception("Application: failed",
                                                                            ExceptionDiagnostic(
                                                                                result.error()));
                               !logged) {
                               EmergencyLog::error("{}", Star::exception_report(result.error()));
                               EmergencyLog::error("Application: failure logging failed: {}",
                                                   Star::exception_report(logged.error()));
                           }
                           failureReported_ = true;
                       }
                       application_.reset();
                       logger_.reset();
                       if (renderer_) {
                           if (auto drained = renderer_->drain(); !drained && result)
                               result = std::unexpected(std::move(drained.error()));
                       }
                       ownerDone_.store(true, std::memory_order_release);
                       dispatcher_.wake();
                       return result;
                   });
        if (!worker)
            return std::unexpected(std::move(worker.error()));

        while (!ownerDone_.load(std::memory_order_acquire)) {
            auto observed = dispatcher_.generation();
            if (pollingEnabled_)
                poll_native_events_();
            dispatch_pending_();
            dispatcher_.wait(observed, std::chrono::milliseconds(2));
        }
        dispatch_pending_();
        auto result = worker->finish();
        renderer_.reset();
        release_resources_();
        return result;
    }
private:
    struct ImguiPlatformCallbacks {
        decltype(ImGuiPlatformIO::Platform_GetClipboardTextFn) getClipboardText = nullptr;
        decltype(ImGuiPlatformIO::Platform_SetClipboardTextFn) setClipboardText = nullptr;
        decltype(ImGuiPlatformIO::Platform_SetImeDataFn) setImeData = nullptr;
        decltype(ImGuiPlatformIO::Platform_OpenInShellFn) openInShell = nullptr;
    };

    // SDL owns BackendPlatformUserData and callers may own every public UserData
    // slot. Keep our context association separately instead of replacing either.
    static SdlPlatform& imgui_platform_(ImGuiContext* context) {
        std::lock_guard lock(gImguiPlatformMutex);
        auto* platform = gImguiPlatforms;
        while (platform && platform->imguiCallbackContext_ != context)
            platform = platform->nextImguiPlatform_;
        IM_ASSERT(platform != nullptr && "ImGui platform callback outlived its owner");
        return *platform;
    }

    template <typename Function>
    auto dispatch_imgui_callback_(ImGuiContext* context, Function&& function)
        -> std::invoke_result_t<Function&> {
        return dispatcher_.invoke([&]() -> std::invoke_result_t<Function&> {
            // The core caller is synchronously paused. SDL's callbacks use the current
            // context's backend data rather than their ctx argument, so preserve both.
            ImguiContextScope scope(context);
            return std::invoke(function);
        });
    }

    void install_imgui_platform_callbacks_() {
        auto& platformIo = ImGui::GetPlatformIO();
        originalImguiCallbacks_ = {platformIo.Platform_GetClipboardTextFn,
                                   platformIo.Platform_SetClipboardTextFn,
                                   platformIo.Platform_SetImeDataFn,
                                   platformIo.Platform_OpenInShellFn};
        {
            std::lock_guard lock(gImguiPlatformMutex);
            imguiCallbackContext_ = imguiContext_.get();
            nextImguiPlatform_ = gImguiPlatforms;
            gImguiPlatforms = this;
        }
        if (originalImguiCallbacks_.getClipboardText)
            platformIo.Platform_GetClipboardTextFn = [](ImGuiContext* context) -> const char* {
                auto& platform = imgui_platform_(context);
                return platform.dispatch_imgui_callback_(context, [&] {
                    return platform.originalImguiCallbacks_.getClipboardText(context);
                });
            };
        if (originalImguiCallbacks_.setClipboardText)
            platformIo.Platform_SetClipboardTextFn = [](ImGuiContext* context, const char* text) {
                auto& platform = imgui_platform_(context);
                platform.dispatch_imgui_callback_(context, [&] {
                    platform.originalImguiCallbacks_.setClipboardText(context, text);
                });
            };
        if (originalImguiCallbacks_.setImeData)
            platformIo.Platform_SetImeDataFn = [](ImGuiContext* context, ImGuiViewport* viewport,
                                                  ImGuiPlatformImeData* data) {
                auto& platform = imgui_platform_(context);
                platform.dispatch_imgui_callback_(context, [&] {
                    platform.originalImguiCallbacks_.setImeData(context, viewport, data);
                });
            };
        if (originalImguiCallbacks_.openInShell)
            platformIo.Platform_OpenInShellFn = [](ImGuiContext* context, const char* path) {
                auto& platform = imgui_platform_(context);
                return platform.dispatch_imgui_callback_(context, [&] {
                    return platform.originalImguiCallbacks_.openInShell(context, path);
                });
            };
    }

    void uninstall_imgui_platform_callbacks_() {
        if (!imguiCallbackContext_)
            return;
        // The owner has joined. Restore SDL's callbacks before Shutdown clears the
        // platform handlers and destroys their backend data/clipboard allocation.
        auto& platformIo = ImGui::GetPlatformIO();
        platformIo.Platform_GetClipboardTextFn = originalImguiCallbacks_.getClipboardText;
        platformIo.Platform_SetClipboardTextFn = originalImguiCallbacks_.setClipboardText;
        platformIo.Platform_SetImeDataFn = originalImguiCallbacks_.setImeData;
        platformIo.Platform_OpenInShellFn = originalImguiCallbacks_.openInShell;
        {
            std::lock_guard lock(gImguiPlatformMutex);
            auto** link = &gImguiPlatforms;
            while (*link != this) {
                IM_ASSERT(*link != nullptr);
                link = &(*link)->nextImguiPlatform_;
            }
            *link = nextImguiPlatform_;
            imguiCallbackContext_ = nullptr;
            nextImguiPlatform_ = nullptr;
        }
        originalImguiCallbacks_ = {};
    }

    static auto frame_time_() {
        return std::chrono::time_point_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() + std::chrono::nanoseconds(500));
    }

    using FrameClock =
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::microseconds>;
    bool const traceFrames_ = std::getenv("ASTERBOUND_FRAME_STATS") != nullptr;
    std::optional<FrameClock> queuedInput_;  // Protected by eventMutex_.
    std::optional<FrameClock> ownerInput_;
    std::optional<FrameClock> lastPresent_;

    struct PresentedFrame {
        ThreadedRenderer::FrameTicket ticket;
        ImDrawData* drawData = nullptr;
        Application::FrameTimings timings;
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::microseconds> started{};
        std::chrono::time_point<std::chrono::steady_clock, std::chrono::microseconds> sealed{};
        bool captureKeyboard = false;
        bool captureText = false;
        bool captureMouse = false;
        bool gpuTimingEnabled = false;
        std::optional<FrameClock> input;
        std::int64_t setupUs = 0;
    };

    void dispatch_pending_() {
        // Serialize publication with native dispatch, not with GPU consumption.
        // A queued N+1 getter must never flush past a newly published frame.
        std::unique_lock boundary(pipelineMutex_);
        if (pendingFrame_) {
            auto frame = *pendingFrame_;
            pendingFrame_.reset();
            boundary.unlock();
            consume_frame_(frame);
            boundary.lock();
        }
        if (!pendingFrame_)
            dispatcher_.drain();
    }

    void consume_frame_(PresentedFrame& frame) {
        auto finishStart = frame_time_();
        frame.timings.queued = (finishStart - frame.sealed).count();
        vulkanRenderer_->set_gpu_timing_enabled(frame.gpuTimingEnabled);
        auto result = renderer_->consume_frame(frame.ticket);
        auto presentStart = frame_time_();
        bool presented = false;
        if (result) {
            auto nativePresent = vulkanRenderer_->present(*frame.drawData);
            if (!nativePresent)
                result = std::unexpected(std::move(nativePresent.error()));
            else
                presented = *nativePresent;
        }
        auto presentEnd = frame_time_();
        if (presented) {
            captureKeyboard_ = frame.captureKeyboard;
            captureText_ = frame.captureText;
            captureMouse_ = frame.captureMouse;
        }
        frame.timings.finish += (presentStart - finishStart).count();
        frame.timings.present = (presentEnd - presentStart).count();
        frame.timings.total = (presentEnd - frame.started).count();
        if (frame.gpuTimingEnabled)
            frame.timings.gpu = vulkanRenderer_->gpu_timings();
        float rate = presented ? static_cast<float>(renderTicker_.tick()) : completedRenderRate_;
        {
            // Input already polled used the previous frame's capture policy
            // and must see its camera too. One frame in flight means one cut
            // in the event stream, including when the stream is empty.
            std::lock_guard lock(eventMutex_);
            completedTimings_ = frame.timings;
            completedRenderRate_ = rate;
            if (!result)
                pipelineError_.emplace(std::move(result.error()));
            completedAfter_ = ownerEvents_.size();
            framePresented_ = presented;
        }
        ownerReady_.notify_one();
        if (traceFrames_ && presented) {
            auto const& t = frame.timings;
            auto previous = std::exchange(lastPresent_, presentEnd);
            std::println(stderr,
                         "cpu-frame {} interval_us={} updates={} simulation_us={} setup_us={} "
                         "prepare_us={} gui_us={} seal_us={} queue_us={} consume_us={} "
                         "present_us={} input_us={} width={} height={}",
                         frame.ticket.generation, previous ? (presentEnd - *previous).count() : -1,
                         t.updateCount, t.updates, frame.setupUs, t.render - frame.setupUs, t.gui,
                         t.finish - (presentStart - finishStart).count(), t.queued,
                         (presentStart - finishStart).count(), t.present,
                         frame.input ? (presentEnd - *frame.input).count() : -1, windowSize_[0],
                         windowSize_[1]);
        }
    }

    [[nodiscard]] std::expected<void, StarException> acknowledge_frame_() {
        while (ownerFrame_) {
            bool presented;
            std::optional<StarException> error;
            {
                std::unique_lock lock(eventMutex_);
                // Only shutdown can arrive before main publishes the event cut.
                ownerReady_.wait(lock, [&] { return completedAfter_.has_value(); });
                completedAfter_.reset();
                renderRate_ = completedRenderRate_;
                presented = framePresented_;
                application_->record_frame_timings(completedTimings_);
                error = std::exchange(pipelineError_, {});
            }
            auto ticket = *ownerFrame_;
            ownerFrame_.reset();
            auto retired = renderer_->retire(ticket);
            if (error)
                return std::unexpected(std::move(*error));
            if (!retired)
                return std::unexpected(std::move(retired.error()));
            if (presented) {
                if (auto acknowledged = application_->frame_presented(); !acknowledged)
                    return acknowledged;
            }
        }
        return {};
    }

    [[nodiscard]] std::expected<void, StarException> run_owner_() {
        auto result = [&]() -> std::expected<void, StarException> {
            if (auto initialized =
                    application_->initialize_application(std::make_shared<Controller>(*this));
                !initialized)
                return initialized;
            if (auto initialized = application_->initialize_renderer(renderer_); !initialized)
                return initialized;
            updateTicker_.reset();
            auto frameStart = frame_time_();
            scheduler_.reset(frameStart);
            Application::FrameTimings timings;
            while (!quitRequested_) {
                auto eventStart = frame_time_();
                if (auto error = take_audio_error_())
                    return std::unexpected(std::move(*error));
                if (auto events = process_owner_events_(); !events)
                    return events;
                auto updateStart = frame_time_();
                timings.events += (updateStart - eventStart).count();
                unsigned updatesDue = scheduler_.updates_due(updateStart, maxFrameSkip_);
                auto epoch = scheduler_.update_epoch();
                unsigned updateCount = 0;
                for (; updateCount < updatesDue; ++updateCount) {
                    if (auto updated = application_->update(); !updated)
                        return updated;
                    updateRate_ = static_cast<float>(updateTicker_.tick());
                    if (scheduler_.update_epoch() != epoch) {
                        ++updateCount;
                        break;
                    }
                }
                auto renderStart = frame_time_();
                timings.updates += (renderStart - updateStart).count();
                timings.updateCount += updateCount;
                bool renderSuspended = renderSuspended_.load(std::memory_order_relaxed);
                if (!renderSuspended && !ownerFrame_ && !quitRequested_ &&
                    scheduler_.begin_render(renderStart)) {
                    // Only backend setup touches SDL/GPU. Main owns IO until this call
                    // returns; afterward it does not touch ImGui until consuming us.
                    bool surfaceStable = dispatcher_.invoke([&] {
                        process_imgui_events_();
                        vulkanRenderer_->new_gui_frame();
                        ImGui_ImplSDL3_NewFrame();
                        return !vulkanRenderer_->surface_rebuild_pending();
                    });
                    ImGui::NewFrame();
                    auto endFrame = make_scope_exit([] { ImGui::EndFrame(); });
                    if (auto started = renderer_->start_frame(surfaceStable); !started)
                        return started;
                    // Backend setup can wait on main. Sample presentation only once that
                    // handshake and renderer setup have completed, without moving either
                    // the fixed-update deadline or the frame-start render reservation.
                    auto prepared = frame_time_();
                    renderInterpolation_ = scheduler_.interpolation(prepared);
                    {
                        ImGuiPresentationScope presentation;
                        if (auto rendered = application_->render(); !rendered)
                            return rendered;
                    }
                    auto finishStart = frame_time_();
                    if (auto finished = renderer_->finish_frame(); !finished)
                        return finished;
                    auto guiStart = frame_time_();
                    ImGui::Render();
                    endFrame.release();
                    auto& io = ImGui::GetIO();
                    auto ticket = renderer_->frame_ticket();
                    ownerFrame_ = ticket;
                    auto sealed = frame_time_();
                    timings.render = (finishStart - renderStart).count();
                    timings.finish = (guiStart - finishStart).count();
                    timings.gui = (sealed - guiStart).count();
                    PresentedFrame frame{ticket,
                                         ImGui::GetDrawData(),
                                         std::exchange(timings, {}),
                                         std::exchange(frameStart, sealed),
                                         sealed,
                                         io.WantCaptureKeyboard,
                                         io.WantTextInput,
                                         io.WantCaptureMouse,
                                         application_->gpu_timing_enabled(),
                                         std::exchange(ownerInput_, {}),
                                         (prepared - renderStart).count()};
                    {
                        std::lock_guard lock(pipelineMutex_);
                        pendingFrame_.emplace(frame);
                    }
                    dispatcher_.wake();
                }
                if (signalHandler_->interrupted())
                    quitRequested_ = true;
                if (!quitRequested_ && standaloneUpdate_.poll())
                    quitRequested_ = true;
                if (!quitRequested_) {
                    auto throttleStart = frame_time_();
                    auto sleep = ownerFrame_ || renderSuspended
                                     ? scheduler_.update_sleep_time(throttleStart)
                                     : scheduler_.sleep_time(throttleStart);
                    if (sleep > std::chrono::duration<double>::zero()) {
                        // Publishing a frame or a native RPC must not wake this
                        // producer. Check durable owner work under its own lock.
                        std::unique_lock lock(eventMutex_);
                        ownerReady_.wait_until(lock, throttleStart + sleep, [&] {
                            return completedAfter_ || !ownerEvents_.empty() || nativeError_ ||
                                   renderSuspended_.load(std::memory_order_relaxed) !=
                                       renderSuspended;
                        });
                        lock.unlock();
                        timings.throttle += (frame_time_() - throttleStart).count();
                    }
                }
            }
            return {};
        }();
        if (auto acknowledged = acknowledge_frame_(); !acknowledged && result)
            result = std::unexpected(std::move(acknowledged.error()));
        return result;
    }
private:
    void record_audio_error_(StarException error) {
        std::lock_guard lock(audioErrorMutex_);
        if (!audioError_)
            audioError_.emplace(std::move(error));
        else if (auto logged = logger_->get().error_exception("Application: audio callback failed",
                                                              ExceptionDiagnostic(error));
                 !logged) {
            EmergencyLog::error("Application: audio callback failed: {}",
                                Star::output_exception(ExceptionDiagnostic(error), true));
            EmergencyLog::error("Application: audio failure logging failed: {}",
                                Star::output_exception(ExceptionDiagnostic(logged.error()), true));
        }
    }

    std::optional<StarException> take_audio_error_() {
        std::lock_guard lock(audioErrorMutex_);
        return std::exchange(audioError_, {});
    }

    void close_audio_output_device_() {
        if (sdlAudioOutputStream_) {
            SDL_SetAudioStreamGetCallback(sdlAudioOutputStream_.get(), nullptr, nullptr);
            sdlAudioOutputStream_.reset();
        }
    }

    void release_native_renderer_() {
        if (vulkanRenderer_) {
            ImguiContextScope scope(imguiContext_.get());
            vulkanRenderer_->shutdown_gui();
        }
        vulkanRenderer_.reset();
    }

    void release_resources_() {
        if (!sdlInitialized_) {
            application_.reset();
            return;
        }
        if (imguiContext_)
            ImGui::SetCurrentContext(imguiContext_.get());
        close_audio_output_device_();
        close_audio_input_device();
        mainThreadServices_.reset();
        platformServices_.reset();
        renderer_.reset();
        release_native_renderer_();
        if (std::exchange(imguiSdlInitialized_, false)) {
            uninstall_imgui_platform_callbacks_();
            ImGui_ImplSDL3_Shutdown();
        }
        imguiContext_.reset();
        savedImguiContext_.reset();
        sdlControllers_.clear();
        SDL_SetCursor(nullptr);
        cursorCache_.clear();
        sdlWindow_.reset();
        // Restore any SDL-installed dispositions while SDL is still initialized.
        signalHandler_.reset();
        SDL_Quit();
        sdlInitialized_ = false;
    }

    using CursorParameters = std::tuple<float, Vec2I, String>;

    struct CursorDescriptor {
        CursorParameters parameters;
        // Keep the asset's identity even after its pixels have been released.
        std::weak_ptr<Image const> image;

        template <class Pointer>
        bool has_image(Pointer const& other) const {
            return !image.owner_before(other) && !other.owner_before(image);
        }

        bool operator==(CursorDescriptor const& other) const {
            return has_image(other.image) && parameters == other.parameters;
        }
    };

    struct CursorDescriptorHash {
        std::size_t operator()(CursorDescriptor const& descriptor) const {
            return ValueHash<CursorParameters>{}(descriptor.parameters);
        }
    };

    struct WindowSnapshot {
        WindowMode mode;
        Vec2U size;
        Vec2U pixels;
        std::uint64_t serial;
    };

    struct Controller : public ApplicationController {
        Controller(SdlPlatform& parent) : parent(parent) {}

        bool has_clipboard() override {
            return parent.dispatcher_.invoke([&]() -> bool { return SDL_HasClipboardText(); });
        }

        std::optional<String> get_clipboard() override {
            return parent.dispatcher_.invoke([&]() -> std::optional<String> {
                std::unique_ptr<char, decltype(&SDL_free)> text{SDL_GetClipboardText(), &SDL_free};
                if (!text || *text == '\0')
                    return {};
                return std::optional<String>{std::in_place, std::string_view(text.get())};
            });
        }

        std::optional<std::string> get_clipboard_image_bytes() override {
            // Prefer original animation to a clipboard provider's static preview.
            return read_clipboard_media_({"image/gif", "image/webp", "image/png", "image/jpeg",
                                          "image/bmp", "image/x-bmp", "image/x-ms-bmp"});
        }

        std::optional<std::string> get_clipboard_audio_bytes() override {
            return read_clipboard_media_({"audio/wav", "audio/x-wav", "audio/wave",
                                          "audio/vnd.wave", "audio/ogg", "audio/x-ogg",
                                          "audio/x-vorbis+ogg", "application/ogg"});
        }

        std::optional<std::string> read_clipboard_media_(std::initializer_list<char const*> types) {
            return parent.dispatcher_.invoke([&]() -> std::optional<std::string> {
                if (!parent.focused_.load(std::memory_order_relaxed))
                    return {};
                for (auto mime : types) {
                    if (!SDL_HasClipboardData(mime))
                        continue;
                    std::size_t size = 0;
                    std::unique_ptr<void, decltype(&SDL_free)> data(SDL_GetClipboardData(mime,
                                                                                         &size),
                                                                    &SDL_free);
                    if (data && size && size <= 8uz * 1024 * 1024)
                        return std::string(static_cast<char const*>(data.get()), size);
                }
                return {};
            });
        }

        std::optional<std::string> get_clipboard_file_reference() override {
            return parent.dispatcher_.invoke([&]() -> std::optional<std::string> {
                if (!parent.focused_.load(std::memory_order_relaxed))
                    return {};
                for (std::string_view mime : {"text/uri-list", "x-special/gnome-copied-files"}) {
                    if (!SDL_HasClipboardData(mime.data()))
                        continue;
                    std::size_t size = 0;
                    std::unique_ptr<void, decltype(&SDL_free)>
                        data(SDL_GetClipboardData(mime.data(), &size), &SDL_free);
                    if (!data || !size || size > 16uz * 1024)
                        continue;
                    std::string_view text(static_cast<char const*>(data.get()), size);
                    if (text.ends_with('\0'))
                        text.remove_suffix(1);
                    if (text.find('\0') != std::string_view::npos)
                        continue;
                    if (mime == "x-special/gnome-copied-files") {
                        auto newline = text.find('\n');
                        if (newline == std::string_view::npos)
                            continue;
                        auto operation = text.substr(0, newline);
                        if (operation.ends_with('\r'))
                            operation.remove_suffix(1);
                        if (operation != "copy" && operation != "cut")
                            continue;
                        text.remove_prefix(newline + 1);
                    }
                    if (!text.empty())
                        return std::string(text);
                }
                return {};
            });
        }

        bool set_clipboard(String text) override {
            return parent.dispatcher_.invoke(
                [&]() -> bool { return SDL_SetClipboardText(text.utf8().c_str()); });
        }

        bool set_clipboard_data(StringMap<ByteArray> data) override {
            return parent.dispatcher_.invoke(
                [&]() -> bool { return parent.set_clipboard_data_(std::move(data)); });
        }

        [[nodiscard]] std::expected<bool, StarException>
        set_clipboard_image(Image const& image,
                            std::optional<std::reference_wrapper<ByteArray>> png,
                            std::optional<std::reference_wrapper<String const>> path) override {
            return parent.dispatcher_.invoke([&]() -> std::expected<bool, StarException> {
                return parent.set_clipboard_image_(image, png, path);
            });
        }

        [[nodiscard]] std::expected<bool, StarException>
        set_clipboard_file(String const& path) override {
            return parent.dispatcher_.invoke([&]() -> std::expected<bool, StarException> {
                return parent.set_clipboard_file_(path);
            });
        }

        bool is_focused() const override {
            return parent.focused_.load(std::memory_order_relaxed);
        }

        void set_target_update_rate(float targetUpdateRate) override {
            parent.scheduler_
                .set_update_rate(targetUpdateRate,
                                 std::chrono::time_point_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now() +
                                     std::chrono::nanoseconds(500)));
        }

        void set_target_render_rate(float rate) override {
            parent.scheduler_
                .set_render_rate(rate, std::chrono::time_point_cast<std::chrono::microseconds>(
                                           std::chrono::steady_clock::now() +
                                           std::chrono::nanoseconds(500)));
        }

        float render_interpolation() const override {
            return parent.renderInterpolation_;
        }

        std::uint64_t render_epoch() const override {
            return parent.scheduler_.epoch();
        }

        void set_application_title(String title) override {
            parent.dispatcher_.invoke([&]() {
                parent.windowTitle_ = std::move(title);
                if (parent.sdlWindow_)
                    SDL_SetWindowTitle(parent.sdlWindow_.get(), parent.windowTitle_.utf8().c_str());
            });
        }

        FullscreenModes fullscreen_modes() override {
            return parent.dispatcher_.invoke([&] {
                FullscreenModes result;
                auto display = SDL_GetDisplayForWindow(parent.sdlWindow_.get());
                if (!display)
                    return result;
                if (auto desktop = SDL_GetDesktopDisplayMode(display))
                    result.desktop = Vec2U(desktop->w, desktop->h);
                int count = 0;
                std::unique_ptr<SDL_DisplayMode*, decltype(&SDL_free)>
                    modes(SDL_GetFullscreenDisplayModes(display, &count), &SDL_free);
                if (!modes)
                    return result;
                for (int i = 0; i < count; ++i) {
                    auto const& mode = *modes.get()[i];
                    if (mode.w > 0 && mode.h > 0)
                        result.resolutions.emplace_back(mode.w, mode.h);
                }
                auto& sizes = result.resolutions;
                std::ranges::sort(sizes, {}, [](Vec2U size) {
                    return std::pair{std::uint64_t(size[0]) * size[1], size[0]};
                });
                sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
                return result;
            });
        }

        [[nodiscard]] std::expected<void, StarException>
        set_window_mode(WindowMode mode, Vec2U size, WindowTransition transition) override {
            bool rejected = false;
            auto settled =
                parent.dispatcher_.invoke([&]() -> std::expected<WindowSnapshot, StarException> {
                    auto previous = parent.window_snapshot_();
                    auto display = SDL_GetDisplayForWindow(parent.sdlWindow_.get());
                    Vec2U desktop{};
                    if (auto native = display ? SDL_GetDesktopDisplayMode(display) : nullptr)
                        desktop = Vec2U(native->w, native->h);
                    auto attempt = [&](WindowMode target, Vec2U requested) {
                        auto result = apply_mode(target, requested, display);
                        if (!result) {
                            auto logged =
                                parent.logger_->get().warn("Window mode {} {}x{} rejected on "
                                                           "display {} (desktop {}x{}): {}",
                                                           mode_name(target), requested[0],
                                                           requested[1], display, desktop[0],
                                                           desktop[1], result.error().what());
                            if (!logged)
                                EmergencyLog::error("Window mode failure: {}",
                                                    result.error().what());
                        }
                        return result;
                    };
                    auto result = attempt(mode, size);
                    if (result)
                        return result;
                    if (transition == WindowTransition::Startup) {
                        if (mode == WindowMode::Fullscreen) {
                            if (desktop != Vec2U{} && desktop != size)
                                result = attempt(WindowMode::Fullscreen, desktop);
                            if (!result)
                                result = attempt(WindowMode::Borderless, {});
                        }
                    } else {
                        rejected = true;
                        if (previous)
                            result = attempt(previous->mode, previous->size);
                    }
                    if (!result)
                        result = attempt(WindowMode::Normal, {800, 600});
                    if (result) {
                        if (auto logged =
                                parent.logger_->get().warn("Window recovered in {} mode at {}x{}",
                                                           mode_name(result->mode), result->size[0],
                                                           result->size[1]);
                            !logged)
                            return std::unexpected(std::move(logged.error()));
                    }
                    return result;
                });
            if (!settled)
                return std::unexpected(std::move(settled.error()));
            if (auto notified = parent.notify_window_changed_(*settled); !notified)
                return notified;
            if (rejected)
                return std::unexpected(WindowModeRejected("Display mode unavailable."));
            return {};
        }

        static std::string_view mode_name(WindowMode mode) {
            switch (mode) {
                case WindowMode::Fullscreen:
                    return "fullscreen";
                case WindowMode::Maximized:
                    return "maximized";
                case WindowMode::Borderless:
                    return "borderless";
                case WindowMode::Normal:
                    return "windowed";
            }
            std::unreachable();
        }

        std::expected<WindowSnapshot, StarException> apply_mode(WindowMode mode, Vec2U size,
                                                                SDL_DisplayID display) {
            auto window = parent.sdlWindow_.get();
            auto current = parent.window_snapshot_();
            if (current && current->mode == mode &&
                (mode == WindowMode::Maximized || current->size == size))
                return *current;

            SDL_DisplayMode closest{};
            SDL_Rect bounds{};
            if (mode == WindowMode::Fullscreen || mode == WindowMode::Normal) {
                if (!size[0] || !size[1] || !std::in_range<int>(size[0]) ||
                    !std::in_range<int>(size[1]))
                    return std::unexpected(ApplicationException("Invalid window dimensions"));
            }
            // Resolve the request before disturbing the working window.
            if (mode == WindowMode::Fullscreen &&
                (!display ||
                 !SDL_GetClosestFullscreenDisplayMode(display, static_cast<int>(size[0]),
                                                      static_cast<int>(size[1]), 0.f, true,
                                                      &closest)))
                return window_change_error("find a fullscreen display mode");
            auto flags = SDL_GetWindowFlags(window);
            if ((flags & SDL_WINDOW_FULLSCREEN) && mode != WindowMode::Fullscreen) {
                if (!SDL_SetWindowFullscreen(window, false))
                    return window_change_error("leave fullscreen");
                if (!SDL_SyncWindow(window))
                    return std::unexpected(ApplicationException("Timed out leaving fullscreen"));
                flags = SDL_GetWindowFlags(window);
            }
            if (!(flags & SDL_WINDOW_FULLSCREEN)) {
                if ((flags & SDL_WINDOW_MAXIMIZED) && mode != WindowMode::Maximized &&
                    !SDL_RestoreWindow(window))
                    return window_change_error("restore the window");
                if ((flags & SDL_WINDOW_BORDERLESS) && mode != WindowMode::Borderless &&
                    !SDL_SetWindowBordered(window, true))
                    return window_change_error("restore the window border");
            }

            switch (mode) {
                case WindowMode::Fullscreen:
                    if (!SDL_SetWindowFullscreenMode(window, &closest) ||
                        !SDL_SetWindowFullscreen(window, true))
                        return window_change_error("enter fullscreen");
                    break;
                case WindowMode::Normal:
                    if (!SDL_SetWindowSize(window, static_cast<int>(size[0]),
                                           static_cast<int>(size[1])))
                        return window_change_error("resize the window");
                    // Positioning is advisory on compositors such as Wayland.
                    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                                          SDL_WINDOWPOS_CENTERED_DISPLAY(display));
                    break;
                case WindowMode::Maximized:
                    if (!SDL_MaximizeWindow(window))
                        return window_change_error("maximize the window");
                    break;
                case WindowMode::Borderless:
                    // The old exclusive mode may have temporarily changed the display bounds.
                    if (!display || !SDL_GetDisplayBounds(display, &bounds))
                        return window_change_error("find the desktop bounds");
                    if (!SDL_SetWindowBordered(window, false))
                        return window_change_error("remove the window border");
#ifdef STAR_SYSTEM_WINDOWS
                    if (borderlessWorkaround) {
                        auto handle = static_cast<HWND>(
                            SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                   SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
                        auto setStyle = [&](int index, LONG_PTR style) {
                            SetLastError(ERROR_SUCCESS);
                            return SetWindowLongPtr(handle, index, style) != 0 ||
                                   GetLastError() == ERROR_SUCCESS;
                        };
                        if (!setStyle(GWL_STYLE, WS_OVERLAPPED) ||
                            !setStyle(GWL_EXSTYLE, WS_EX_APPWINDOW) ||
                            !SetWindowPos(handle, HWND_TOP, bounds.x, bounds.y, bounds.w, bounds.h,
                                          SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_SHOWWINDOW))
                            return std::unexpected(
                                ApplicationException::format("Couldn't apply the borderless "
                                                             "workaround: Win32 error {}",
                                                             GetLastError()));
                    }
#endif
                    // Wayland does not let clients position ordinary top-level windows.
                    if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland" &&
                        !SDL_SetWindowPosition(window, bounds.x, bounds.y))
                        return window_change_error("position the borderless window");
                    if (!SDL_SetWindowSize(window, bounds.w, bounds.h))
                        return window_change_error("resize the borderless window");
                    break;
            }
            // Tiling window managers can ignore centering or impose a different size.
            // SDL_SyncWindow then times out even though the window is usable.
            bool synced = SDL_SyncWindow(window);
            if (!synced && mode != WindowMode::Normal)
                return std::unexpected(ApplicationException("Timed out synchronizing the window"));
            auto actual = parent.window_snapshot_();
            if (!actual || actual->mode != mode ||
                (mode == WindowMode::Fullscreen && actual->size != Vec2U(closest.w, closest.h)))
                return std::unexpected(
                    ApplicationException("Window manager refused the display mode"));
            if (!synced) {
                if (auto logged =
                        parent.logger_->get()
                            .warn("Window sync timed out for {}x{}; using actual window size {}x{}",
                                  size[0], size[1], actual->size[0], actual->size[1]);
                    !logged)
                    return std::unexpected(std::move(logged.error()));
            }
            return *actual;
        }

        static std::unexpected<StarException> window_change_error(std::string_view operation) {
            return std::unexpected<StarException>(
                ApplicationException::format("Couldn't {}: {}", operation, SDL_GetError()));
        }

#ifdef STAR_SYSTEM_WINDOWS
        bool borderlessWorkaround = false;
        void set_borderless_workaround(bool enabled) override {
            borderlessWorkaround = enabled;
        }
#endif

        [[nodiscard]] std::expected<void, StarException> set_v_sync_enabled(bool vSync) override {
            return parent.dispatcher_.invoke([&]() -> std::expected<void, StarException> {
                return parent.vulkanRenderer_->set_v_sync_enabled(vSync);
            });
        }

        void set_max_frame_skip(unsigned maxFrameSkip) override {
            parent.maxFrameSkip_ = maxFrameSkip;
        }

        void set_cursor_visible(bool cursorVisible) override {
            if (requestedCursorVisible == cursorVisible)
                return;
            requestedCursorVisible = cursorVisible;
            cursorDescriptor.reset();
            {
                std::lock_guard lock(parent.eventMutex_);
                parent.nativeState_.cursorVisible = cursorVisible;
            }
            parent.dispatcher_.wake();
        }

        void set_cursor_position(Vec2I cursorPosition) override {
            {
                std::lock_guard lock(parent.eventMutex_);
                parent.nativeState_.cursorPosition = cursorPosition;
            }
            parent.dispatcher_.wake();
        }

        void set_cursor_hardware(bool hardware) override {
            if (requestedHardware == hardware)
                return;
            requestedHardware = hardware;
            cursorDescriptor.reset();
            {
                std::lock_guard lock(parent.eventMutex_);
                parent.nativeState_.cursorHardware = hardware;
            }
            parent.dispatcher_.wake();
        }

        [[nodiscard]] std::expected<bool, StarException>
        set_cursor_image(const String& id, const std::shared_ptr<Image const>& image, float scale,
                         const Vec2I& offset) override {
            if (cursorDescriptor && cursorDescriptor->has_image(image) &&
                cursorDescriptor->parameters == std::tie(scale, offset, id))
                return cursorResult;
            auto result = parent.dispatcher_.invoke([&]() {
                parent.apply_native_state_();
                return parent.set_cursor_image_(id, image, scale, offset);
            });
            if (result) {
                cursorDescriptor = CursorDescriptor{{scale, offset, id}, image};
                cursorResult = *result;
                requestedCursorVisible = *result;
            }
            return result;
        }

        void set_accepting_text_input(bool acceptingTextInput) override {
            if (requestedTextInput == acceptingTextInput)
                return;
            requestedTextInput = acceptingTextInput;
            {
                std::lock_guard lock(parent.eventMutex_);
                parent.nativeState_.acceptingTextInput = acceptingTextInput;
            }
            parent.dispatcher_.wake();
        }

        void set_text_area(std::optional<std::pair<RectI, int>> area) override {
            if (textAreaKnown && requestedTextArea == area)
                return;
            textAreaKnown = true;
            requestedTextArea = area;
            {
                std::lock_guard lock(parent.eventMutex_);
                parent.pendingTextInputArea_.emplace(std::move(area));
            }
            parent.dispatcher_.wake();
        }

        AudioFormat enable_audio() override {
            parent.audioEnabled_.store(true, std::memory_order_release);
            parent.dispatcher_.invoke([&] {
                if (parent.sdlAudioOutputStream_)
                    SDL_ResumeAudioDevice(
                        SDL_GetAudioStreamDevice(parent.sdlAudioOutputStream_.get()));
            });
            return AudioFormat{44100, 2};
        }

        void disable_audio() override {
            parent.audioEnabled_.store(false, std::memory_order_release);
            parent.dispatcher_.invoke([&] {
                if (parent.sdlAudioOutputStream_)
                    SDL_PauseAudioDevice(
                        SDL_GetAudioStreamDevice(parent.sdlAudioOutputStream_.get()));
            });
        }

        [[nodiscard]] std::expected<bool, StarException>
        open_audio_input_device(std::uint32_t deviceId, int freq, int channels,
                                AudioCallback callback) override {
            return parent.dispatcher_.invoke([&]() -> std::expected<bool, StarException> {
                return parent.open_audio_input_device(deviceId, freq, channels, callback);
            });
        };

        bool close_audio_input_device() override {
            return parent.dispatcher_.invoke(
                [&]() -> bool { return parent.close_audio_input_device(); });
        };

        float update_rate() const override {
            return parent.updateRate_;
        }

        float render_fps() const override {
            return parent.renderRate_;
        }

        float get_display_scale() const override {
            return parent.displayScale_.load(std::memory_order_relaxed);
        }

        std::shared_ptr<StatisticsService> statistics_service() const override {
            return parent.mainThreadServices_ ? parent.mainThreadServices_->statistics : nullptr;
        }

        std::shared_ptr<P2PNetworkingService> p2p_networking_service() const override {
            return parent.mainThreadServices_ ? parent.mainThreadServices_->p2p : nullptr;
        }

        std::shared_ptr<UserGeneratedContentService>
        user_generated_content_service() const override {
            return parent.mainThreadServices_ ? parent.mainThreadServices_->ugc : nullptr;
        }

        std::shared_ptr<DesktopService> desktop_service() const override {
            return parent.mainThreadServices_ ? parent.mainThreadServices_->desktop : nullptr;
        }

        bool open_release_page() override {
            return parent.dispatcher_.invoke([] {
                return SDL_OpenURL("https://github.com/ErodeesFleurs/Asterbound/releases/latest");
            });
        }

        StandaloneUpdateState standalone_update_state() const override {
            return parent.standaloneUpdate_.state();
        }

        void start_standalone_update(String const& targetVersion) override {
            parent.standaloneUpdate_.start(targetVersion);
        }

        void cancel_standalone_update() override {
            parent.standaloneUpdate_.cancel();
        }

        bool steam_is_flatpak() const override {
            return parent.steamIsFlatpak_;
        }

        void quit() override {
            parent.quitRequested_ = true;
        }

        std::optional<CursorDescriptor> cursorDescriptor;
        bool cursorResult = false;
        bool requestedHardware = true;
        std::optional<bool> requestedCursorVisible;
        bool requestedTextInput = false;
        bool textAreaKnown = false;
        std::optional<std::pair<RectI, int>> requestedTextArea;
        SdlPlatform& parent;
    };

    void poll_native_events_() {
        apply_native_state_();
        if (platformServices_)
            if (auto updated = platformServices_->update(); !updated)
                record_native_error_(std::move(updated.error()));
        auto windowId = SDL_GetWindowID(sdlWindow_.get());
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (!gamepadsAvailable_ && event.type >= SDL_EVENT_GAMEPAD_AXIS_MOTION &&
                event.type <= SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED)
                continue;
            bool buttonEvent = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                               event.type == SDL_EVENT_MOUSE_BUTTON_UP;
            if (!buttonEvent)
                queue_imgui_event_(event);
            std::optional<InputEvent> starEvent;
            if (event.type == SDL_EVENT_WINDOW_MAXIMIZED ||
                event.type == SDL_EVENT_WINDOW_RESTORED ||
                event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
                event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN ||
                event.type == SDL_EVENT_WINDOW_RESIZED ||
                event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
                event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) {
                // Event payloads may describe intermediate sizes from an earlier transition.
                if (event.window.windowID == windowId)
                    if (auto snapshot = window_snapshot_())
                        queue_owner_event_(OwnerEvent{.window = *snapshot});
            }
#ifndef STAR_SYSTEM_MACOS
            else if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
                displayScale_ = SDL_GetWindowDisplayScale(sdlWindow_.get());
            }
#endif
            else if (event.type == SDL_EVENT_KEY_DOWN && (!captureKeyboard_ || !captureText_)) {
                if (!event.key.repeat) {
                    auto key = key_from_sdl_key_code(event.key.key);
                    if (!key)
                        key = key_from_sdl_scancode(event.key.scancode);
                    if (key)
                        starEvent.emplace(
                            KeyDownEvent{*key, key_mods_from_sdl_key_mods(event.key.mod)});
                }
            } else if (event.type == SDL_EVENT_KEY_UP) {
                auto key = key_from_sdl_key_code(event.key.key);
                if (!key)
                    key = key_from_sdl_scancode(event.key.scancode);
                if (key)
                    starEvent.emplace(KeyUpEvent{*key});
            } else if (event.type == SDL_EVENT_TEXT_INPUT && !captureText_) {
                starEvent.emplace(TextInputEvent{String(std::string_view(event.text.text))});
            } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
                starEvent.emplace(
                    MouseMoveEvent{{event.motion.xrel, -event.motion.yrel},
                                   {event.motion.x,
                                    static_cast<float>(windowSize_[1]) - event.motion.y}});
            } else if (buttonEvent && event.button.windowID == windowId) {
                auto button = event.button.button;
                if (button < SDL_BUTTON_LEFT || button > SDL_BUTTON_X2)
                    continue;
                auto& heldBy = mouseButtonOwners_[button];
                bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                if (down) {
                    if (heldBy != MouseButtonOwner::None ||
                        !focused_.load(std::memory_order_relaxed))
                        continue;
                    heldBy = captureMouse_ ? MouseButtonOwner::Imgui : MouseButtonOwner::Game;
                }
                // The press chooses the recipient for the entire gesture.
                auto owner = down ? heldBy : std::exchange(heldBy, MouseButtonOwner::None);
                if (owner == MouseButtonOwner::Imgui) {
                    queue_imgui_event_(event);
                } else if (owner == MouseButtonOwner::Game) {
                    auto mapped = mouse_button_from_sdl_mouse_button(button);
                    Vec2F position{event.button.x,
                                   static_cast<float>(windowSize_[1]) - event.button.y};
                    if (down)
                        starEvent.emplace(MouseButtonDownEvent{mapped, position});
                    else
                        starEvent.emplace(MouseButtonUpEvent{mapped, position});
                }
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL && !captureMouse_) {
                starEvent.emplace(
                    MouseWheelEvent{event.wheel.y < 0 ? MouseWheel::Down : MouseWheel::Up,
                                    {event.wheel.mouse_x,
                                     static_cast<float>(windowSize_[1]) - event.wheel.mouse_y}});
            } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                starEvent.emplace(
                    ControllerAxisEvent{static_cast<ControllerId>(event.gaxis.which),
                                        controller_axis_from_sdl_controller_axis(event.gaxis.axis),
                                        static_cast<float>(event.gaxis.value) / 32768.0f});
            } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                starEvent.emplace(
                    ControllerButtonDownEvent{static_cast<ControllerId>(event.gbutton.which),
                                              controller_button_from_sdl_controller_button(
                                                  event.gbutton.button)});
            } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
                starEvent.emplace(
                    ControllerButtonUpEvent{static_cast<ControllerId>(event.gbutton.which),
                                            controller_button_from_sdl_controller_button(
                                                event.gbutton.button)});
            } else if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
                auto insertion =
                    sdlControllers_
                        .insert_or_assign(event.gdevice.which,
                                          std::unique_ptr<
                                              SDL_Gamepad,
                                              decltype(&SDL_CloseGamepad)>(SDL_OpenGamepad(
                                                                               event.gdevice.which),
                                                                           SDL_CloseGamepad));
                if (SDL_Gamepad* controller = insertion.first->second.get())
                    if (auto result = logger_->get().info("Controller device '{}' added",
                                                          SDL_GetGamepadName(controller));
                        !result)
                        record_native_error_(std::move(result.error()));
            } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                auto find = sdlControllers_.find(event.gdevice.which);
                if (find != sdlControllers_.end()) {
                    if (SDL_Gamepad* controller = find->second.get())
                        if (auto result = logger_->get().info("Controller device '{}' removed",
                                                              SDL_GetGamepadName(controller));
                            !result)
                            record_native_error_(std::move(result.error()));
                    sdlControllers_.erase(event.gdevice.which);
                }
            } else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED &&
                       event.window.windowID == windowId) {
                focused_.store(true, std::memory_order_relaxed);
            } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST &&
                       event.window.windowID == windowId) {
                focused_.store(false, std::memory_order_relaxed);
                mouseButtonOwners_.fill(MouseButtonOwner::None);
                queue_owner_event_(OwnerEvent{.focusLost = true});
            } else if (event.type == SDL_EVENT_QUIT) {
                queue_owner_event_(OwnerEvent{.quit = true});
                starEvent.reset();
            }

            if (starEvent)
                queue_owner_event_(OwnerEvent{.input = std::move(starEvent)});
        }
        auto flags = SDL_GetWindowFlags(sdlWindow_.get());
        bool suspended = (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) ||
                         windowSize_[0] == 0 || windowSize_[1] == 0;
        if (renderSuspended_.load(std::memory_order_relaxed) != suspended) {
            {
                std::lock_guard lock(eventMutex_);
                renderSuspended_.store(suspended, std::memory_order_relaxed);
            }
            ownerReady_.notify_one();
        }

        if (cursorVisible_ || (platformServices_ && platformServices_->overlay_active()))
            SDL_ShowCursor();
        else
            SDL_HideCursor();
        if (auto cleaned = cleanup(); !cleaned)
            record_native_error_(std::move(cleaned.error()));
        bool textInputAreaChanged;
        {
            std::lock_guard lock(eventMutex_);
            textInputAreaChanged = pendingTextInputArea_.has_value();
            if (textInputAreaChanged) {
                textInputArea_ = *pendingTextInputArea_;
                pendingTextInputArea_.reset();
            }
        }
        // Pair the latest request with the final height from the event batch.
        apply_text_input_area_(textInputAreaChanged);
    }

    struct OwnerEvent {
        std::optional<InputEvent> input = std::nullopt;
        std::optional<WindowSnapshot> window = std::nullopt;
        bool focusLost = false;
        bool quit = false;
    };

    struct ImguiEvent {
        SDL_Event event;
        std::string text;
    };

    void queue_imgui_event_(SDL_Event const& event) {
        // Only events consumed by the SDL ImGui backend cross its deferred phase.
        // Text is the only pointer payload in this set and must outlive SDL_PollEvent.
        switch (event.type) {
            case SDL_EVENT_MOUSE_MOTION:
            case SDL_EVENT_MOUSE_WHEEL:
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            case SDL_EVENT_GAMEPAD_ADDED:
            case SDL_EVENT_GAMEPAD_REMOVED:
                imguiEvents_.emplace_back(ImguiEvent{event, {}});
                break;
            case SDL_EVENT_TEXT_INPUT:
                imguiEvents_.emplace_back(
                    ImguiEvent{event, event.text.text ? event.text.text : ""});
                break;
            default:
                break;
        }
    }

    void process_imgui_events_() {
        for (auto& queued : imguiEvents_) {
            if (queued.event.type == SDL_EVENT_TEXT_INPUT) {
                queued.event.text.text = queued.text.c_str();
            } else if (queued.event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                       queued.event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                // The backend button event carries no position into ImGui. After
                // refocus the first click can arrive without any preceding motion.
                auto const& button = queued.event.button;
                auto& io = ImGui::GetIO();
                io.AddMouseSourceEvent(button.which == SDL_TOUCH_MOUSEID
                                           ? ImGuiMouseSource_TouchScreen
                                           : ImGuiMouseSource_Mouse);
                io.AddMousePosEvent(button.x, button.y);
            }
            if (ImGui_ImplSDL3_ProcessEvent(&queued.event) &&
                queued.event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                cancel_imgui_mouse_(queued.event.window.windowID);
        }
        imguiEvents_.clear();
    }

    void cancel_imgui_mouse_(SDL_WindowID windowId) {
        // The SDL backend keeps its own button mask for native mouse capture.
        // Reset the mask without letting ImGui see the resulting releases.
        SDL_Event release{};
        release.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
        release.button.windowID = windowId;
        for (std::uint8_t button = SDL_BUTTON_LEFT; button <= SDL_BUTTON_X2; ++button) {
            release.button.button = button;
            ImGui_ImplSDL3_ProcessEvent(&release);
        }
        auto& imgui = *ImGui::GetCurrentContext();
        for (auto it = imgui.InputEventsQueue.begin(); it != imgui.InputEventsQueue.end();) {
            if (it->Type == ImGuiInputEventType_MouseButton)
                it = imgui.InputEventsQueue.erase(it);
            else
                ++it;
        }
        // Also cancel a gesture if the window regained focus before NewFrame.
        if (imgui.ActiveIdSource == ImGuiInputSource_Mouse)
            ImGui::ClearActiveID();
        imgui.MovingWindow = nullptr;
        if (imgui.DragDropActive)
            ImGui::ClearDragDrop();
        imgui.IO.ClearInputMouse();
    }

    WindowMode native_window_mode_() const {
        auto flags = SDL_GetWindowFlags(sdlWindow_.get());
        if (flags & SDL_WINDOW_FULLSCREEN)
            return WindowMode::Fullscreen;
        if (flags & SDL_WINDOW_MAXIMIZED)
            return WindowMode::Maximized;
        if (flags & SDL_WINDOW_BORDERLESS)
            return WindowMode::Borderless;
        return WindowMode::Normal;
    }

    std::optional<WindowSnapshot> window_snapshot_() {
        auto window = sdlWindow_.get();
        int width, height;
        if (!SDL_GetWindowSizeInPixels(window, &width, &height))
            return {};
        windowSize_ = Vec2U(width, height);
        if (width <= 0 || height <= 0)
            return {};
        auto mode = native_window_mode_();
        if (mode == WindowMode::Fullscreen) {
            auto exclusive = SDL_GetWindowFullscreenMode(window);
            if (!exclusive)
                return {};
            width = exclusive->w;
            height = exclusive->h;
        } else if (!SDL_GetWindowSize(window, &width, &height)) {
            return {};
        }
        if (width <= 0 || height <= 0)
            return {};
        return WindowSnapshot{mode, Vec2U(width, height), windowSize_, ++windowSerial_};
    }

    [[nodiscard]] std::expected<void, StarException> notify_window_changed_(WindowSnapshot state) {
        // An input callback may have synchronously changed modes ahead of older queued events.
        if (state.serial <= publishedWindowSerial_)
            return {};
        publishedWindowSerial_ = state.serial;
        if (renderer_->screen_size() != state.pixels)
            if (auto resized = renderer_->set_screen_size(state.pixels); !resized)
                return resized;
        return application_->window_changed(state.mode, state.size);
    }

    void queue_owner_event_(OwnerEvent event) {
        std::lock_guard lock(eventMutex_);
        if (traceFrames_ && event.input && !queuedInput_)
            queuedInput_ = frame_time_();
        ownerEvents_.emplace_back(std::move(event));
        if (ownerEvents_.size() == 1)
            ownerReady_.notify_one();
    }

    void record_native_error_(StarException error) {
        std::lock_guard lock(eventMutex_);
        if (!nativeError_)
            nativeError_.emplace(std::move(error));
        ownerReady_.notify_one();
    }

    [[nodiscard]] std::expected<void, StarException> process_owner_events_() {
        std::optional<std::size_t> completedAfter;
        {
            std::lock_guard lock(eventMutex_);
            if (nativeError_)
                return std::unexpected(std::move(*std::exchange(nativeError_, {})));
            ownerEvents_.swap(ownerEventScratch_);
            if (queuedInput_) {
                if (!ownerInput_)
                    ownerInput_ = queuedInput_;
                queuedInput_.reset();
            }
            completedAfter = completedAfter_;
        }
        // Leave the completion available to the shutdown drain if an earlier
        // input callback fails. Never hold the queue lock across callbacks.
        for (std::size_t i = 0;; ++i) {
            if (completedAfter == i)
                if (auto acknowledged = acknowledge_frame_(); !acknowledged)
                    return acknowledged;
            if (i == ownerEventScratch_.size())
                break;
            auto const& event = ownerEventScratch_[i];
            if (event.window)
                if (auto changed = notify_window_changed_(*event.window); !changed)
                    return changed;
            if (event.focusLost)
                if (auto lost = application_->window_focus_lost(); !lost)
                    return lost;
            if (event.input)
                if (auto processed = application_->process_input(*event.input); !processed)
                    return processed;
            if (event.quit)
                quitRequested_ = true;
        }
        ownerEventScratch_.clear();
        return {};
    }

    struct NativeState {
        std::optional<bool> cursorVisible;
        std::optional<bool> cursorHardware;
        std::optional<Vec2I> cursorPosition;
        std::optional<bool> acceptingTextInput;
    };

    void apply_native_state_() {
        NativeState state;
        {
            std::lock_guard lock(eventMutex_);
            std::swap(state, nativeState_);
        }
        if (state.cursorVisible)
            cursorVisible_ = *state.cursorVisible;
        if (state.cursorHardware)
            cursorHardware_ = *state.cursorHardware;
        if (state.cursorPosition) {
            auto position = Vec2F(*state.cursorPosition);
            SDL_WarpMouseInWindow(sdlWindow_.get(), position.x(), position.y());
        }
        if (state.acceptingTextInput && *state.acceptingTextInput != acceptingTextInput_) {
            acceptingTextInput_ = *state.acceptingTextInput;
            if (acceptingTextInput_)
                SDL_StartTextInput(sdlWindow_.get());
            else
                SDL_StopTextInput(sdlWindow_.get());
        }
    }

    struct NativeTextInputArea {
        Vec2I position;
        Vec2I size;
        int cursor;

        bool operator==(NativeTextInputArea const&) const = default;
    };

    void apply_text_input_area_(bool areaChanged) {
        auto height = windowSize_.y();
        if (!areaChanged && (!textInputArea_ || textInputAreaHeight_ == height))
            return;
        textInputAreaHeight_ = height;

        if (!textInputArea_) {
            if (appliedTextInputArea_) {
                SDL_SetTextInputArea(sdlWindow_.get(), nullptr, 0);
                appliedTextInputArea_.reset();
            }
            return;
        }

        auto const& [r, cursor] = *textInputArea_;
        NativeTextInputArea nativeArea{{r.x_min(), static_cast<int>(height) - r.y_max()},
                                       r.size(),
                                       cursor};
        if (appliedTextInputArea_ == nativeArea)
            return;

        SDL_Rect rect{.x = nativeArea.position.x(),
                      .y = nativeArea.position.y(),
                      .w = nativeArea.size.x(),
                      .h = nativeArea.size.y()};
        SDL_SetTextInputArea(sdlWindow_.get(), &rect, cursor);
        appliedTextInputArea_ = nativeArea;
    }

    [[nodiscard]] std::expected<void, StarException>
    get_audio_data_(std::span<std::int16_t> samples) {
        if (audioEnabled_.load(std::memory_order_acquire))
            return application_->get_audio_data(samples, samples.size() / 2);
        std::ranges::fill(samples, 0);
        return {};
    }

    inline static constexpr unsigned MAX_CURSOR_SIZE = 128;

    static std::expected<Image, StarException> rasterize_cursor_(Image const& image, Vec2U size,
                                                                 float scale) {
        if (scale == std::floor(scale)) {
            List<ImageOperation> operations;
            if (scale != 1)
                operations =
                    {FlipImageOperation{FlipImageOperation::Mode::FlipY},
                     // Preserve the padding and crop that align the legacy integer sampler.
                     BorderImageOperation{1, Vec4B(), Vec4B(), false, false},
                     ScaleImageOperation{ScaleImageOperation::Mode::Nearest, Vec2F::filled(scale)},
                     CropImageOperation{
                         RectI::with_size(Vec2I::filled(static_cast<int>(std::ceil(scale / 2))),
                                          Vec2I(size))}};
            else
                operations = {FlipImageOperation{FlipImageOperation::Mode::FlipY}};

            auto processed = process_image_operations(operations, image);
            if (processed) {
                // Transparent pixels with nonzero RGB can invert the display on Windows.
                processed->for_each_pixel([](unsigned, unsigned, Vec4B& pixel) {
                    if (!pixel[3])
                        pixel = Vec4B();
                });
            }
            return processed;
        }

        auto const channels = image.bytes_per_pixel();
        if (channels != 3 && channels != 4)
            return std::unexpected(ApplicationException("Unsupported cursor image format"));
        auto const format = image.pixel_format();
        auto result =
            Image::for_overwrite(size, format == PixelFormat::BGR24 || format == PixelFormat::BGRA32
                                           ? PixelFormat::BGRA32
                                           : PixelFormat::RGBA32);
        // Sample the original texels at destination pixel centers, without the
        // integer padding/crop that can sample outside an odd-sized fractional cursor.
        auto sourceIndex = [](unsigned index, unsigned sourceExtent, unsigned destExtent) {
            return static_cast<unsigned>((2 * std::uint64_t(index) + 1) * sourceExtent /
                                         (2ULL * destExtent));
        };
        std::array<unsigned, MAX_CURSOR_SIZE> columns;
        for (unsigned x = 0; x < size[0]; ++x)
            columns[x] = sourceIndex(x, image.width(), size[0]);
        for (unsigned y = 0; y < size[1]; ++y) {
            auto sy = image.height() - 1 -
                      sourceIndex(y, image.height(), size[1]);  // SDL starts at the top.
            for (unsigned x = 0; x < size[0]; ++x) {
                auto pixel = channels == 4 ? image.get32(columns[x], sy)
                                           : Vec4B(image.get24(columns[x], sy), 255);
                result.set32(x, y, pixel[3] ? pixel : Vec4B());
            }
        }
        return result;
    }

    [[nodiscard]] std::expected<bool, StarException>
    set_cursor_image_(const String& id, const std::shared_ptr<Image const>& image, float scale,
                      const Vec2I& offset) {
        Vec2U imageSize;
        if (cursorHardware_ && scale > 0 && !image->empty() && offset.min() >= 0 &&
            static_cast<unsigned>(offset[0]) < image->width() &&
            static_cast<unsigned>(offset[1]) < image->height()) {
            if (auto size = scaled_image_size(image->size(), Vec2F::filled(scale)); size)
                imageSize = *size;
        }
        if (!imageSize.min() || imageSize.max() > MAX_CURSOR_SIZE) {
            if (auto defaultCursor = SDL_GetDefaultCursor()) {
                if (SDL_GetCursor() != defaultCursor && !SDL_SetCursor(defaultCursor))
                    return std::unexpected(
                        ApplicationException::format("Could not restore default cursor: {}",
                                                     SDL_GetError()));
            }
            return cursorVisible_ = false;
        }

        auto entryResult = cursorCache_.get(
            currentCursor_ = {{scale, offset, id}, image},
            [&](auto const&) -> std::expected<std::shared_ptr<CursorEntry>, StarException> {
                auto entry = std::make_shared<CursorEntry>();
                auto processed = rasterize_cursor_(*image, imageSize, scale);
                if (!processed)
                    return std::unexpected(std::move(processed.error()));
                entry->image = std::make_shared<Image>(std::move(*processed));

                auto size = entry->image->size();
                if (size != imageSize)
                    return std::unexpected(
                        ApplicationException("Unexpected rasterized cursor dimensions"));
                auto surfaceSize = Vec2I(size);
                SDL_PixelFormat pixelFormat;
                switch (entry->image->pixel_format()) {
                    case PixelFormat::
                        RGB24:  // I know this conversion looks wrong, but it's correct. I'm confused too.
                        pixelFormat = SDL_PIXELFORMAT_XBGR8888;
                        break;
                    case PixelFormat::RGBA32:
                        pixelFormat = SDL_PIXELFORMAT_ABGR8888;
                        break;
                    case PixelFormat::BGR24:
                        pixelFormat = SDL_PIXELFORMAT_XRGB8888;
                        break;
                    case PixelFormat::BGRA32:
                        pixelFormat = SDL_PIXELFORMAT_ARGB8888;
                        break;
                    default:
                        pixelFormat = SDL_PIXELFORMAT_UNKNOWN;
                }

                entry->sdlSurface.reset(
                    SDL_CreateSurfaceFrom(surfaceSize.x(), surfaceSize.y(), pixelFormat,
                                          const_cast<std::uint8_t*>(entry->image->span().data()),
                                          static_cast<int>(entry->image->bytes_per_pixel()) *
                                              surfaceSize.x()));
                if (!entry->sdlSurface)
                    return std::unexpected(
                        ApplicationException::format("Could not create cursor surface: {}",
                                                     SDL_GetError()));
                auto hotspot = [&](unsigned axis) {
                    // Rounding the final source pixel at a downscale can reach the far edge.
                    return std::min(static_cast<int>(
                                        std::round(static_cast<double>(offset[axis]) * scale)),
                                    static_cast<int>(size[axis]) - 1);
                };
                entry->sdlCursor.reset(
                    SDL_CreateColorCursor(entry->sdlSurface.get(), hotspot(0), hotspot(1)));
                if (!entry->sdlCursor)
                    return std::unexpected(
                        ApplicationException::format("Could not create color cursor: {}",
                                                     SDL_GetError()));

                return entry;
            });

        if (!entryResult)
            return std::unexpected(std::move(entryResult.error()));
        auto& entry = entryResult->get();
        if (!SDL_SetCursor(entry->sdlCursor.get()))
            return std::unexpected(
                ApplicationException::format("Could not activate color cursor: {}",
                                             SDL_GetError()));
        return cursorVisible_ = true;
    }

    bool set_clipboard_data_(StringMap<ByteArray> data) {
        auto heldData = std::make_unique<StringMap<ByteArray>>(std::move(data));
        std::vector<const char*> types;
        for (auto&& entry : *heldData)
            types.push_back(entry.first.utf8().c_str());
        auto request = [](void* userdata, const char* mimeType, std::size_t* size) -> const void* {
            if (auto entry = static_cast<StringMap<ByteArray>*>(userdata)->find_ref(
                    String(std::string_view(mimeType)))) {
                *size = entry->get().size();
                return entry->get().span().data();
            }
            *size = 0;
            return NULL;
        };
        auto cleanup = [](void* userdata) { delete static_cast<StringMap<ByteArray>*>(userdata); };
        if (SDL_SetClipboardData(request, cleanup, heldData.get(), types.data(), types.size())) {
            heldData.release();
            return true;
        }
        return false;
    }

    [[nodiscard]] std::expected<bool, StarException>
    set_clipboard_image_(Image const& image, std::optional<std::reference_wrapper<ByteArray>> png,
                         std::optional<std::reference_wrapper<String const>> path) {
#ifdef STAR_SYSTEM_WINDOWS  // wow, SDL3's implementation is so bad!!
        return during_clipboard(sdlWindow_.get(), [&]() -> std::expected<void, StarException> {
            if (path) {
                auto result = copy_file_to_clipboard(path->get());
                if (!result)
                    return std::unexpected(std::move(result.error()));
            }
            if (png)
                copy_png_to_clipboard(png->get().span());
            auto converted = image.convert(PixelFormat::RGBA32);
            copy_dib_to_clipboard(converted.span(), converted.width(), converted.height());
            return {};
        });
#else
        ((void)(image));
        ((void)(path));
        if (png) {
            StringMap<ByteArray> clipboardData = {{"image/png", std::move(png->get())}};
            return set_clipboard_data_(std::move(clipboardData));
        }
        return false;
#endif
    }

    [[nodiscard]] std::expected<bool, StarException> set_clipboard_file_(String const& path) {
#ifdef STAR_SYSTEM_WINDOWS
        return during_clipboard(sdlWindow_.get(), [&]() -> std::expected<void, StarException> {
            auto result = copy_file_to_clipboard(path);
            if (!result)
                return std::unexpected(std::move(result.error()));
            return {};
        });
#else
        ((void)(path));
        return false;
#endif
    }

    std::optional<SignalHandler> signalHandler_;
    StandaloneUpdate standaloneUpdate_;

    FixedScheduler scheduler_;
    float renderInterpolation_ = 1.0f;
    TickRateMonitor updateTicker_ = TickRateMonitor(1.0f);
    float updateRate_ = 0.0f;
    TickRateMonitor renderTicker_ = TickRateMonitor(1.0f);
    float renderRate_ = 0.0f;

    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> sdlWindow_{nullptr,
                                                                         SDL_DestroyWindow};
    std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)>
        imguiContext_{nullptr, ImGui::DestroyContext};
    bool imguiSdlInitialized_ = false;
    bool sdlInitialized_ = false;
    bool gamepadsAvailable_ = false;
    bool audioAvailable_ = false;
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>
        sdlAudioOutputStream_{nullptr, SDL_DestroyAudioStream};
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>
        sdlAudioInputStream_{nullptr, SDL_DestroyAudioStream};
    AudioCallback audioInputCallback_;
    std::vector<std::uint8_t> audioInputData_;
    std::vector<std::int16_t> audioOutputData_;
    std::mutex audioErrorMutex_;
    std::optional<StarException> audioError_;
    std::optional<std::pair<RectI, int>> textInputArea_;
    std::optional<NativeTextInputArea> appliedTextInputArea_;
    unsigned textInputAreaHeight_ = 0;

    StableHashMap<SDL_JoystickID, std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>>
        sdlControllers_;

    struct CursorEntry {
        std::shared_ptr<Image const> image = nullptr;
        std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> sdlSurface;
        std::unique_ptr<SDL_Cursor, decltype(&SDL_DestroyCursor)> sdlCursor;

        CursorEntry()
            : image(nullptr),
              sdlSurface(nullptr, SDL_DestroySurface),
              sdlCursor(nullptr, SDL_DestroyCursor) {};
    };

    // Native cursor-cache expiry jitter belongs to this platform, not gameplay.
    RandomService cursorRandom_{0};
    HashTtlCache<CursorDescriptor, std::shared_ptr<CursorEntry>, CursorDescriptorHash> cursorCache_;
    CursorDescriptor currentCursor_;

    Vec2U windowSize_ = {800, 600};
    std::uint64_t windowSerial_ = 0;           // native thread
    std::uint64_t publishedWindowSerial_ = 0;  // application owner

    String windowTitle_ = "Asterbound";
    unsigned maxFrameSkip_ = 5;
    bool cursorVisible_ = true;
    bool cursorHardware_ = true;
    bool acceptingTextInput_ = false;
    std::atomic<bool> audioEnabled_ = false;
    bool quitRequested_ = false;
    bool applicationStarted_ = false;
    bool failureReported_ = false;
    std::atomic<float> displayScale_ = 1.0f;

    std::shared_ptr<ThreadedRenderer> renderer_;
    std::shared_ptr<VulkanRenderer> vulkanRenderer_;
    std::optional<ImguiContextScope> savedImguiContext_;
    std::optional<std::reference_wrapper<Logger>> logger_;
    MainThreadDispatcher dispatcher_;
    std::atomic<bool> ownerDone_ = false;
    bool pollingEnabled_ = false;
    bool steamIsFlatpak_ = false;
    std::atomic<bool> focused_ = false;
    std::atomic<bool> renderSuspended_ = false;
    // Main-owned capture policy of the last successfully presented ImGui frame.
    bool captureKeyboard_ = false;
    bool captureText_ = false;
    bool captureMouse_ = false;
    enum class MouseButtonOwner : std::uint8_t { None, Game, Imgui };
    std::array<MouseButtonOwner, SDL_BUTTON_X2 + 1> mouseButtonOwners_{};
    std::mutex pipelineMutex_;
    std::optional<PresentedFrame> pendingFrame_;
    std::optional<ThreadedRenderer::FrameTicket> ownerFrame_;
    std::mutex eventMutex_;
    std::condition_variable ownerReady_;
    Application::FrameTimings completedTimings_;
    float completedRenderRate_ = 0.0f;
    std::optional<std::size_t> completedAfter_;
    bool framePresented_ = false;
    std::optional<StarException> pipelineError_;
    std::vector<OwnerEvent> ownerEvents_;
    std::vector<OwnerEvent> ownerEventScratch_;
    std::vector<ImguiEvent> imguiEvents_;
    std::optional<StarException> nativeError_;
    NativeState nativeState_;
    std::optional<std::optional<std::pair<RectI, int>>> pendingTextInputArea_;
    std::optional<MainThreadServices> mainThreadServices_;
    ImguiPlatformCallbacks originalImguiCallbacks_;
    ImGuiContext* imguiCallbackContext_ = nullptr;
    SdlPlatform* nextImguiPlatform_ = nullptr;
    inline static std::mutex gImguiPlatformMutex;
    inline static SdlPlatform* gImguiPlatforms = nullptr;
    std::unique_ptr<Application> application_;
    std::unique_ptr<PcPlatformServices> platformServices_;
};

int run_main_application(std::unique_ptr<Application> application, StringList cmdLineArgs) {
    auto reportError = [](StarException const& error, bool diagnosticReported) {
        auto diagnostic = Star::exception_summary(error);
        EmergencyLog::error("{}", diagnosticReported ? diagnostic : Star::exception_report(error));
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Error", diagnostic.c_str(), nullptr);
        return 1;
    };
    bool diagnosticReported = false;
    auto result = [&]() -> std::expected<void, StarException> {
        SdlPlatform platform(std::move(application));
        auto result = platform.run(std::move(cmdLineArgs));
        diagnosticReported = platform.failure_reported();
        return result;
    }();
    if (!result)
        return reportError(result.error(), diagnosticReported);
    return 0;
}

}  // namespace Star
