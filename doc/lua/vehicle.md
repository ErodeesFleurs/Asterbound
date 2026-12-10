# vehicle

[Lua API](README.md#base-api) · [Modding guide](../modding.md)

The vehicle table contains bindings specific to vehicles which are available in addition to their common tables.

---

#### `bool` vehicle.controlHeld(`String` loungeName, `String` controlName)

Returns `true` if the specified control is currently being held by an occupant of the specified lounge position and `false` otherwise.

A remote seat heartbeat supplies that connection's complete held controls. A control can be held before the first script query; releasing it on one connection does not release it on another.

---

#### `Vec2F` vehicle.aimPosition(`String` loungeName)

Returns the world aim position for the specified lounge position.

---

#### `bool` vehicle.shiftingHeld(`String` loungeName)

Returns whether an occupant of the specified lounge position is holding walk/shift. If that lounge's `Walk` control is held by its master or by any slave connection, returns `true`; otherwise returns the first occupying player's shift state. Unknown lounge names raise an error.

---

#### `EntityId` vehicle.entityLoungingIn(`String` loungeName)

Returns the entity id of the entity currently occupying the specified lounge position, or `nil` if the lounge position is unoccupied.

---

#### `void` vehicle.setLoungeEnabled(`String` loungeName, `bool` enabled)

Enables or disables the specified lounge position.

---

#### `void` vehicle.setLoungeOrientation(`String` loungeName, `String` orientation)

Sets the lounge orientation for the specified lounge position. Valid orientations are "sit", "stand" or "lay".

---

#### `void` vehicle.setLoungeEmote(`String` loungeName, [`String` emote])

Sets the emote to be performed by entities occupying the specified lounge position, or clears it if no emote is specified.

---

#### `void` vehicle.setLoungeDance(`String` loungeName, [`String` dance])

Sets the dance to be performed by entities occupying the specified lounge position, or clears it if no dance is specified.

---

#### `void` vehicle.setLoungeStatusEffects(`String` loungeName, `JsonArray` statusEffects)

Sets the list of status effects to be applied to entities occupying the specified lounge position. To clear the effects, set an empty list.

---

#### `void` vehicle.setLoungeDirectives(`String` loungeName, [`String` directives])

Sets the image-processing directives stored on the specified lounge position, or clears them when `directives` is omitted or `nil`. Unknown lounge names raise an error.

---

#### `void` vehicle.setAnimationParameter(`String` key, `Json` value)

Sets a parameter for the vehicle's scripted animator. Animation configuration scripts can read it with `animationConfig.animationParameter(key)`.

---

#### `void` vehicle.setPersistent(`bool` persistent)

Sets whether the vehicle is persistent, i.e. whether it will be stored when the world is unloaded and reloaded.

---

#### `void` vehicle.setInteractive(`bool` interactive)

Sets whether the vehicle is currently interactive.

---

#### `void` vehicle.setDamageTeam(`DamageTeam` team)

Sets the vehicle's current damage team type and number.

---

#### `void` vehicle.setMovingCollisionEnabled(`String` collisionName, `bool` enabled)

Enables or disables the specified collision region.

---

#### `void` vehicle.setForceRegionEnabled(`String` regionName, `bool` enabled)

Enables or disables the specified force region.

---

#### `void` vehicle.setDamageSourceEnabled(`String` damageSourceName, `bool` enabled)

Enables or disables the specified damage source.

---

#### `void` vehicle.destroy()

Destroys the vehicle.
