---@meta

---@alias ChatSendMode "Broadcast"|"Local"|"Party"

---@class ServerChatEdit
---@field message? string Replacement text, never interpreted as a command.
---@field sendMode? ChatSendMode
---@field data? JsonObject Replaces the entire metadata object.
---@field discard? boolean Stop processing and delivery.

--- UniverseServer script context hook. Commands and server messages bypass it.
--- Each context receives the previous edit in ascending context-name order.
---@param clientId ConnectionId
---@param message string
---@param sendMode ChatSendMode
---@param data JsonObject
---@return ServerChatEdit? edit Nil leaves this message unchanged.
function chatMessage(clientId, message, sendMode, data) end

--- universe API
---@class universe
universe = {}

--- Returns the UUID for the given client connection, or `nil` if the client is unknown. ---
---@param clientId ConnectionId
---@return String?
function universe.uuidForClient(clientId) end

--- Returns a list of all currently connected client IDs. ---
---@return ConnectionId[]
function universe.clientIds() end

--- Returns the number of connected clients. ---
---@return unsigned
function universe.numberOfClients() end

--- Returns whether the specified client ID is currently connected. ---
---@param clientId ConnectionId
---@return boolean
function universe.isConnectedClient(clientId) end

--- Returns the nickname associated with the client. ---
---@param clientId ConnectionId
---@return string
function universe.clientNick(clientId) end

--- Returns the client ID for the supplied nickname if that player is connected. ---
---@param nick string
---@return ConnectionId?
function universe.findNick(nick) end

--- Sends a server broadcast message to every connected client. ---
---@param message string
function universe.adminBroadcast(message) end

--- Sends a direct whisper to the specified client. ---
---@param clientId ConnectionId
---@param message string
function universe.adminWhisper(clientId, message) end

--- Returns `true` if the client is flagged as a server administrator. ---
---@param clientId ConnectionId
---@return boolean
function universe.isAdmin(clientId) end

--- Returns whether the client currently has PVP enabled. ---
---@param clientId ConnectionId
---@return boolean
function universe.isPvp(clientId) end

--- Sets or clears the PVP flag for the client. When `enabled` is omitted the flag defaults to `true`. ---
---@param clientId ConnectionId
---@param enabled boolean
function universe.setPvp(clientId, enabled) end

--- Returns `true` if the world identified by the string world ID is currently loaded on the server. ---
---@param worldId string
---@return boolean
function universe.isWorldActive(worldId) end

--- Returns a list of world IDs for every active world. ---
---@return string[]
function universe.activeWorlds() end

--- Queues a remote message to the specified world. `messageName` is dispatched to scripts running in that world and any additional arguments are forwarded as JSON values. ---
---@param worldId string
---@param messageName string
---@param ... Json
---@return RpcPromise<Json>
function universe.sendWorldMessage(worldId, messageName, ...) end

--- Sends a raw network packet to the specified client. See `world.sendPacket` for details on constructing packet payloads. ---
---@param clientId ConnectionId
---@param packetType string
---@param packetData Json
---@return boolean
function universe.sendPacket(clientId, packetType, packetData) end

--- Returns the world ID for the world that the client currently occupies. ---
---@param clientId ConnectionId
---@return string
function universe.clientWorld(clientId) end

--- Disconnects the client, optionally providing a disconnect reason. ---
---@param clientId ConnectionId
---@param reason string
function universe.disconnectClient(clientId, reason) end

--- Bans a client by connection ID. The `banIp` and `banUuid` parameters control which identifiers are recorded; `timeout` (in seconds) performs a temporary ban when provided.
---@param clientId ConnectionId
---@param reason string
---@param banIp boolean
---@param banUuid boolean
---@param timeout number
function universe.banClient(clientId, reason, banIp, banUuid, timeout) end

--- Server universes use 0. Clients and client workers require a connection.
---@return ConnectionId
function universe.connectionId() end

