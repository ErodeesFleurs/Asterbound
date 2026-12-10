---@meta

--- Voice chat API, available to client scripts and client UI panes.
---@class voice
voice = {}

--- Returns available audio input device names.
---@return string[]
function voice.devices() end

--- Returns the current voice settings object.
---@return JsonObject
function voice.getSettings() end

--- Applies a partial settings object; omitted keys keep their current values.
---@param settings JsonObject
function voice.mergeSettings(settings) end

---@param speakerId integer
---@param muted boolean
function voice.setSpeakerMuted(speakerId, muted) end

---@param speakerId integer
---@return boolean
function voice.speakerMuted(speakerId) end

---@param speakerId integer
---@param volume number
function voice.setSpeakerVolume(speakerId, volume) end

---@param speakerId integer
---@return number
function voice.speakerVolume(speakerId) end

---@param speakerId integer
---@return Vec2F
function voice.speakerPosition(speakerId) end

--- Returns a speaker object, or the local speaker when `speakerId` is omitted.
---@param speakerId? integer
---@return JsonObject
function voice.speaker(speakerId) end

--- Returns speaker objects ordered by last play time, then id; `onlyPlaying` defaults to true.
---@param onlyPlaying? boolean
---@return JsonObject[]
function voice.speakers(onlyPlaying) end
