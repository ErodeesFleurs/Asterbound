# Hooks

[Lua API](../README.md#openstarbound-compatible-extensions) · [Modding guide](../../modding.md)

Asterbound provides additional script contexts and Lua hooks compatible with the OpenStarbound extensions.

---

## Player

Some additional callbacks are added to generic player script contexts.

---

#### `void` postUpdate()

Invoked on update, after everything else on the player updates.

---

#### `void` refreshHumanoidParameters()

Invoked on humanoid parameters being refreshed.

---

## UniverseServer

UniverseServer script contexts can be created by adding them to `universe_server.config` under `scriptContexts`, functionally similar to generic player scripts.

---

#### `void` acceptConnection(`ConnectionId` clientId)

Invoked when a client connects to the server.

---

#### `void` doDisconnection(`ConnectionId` clientId)

Invoked when a client disconnects from the server.

---

#### `Maybe<JsonObject>` chatMessage(`ConnectionId` clientId, `String` message, `String` sendMode, `JsonObject` data)

Called for incoming player chat before server routing. Define `chatMessage` in
a server script context at load or `init` time. Contexts run in ascending,
case-sensitive context-name order. Each sees the previous context's edits.

Return `nil` to observe without changing anything, or return an object with
any of these fields:

- `message`: replacement text. A leading `/` stays literal.
- `sendMode`: `"Broadcast"`, `"Local"` or `"Party"`. Party chat without a
  team uses the normal local fallback.
- `data`: replacement metadata object, not a merge. Return the edited `data`
  object to keep other keys. Older peers may not transmit metadata.
- `discard`: `true` stops the chain and prevents chat delivery, without
  validating any replacement fields.

Otherwise, an invalid edit is ignored as a whole. A Lua exception disables the failing
context until reload; other contexts continue with the last valid message.
The sender cannot be changed. `/` commands (including `/w`), command results
and server-generated messages bypass this hook. `//` escapes one leading slash
before the first hook. The hook does not change local speech bubbles.

```lua
function chatMessage(clientId, message, sendMode, data)
  if sendMode == "Party" then
    data.teamMessage = true
    return {data = data}
  end
end
```

---

#### `Json` overrideWarp(`Json` warpAction, `ConnectionId` clientId, `bool` deploy)

Invoked when a client warps anywhere.
If a value is returned, the warp is overridden:
    `worldId` specifies which world the client is overridden to warp to. If unspecified, defaults to the client's current world.
    `spawnTarget` specifies a spawn target.

---

## UniverseClient

UniverseClient script contexts can be created by adding them to `client.config` under `universeScriptContexts`, functionally similar to generic player scripts.

---

#### `void` clientCustomWorldLoaded(`String` name, `String` worldId)

Invoked when one of this client's custom worlds is loaded, if the server is new enough to notify this client.

---

#### `void` shipWorldLoaded(`String` worldId)

Invoked when this client's ship world is loaded, if the server is new enough to notify this client.

---

#### `void` serverWorldLoaded(`String` worldId)

Invoked when any world is loaded on the server, if the server is configured to notify this client.

---

#### `void` subWorldRejected(`ClientSubWorldId` subWorldId)

Invoked when a requested subworld is rejected.

---

## WorldServer

WorldServer script contexts can be created by adding them to `worldserver.config` under `scriptContexts`, functionally similar to generic player scripts.

---

#### `void` addClient(`ConnectionId` clientId, `bool` isLocal)

Invoked when a client or subworld enters the world.
Subworlds have the `ConnectionId` of their client + 16383.

---

#### `Maybe<bool>` allowPlayerSync(`ConnectionId` clientId, `EntityId` entityId, `unsigned` storeBytes, `unsigned` stateBytes)

Asterbound server only. Called for each remote player creation after validating
the world connection's entity ID range and before loading, replacing or publishing
the player. This includes world changes and additional characters. Local players
do not trigger it. `clientId` uses the same world route as `addClient`.

`storeBytes` and `stateBytes` are the actual uncompressed lengths of the two
incoming `EntityCreate` fields. They exclude framing and are **not** the size
of the client's `.player` file. Return `false` to reject this creation only;
`true` or `nil` allows the next context to check it. A rejected replacement
leaves the existing entity intact. To also disconnect, queue a server-local
universe message and handle it on the universe thread, verifying the session.
For later checks use [`world.playerSyncSize`](world.md#player-sync-size).

---

#### `void` removeClient(`ConnectionId` clientId)

Invoked when a client or subworld leaves the world.

---

## WorldClient

WorldClient script contexts can be created by adding them to `client.config` under `worldScriptContexts`, `mainWorldScriptContexts`, and `subWorldScriptContexts`.
They are functionally similar to generic player scripts.

---

#### `void` preUninit()

Invoked when the world is unloading, prior to entities being removed.
