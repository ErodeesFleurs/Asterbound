struct lua_State;

int install_imgui_bindings(lua_State* lState);

// Application-owner render scope, not a simulation tick or another worker script.
void set_imgui_presentation_active(bool active);
