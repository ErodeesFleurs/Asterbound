module;

struct lua_State;

namespace Star {
int install_imgui_bindings(lua_State* state);
}

export module star.imgui_bindings;

export namespace Star {
using ::Star::install_imgui_bindings;
}
