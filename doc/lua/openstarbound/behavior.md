# behavior

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

The `behavior` table is available to NPC and monster scripts. It builds a behavior tree and returns the state userdata that drives it.

---

#### `BehaviorState` behavior.behavior(`Json` config, `JsonObject` parameters, `LuaTable` context, [`Blackboard` blackboard])

Builds a behavior tree and returns its state as `BehaviorState` userdata.

`config` is either the `String` name of a behavior tree or an inline behavior tree configuration object. `parameters` are merged into the tree's `parameters` object: for a named tree they override the registered config, and for an inline object they override its own `parameters` defaults. `context` is the Lua environment behavior scripts run in, usually `_ENV`. `blackboard` is an optional `Blackboard` userdata shared with the tree.

Unknown tree names, malformed configuration, or a blackboard of the wrong userdata type raise an error. The returned state must be driven each update with `state:run(dt)` and reset with `state:clear()`; see [`root.behavior`](../root.md) for the equivalent single-call form.
