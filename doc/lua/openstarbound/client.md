# Client

[Lua API](../README.md#openstarbound-compatible-extensions) · [Player input](player.md#scripted-input)

`client` is available to the main UniverseClient script contexts, client UI contexts that receive MainInterface's client services, and the generic scripts of each locally owned player (including secondary characters). The character API is not available in server scripts, scripted worker threads, or background subworlds. The UI-only [`client.storage`](scriptpane.md#client-metadata-service) service is separate.

Characters added this way use one client connection and one current world. Only the controlled character receives physical input. Secondary characters can run their own generic player scripts; no AI, UI, keybind, or command is added by this API. The connection's login identity, permissions, and server-side session are not replaced when control changes.

A living, loaded secondary follows the controlled character into each world
the connection enters. A dead secondary remains loaded but out of the world
until ordinary respawn rules allow it to return, for example on the player's
ship or in a world that allows in-world respawn. Permanently dead characters
do not respawn.

Secondary characters can fight and place materials or liquids through their
own scripted controls. Automatic item-drop pickup and collecting liquid with
the beam remain available only to the controlled character: the protocol
returns those items to the connection without naming a recipient. Independent
server item grants likewise go to the controlled character. A character change
or removal can remain pending while outstanding item replies are delivered.

Warp requests queued on an individual player do not carry across a handoff or
world exit; a secondary cannot initiate a separate warp for itself.

## `client.characters()`

Returns an array of summaries for local saved characters and characters loaded in this client session; it does not instantiate unloaded characters. Each row is a value snapshot, not a player handle or the player's save data. Editing it cannot change the player or its save.

| Field | Type | Meaning |
| --- | --- | --- |
| `uuid` | String | Local character UUID, used to identify the character across world changes. |
| `name`, `species` | String | Live identity for a loaded character, otherwise summary data from its save. |
| `loaded` | Bool | The character has joined this connection's session. A dead character may still be loaded. |
| `inWorld` | Bool | The character has an entity in the current world. |
| `controlled` | Bool | This is the character selected to receive physical input. |
| `temporary` | Bool | This is a session-only character created without a local save. |
| `entityId` | EntityId or absent | Current world entity ID, present only while `inWorld` is true. It can change on a world transition or respawn. |
| `dead` | Bool or absent | Death state of the loaded player. Omitted when only save data is available. |

Find the row with `controlled == true` to identify the controlled character; use `entityId` only when present. In a generic player script, `player.id()` still refers to that script's own player.

## Character operations

Every operation returns a [`RpcPromise<Json>`](utility.md#pairrpcpromisejsonrpcpromisekeeperjson-sbmakepromise). A valid request is queued and applied at the end of the client simulation tick, after the calling script has returned. Receiving a promise does not mean the operation succeeded; poll it in later updates and call `result()` only once `succeeded()` is true. Operation errors fail the promise and are available via `error()`. A `uuid` argument must be a 32-digit hex string; malformed UUIDs raise a Lua error immediately.

| Function | Effect |
| --- | --- |
| `client.addCharacter(uuid)` | Load a local save and join it to the world as a secondary character. Fails for a character already loaded or permanently dead. |
| `client.createCharacter({identity = identity, properties = properties})` | Create a fresh temporary Player with a new UUID and join it to the world as a secondary character. The required `identity` is a standard [humanoid identity object](player.md#json-playerhumanoididentity), such as the value returned by `player.humanoidIdentity()`. The optional `properties` object seeds [player properties](../player.md#json-playergetpropertystring-name-json-default) before the player's generic scripts initialize. Inventory, quests, currencies, and other progress are not copied. |
| `client.controlCharacter(uuid)` | Give physical input to a loaded, living character in the current world; the previous one remains loaded. Selecting the current character again succeeds without changing control. |
| `client.removeCharacter(uuid)` | Remove a loaded secondary character. Saved characters are written back without deleting their saves; temporary characters are discarded. Fails for an unloaded or controlled character. |
| `client.replaceCharacter(uuid)` | Remove the controlled character and load the specified local save in its place. Saves the outgoing character only if it is not temporary. Selecting the current character again succeeds without replacing it. Fails for a permanently dead target or a secondary character that's already loaded; use `controlCharacter` for the latter. |

On success, the result is a value snapshot with `uuid`, `loaded`, `inWorld`, `controlled`, `temporary`, `dead`, and `entityId` if in the world. It does not include `name` or `species`. A successful removal returns `loaded = false`, `inWorld = false`, and `controlled = false`, with the removed player's death state in `dead`.

Temporary characters are ordinary live players: they can take control, follow world changes, and respawn under the same rules as other characters. Their own state is never written to character saves, backups, ship storage, or the character selection list. Taking control of a temporary character does not give it a ship or alter the connection's saved login identity. A temporary character disappears on disconnect even if it was the controlled character; the next session still starts from a saved character.

`createCharacter` also accepts an optional `scriptContexts` object mapping context names to Lua asset paths. When supplied, this is the character's complete generic script set, replacing the configured defaults; an empty object runs none. When omitted, normal player generic scripts run. This lets temporary actors run their own behavior without also starting every installed player's automation mod. The selection is per instance and does not modify `player.config`, saved characters, or deployment/status scripts.

Operations do not carry forward into a different world. A warp, respawn, world change, disconnect, or script retirement before dispatch can fail or cancel a queued request. A handoff or removal can retire its caller after dispatch, for example a player-scoped UI replacing its own player. In that case the retired script's promise observation may be cancelled even though the operation took effect. Cancellation does not roll back an applied change. Use a longer-lived main UniverseClient script to observe the result, or call `client.characters()` again from the new context to see the current state.
