struct lua_State;

int installImguiBindings(lua_State* lState);

// Application-owner render scope, not a simulation tick or another worker script.
void setImguiPresentationActive(bool active);