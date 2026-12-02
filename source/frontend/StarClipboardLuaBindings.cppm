module;

import std;
import star.format;

namespace Star {
class LuaCallbacks;
class ApplicationController;
class Input;
class RootBase;
class Logger;
}  // namespace Star

export module star.clipboard_lua_bindings;

export namespace Star::lua_bindings {
[[nodiscard]] std::expected<LuaCallbacks, StarException>
make_clipboard_callbacks(Input& input, RootBase& root, Logger& logger,
                         std::shared_ptr<ApplicationController> appController, bool alwaysAllow);
}
