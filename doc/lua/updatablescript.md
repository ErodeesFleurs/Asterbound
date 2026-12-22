# script

[Lua API](README.md#base-api) · [Modding guide](../modding.md)

Most entity script contexts include the *script* table, which provides bindings for getting and setting the script's update rate. Update deltas are specified in numbers of frames, so a script with an update delta of 1 would run every frame, or a script with an update delta of 60 would run once per second. An update delta of 0 means that the script's periodic update will never be called, but it can still perform actions through script calls, messaging, or event hooks.

---

#### `void` script.setUpdateDelta(`unsigned` dt)

Sets the script's update delta.

---

#### `void` script.setUpdatePhase(`unsigned` phase)

Asterbound skips `phase % delta` periodic checks before the next `update`.
Call this after `script.setUpdateDelta` to spread work over a period. For example,
vanilla NPCs use `script.setUpdatePhase(entity.id() % 10)` during initialization.
Their first update can run on any of the first ten ticks; subsequent updates
are still ten ticks apart. Neither the `dt` argument nor `script.updateDt()`
is shortened. Delta 0 stays disabled and delta 1 still runs every tick.
Messages and promise completions do not wait for the periodic update.

---

#### `float` script.updateDt()

Returns the duration in seconds between periodic updates to the script.

---

#### `void` script.onCompletion(`RpcPromise<Json>` promise, `function` callback)

Asterbound calls `callback(completedPromise)` once on success, failure or cancellation.
Native code polls registered promises on the owning component's updates, before the
periodic `update` check, even with delta 0. This is not a cross-thread notification:
nothing runs while the host stops updating the component. Registration never calls
Lua inline, and registrations made by a completion callback wait until a later update.
Unloading or reinitializing the script discards outstanding callbacks.

To suspend a Lua coroutine without polling from your script:

```lua
local function await(request)
  local thread = coroutine.running()
  script.onCompletion(request, function(completed)
    local ok, err = coroutine.resume(thread, completed)
    if not ok then error(err) end
  end)
  return coroutine.yield()
end

function query(targetId)
  local thread = coroutine.create(function()
    local reply = await(world.sendEntityMessage(targetId, "getState"))
    if reply:succeeded() then
      self.state = reply:result()
    else
      self.failure = reply:error()
    end
  end)
  local ok, err = coroutine.resume(thread)
  if not ok then error(err) end
end
```
