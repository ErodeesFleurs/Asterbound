# Game bindings

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

The `gameBinds` table is available only to the key-bindings interface script. It is installed next to `input` and exposes the persisted interface action bindings rather than individual key state.

---

#### `Json` gameBinds.get()

Returns the configured `bindings` object from the active configuration.

---

#### `Json` gameBinds.defaults()

Returns the default `bindings` object from the default configuration.

---

#### `void` gameBinds.set(`Json` bindings)

Validates the complete bindings object and writes it to configuration, then refreshes key bindings. Every action name must be a known interface action and every entry must be an array of valid input descriptors. Legacy numeric key codes are accepted only when they exactly match the descriptor's key. An unknown action, malformed descriptor, or invalid numeric code raises an error and leaves the stored configuration unchanged.
