---@meta

--- Owner-thread character API for main UniverseClient scripts, client UI, and
--- local player generic scripts. Storage is available only in client UI scripts.
---@class client
client = {}

---@class ClientCharacterState
---@field uuid string Local character UUID in 32-digit hexadecimal form.
---@field loaded boolean Joined to the client session, even if dead and out of world.
---@field inWorld boolean Has an entity in the current world.
---@field controlled boolean Selected for physical input.
---@field temporary boolean Session-only character without a local save.
---@field entityId? EntityId Current world entity ID, not a persistent identifier.
---@field dead boolean

---@class ClientCharacterSummary
---@field uuid string Local character UUID in 32-digit hexadecimal form.
---@field name string
---@field species string
---@field loaded boolean Joined to the client session, even if dead and out of world.
---@field inWorld boolean Has an entity in the current world.
---@field controlled boolean Selected for physical input.
---@field temporary boolean Session-only character without a local save.
---@field entityId? EntityId Current world entity ID, not a persistent identifier.
---@field dead? boolean Only known for loaded characters.

--- Returns value summaries of local saved and loaded characters, not player handles.
---@return ClientCharacterSummary[]
function client.characters() end

--- Queue a local save to join the current world as a secondary character.
---@param uuid string
---@return RpcPromise<ClientCharacterState>
function client.addCharacter(uuid) end

--- Queue a fresh temporary player in the current world. Only appearance is copied.
---@param options {identity: Json, properties?: table<string, Json>, scriptContexts?: table<string, string>} Identity is required; scriptContexts replaces the complete generic script set.
---@return RpcPromise<ClientCharacterState>
function client.createCharacter(options) end

--- Queue a handoff to a loaded, living character; keep the outgoing character loaded.
---@param uuid string
---@return RpcPromise<ClientCharacterState>
function client.controlCharacter(uuid) end

--- Queue unloading a secondary character. Only saved characters are written back.
---@param uuid string
---@return RpcPromise<ClientCharacterState>
function client.removeCharacter(uuid) end

--- Queue replacement of the controlled character with a local save, not a loaded secondary.
---@param uuid string
---@return RpcPromise<ClientCharacterState>
function client.replaceCharacter(uuid) end

---@class ClientMetadata
---@field get fun(fallback?:Json):Json
---@field set fun(value:Json)

--- Client UI only. Metadata is distinct from instance storage.
---@param namespace string
---@return ClientMetadata
function client.storage(namespace) end