--- Sends a message to the given connection's universe. ---
---@param connection ConnectionId
---@param messageName string
---@param ... Json
---@return RpcPromise<Json>
function universe.sendUniverseMessage(connection, messageName, ...) end

--- Sends a message to the main UniverseClient on the client or UniverseServer on the server. ---
---@param messageName string
---@param ... Json
---@return RpcPromise<Json>
function universe.sendOwnUniverseMessage(messageName, ...) end

--- Sends a message to the server universe from any script. ---
---@param messageName string
---@param ... Json
---@return RpcPromise<Json>
function universe.sendServerUniverseMessage(messageName, ...) end

--- Server-only: returns the account name for the client, or "<anonymous>". ---
---@param clientId ConnectionId
---@return string
function universe.clientAccount(clientId) end

--- Server-only: returns configured accounts as `{name = {admin = bool}}`. ---
---@return Json
function universe.getServerAccounts() end

--- Server-only: adds or replaces a server account. ---
---@param account string
---@param password string
---@param admin? boolean
function universe.setServerAccount(account, password, admin) end

--- Server-only: removes a server account. ---
---@param account string
function universe.removeServerAccount(account) end

--- Server-only: warps a client to a world. ---
---@param clientId ConnectionId
---@param action string
---@param deploy? boolean
function universe.warpClient(clientId, action, deploy) end

--- Server-only: negotiated OpenStarbound extension version for this client.
---@param clientId ConnectionId
---@return unsigned
function universe.clientOpenProtocolVersion(clientId) end

--- Client and client workers: negotiated OpenStarbound extension version (0 for vanilla). Requires a connection.
---@return unsigned
function universe.serverOpenProtocolVersion() end

--- Client and client workers: synchronized universe time in seconds. Requires a connection.
---@return number
function universe.time() end

--- Client and client workers: connected server UUID in hex. Requires a connection.
---@return string
function universe.serverUuid() end

--- Client and client workers: login character UUID in hex, unchanged by character switches. Requires a connection.
---@return string
function universe.originalPlayerUuid() end

--- Client and client workers: shipworld and custom-world identity, currently the login UUID. Requires a connection.
---@return string
function universe.clientUuid() end

--- Client and client workers: {current, maximum} player counts. Requires a connection.
---@return Vec2U
function universe.playerCount() end

--- Server-only: creates a custom world from a template. ---
---@param name string
---@param template Json
function universe.createCustomWorld(name, template) end

--- Server-only: creates a custom world from a world config. ---
---@param name string
---@param config Json
function universe.createCustomWorldFromConfig(name, config) end

--- Client-only: creates a custom world from a template. ---
---@param name string
---@param template Json
function universe.createClientCustomWorld(name, template) end

--- Client-only: creates a custom world from a world config. ---
---@param name string
---@param config Json
function universe.createClientCustomWorldFromConfig(name, config) end

--- Returns whether the subworld is loaded. ---
---@param worldId string
---@return boolean
function universe.subWorldActive(worldId) end

--- Loads the subworld. ---
---@param worldId string
function universe.loadSubWorld(worldId) end

--- Unloads the subworld. ---
---@param worldId string
function universe.unloadSubWorld(worldId) end

--- Sends a message to a subworld. ---
---@param worldId string
---@param messageName string
---@param ... Json
---@return RpcPromise<Json>
function universe.sendSubWorldMessage(worldId, messageName, ...) end

--- Sends a message to the main world. ---
---@param messageName string
---@param ... Json
---@return RpcPromise<Json>
function universe.sendMainWorldMessage(messageName, ...) end

--- Calls a function in a named script context. ---
---@param contextName string
---@param functionName string
---@param ... LuaValue
---@return LuaValue
function universe.callScriptContext(contextName, functionName, ...) end

--- Calls a function in the main world script context. ---
---@param contextName string
---@param functionName string
---@param ... LuaValue
---@return LuaValue
function universe.callMainWorldScriptContext(contextName, functionName, ...) end
