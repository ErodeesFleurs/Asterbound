# Versioning

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

Versioning scripts are run by `versioning.config` migrations to bring stored JSON up to the current version. They receive a reduced environment: `root`, `sb`, `celestial`, and `versioning`. Normal world, player, and entity tables are not installed.

---

#### `Json` versioning.loadVersionedJson(`String` storagePath)

Loads the versioned JSON file at `storagePath` relative to the root storage directory, applies registered versioning migrations and the item catalog, and returns the migrated content. The resolved path must stay inside the storage directory; escaping it raises an error. A missing or unreadable file is logged at debug level and returns `nil`; other read, decode, or migration errors raise.

---

The `celestial` table in a versioning script exposes only the following function in addition to the shared tables.

---

#### `Json` celestial.parameters(`Json` coordinate)

Returns the disk-store parameters for the given celestial coordinate. The coordinate uses the same JSON shape as `CelestialCoordinate`. Missing parameters for the coordinate raise an error.
