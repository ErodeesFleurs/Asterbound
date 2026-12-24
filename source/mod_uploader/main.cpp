#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

import std;
import star.format;
import star.output_proxy;
import star.mod_uploader;
import star.string;
import star.logging;
import star.random;
import star.native_runtime;

using namespace Star;

int main(int argc, char** argv) {
    auto reportError = [](StarException const& error) {
        auto diagnostic =
            Star::format("{}", Star::output_exception(ExceptionDiagnostic(error), true));
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Steam Mod Uploader",
                                 String(diagnostic).utf8().c_str(), nullptr);
        (void)Star::print("{}\n", diagnostic);
        return 1;
    };
    auto runtime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
    if (!runtime)
        return reportError(runtime.error());
    bool offline = false;
    std::string_view directory;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "--offline")
            offline = true;
        else if (directory.empty() && !arg.starts_with('-'))
            directory = arg;
        else
            return reportError(StarException("Usage: mod_uploader [--offline] [mod-directory]"));
    }
    Logger logger;
    auto random = RandomService::create();
    if (!random)
        return reportError(random.error());
    auto result = run_mod_uploader(logger, **random, offline, directory);
    return result ? *result : reportError(result.error());
}
