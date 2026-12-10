# Statistics

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

The `statistics` table is available to statistics event scripts and achievement scripts. Stat values are stored as a named value plus a type string, persisted with the player's statistics, and checked against achievement definitions after each change.

---

#### `void` statistics.setStat(`String` name, `String` type, `Json` value)

Sets the named statistic to `value` and records `type` as its classification. `type` is stored verbatim; the definition that reads the stat owns its meaning (for example `"increment"` or `"set"`). Achievements registered for this stat are queued for checking. The change is persisted with the player's statistics.

---

#### `Json` statistics.stat(`String` name, `Json` default)

Returns the stored value for `name`, or `default` when the stat does not exist. Does not create the stat.

---

#### `Maybe<String>` statistics.statType(`String` name)

Returns the classification string stored with the stat, or `nil` when the stat does not exist.

---

#### `bool` statistics.achievementUnlocked(`String` name)

Returns whether the named achievement has already been unlocked.

---

#### `bool` statistics.checkAchievement(`String` name)

Runs the achievement's scripts and returns whether the achievement is unlocked. An unknown achievement name raises an error. If the same achievement is already being checked in the current call chain, returns `false` instead of recursing.

---

#### `void` statistics.unlockAchievement(`String` name)

Unlocks the named achievement and queues the platform unlock when platform services are ready. Unlocking an already unlocked achievement does nothing.
