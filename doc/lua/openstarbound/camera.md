# Camera

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

The `camera` table provides functions to interact with the world camera in client-side scripts.

Camera queries and coordinate conversions describe the displayed camera,
including presentation interpolation, zoom and pixel snapping. During rendering
they match the current display sample; input between presentations uses the last
actually displayed transform. For a player-following Canvas, query
`world.entityPosition(player.id())` inside the UI `render()` callback, add the
local offset, then call `camera.worldToScreen()`. The player and camera already
share a display sample. Do not interpolate it again using `os.clock()` (CPU
time), or write display positions back into movement controllers.

---

#### `Double` camera.renderTime()

Returns the sampled simulation time in seconds since the gameplay session
started. It follows time scaling, holds while paused and uses the same
interpolation fraction as the world. All draws in one frame see one value.
Returns 0 outside gameplay rendering. This is not a profiling clock.

---

#### `Double` camera.renderDelta()

Returns real seconds between the starts of successive gameplay draw frames,
including while paused. Returns 0 on the first frame and outside gameplay
rendering. This is not the time since a particular pane last rendered.
Prefer `renderTime()` for animations that should pause with the world.

---

#### `Float` camera.renderInterpolation()

During gameplay rendering, returns the world's display fraction from the
previous tick (0) to the current tick (1). Returns 1 outside that scope or
with world interpolation disabled. Use this for your own cached endpoints,
not positions already sampled by the engine.

---

#### `Vec2F` camera.position()

Returns the center world position of the camera.

---

#### `Float` camera.pixelRatio()

Returns the current pixel ratio (zoom level) of the camera.

---

#### `void` camera.setPixelRatio(`Float` pixelRatio, [`Bool` smooth])

Sets the pixel ratio (zoom level) of the camera. If smooth is `true`, the camera will smoothly transition to the new zoom level.
Changing zoom during a draw does not change the camera read by other callbacks
in that frame.

---

#### `Vec2U` camera.screenSize()

Returns the screen size in pixels as a Vec2U.

---

#### `RectF` camera.worldScreenRect()

Returns the world rectangle visible on screen.

---

#### `RectI` camera.worldTileRect()

Returns the tile rectangle visible on screen.

---

#### `Vec2F` camera.tileMinScreen()

Returns the minimum tile size on screen.

---

#### `Vec2F` camera.screenToWorld(`Vec2F` screenPosition)

Converts a screen position to a world position.

---

#### `Vec2F` camera.worldToScreen(`Vec2F` worldPosition)

Converts a world position to a screen position.