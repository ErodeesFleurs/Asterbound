---@meta

--- versioning API, available only to versioned-JSON migration scripts.
---@class versioning
versioning = {}

--- Loads and migrates the versioned JSON file at a storage-relative path.
--- Returns `nil` when the file is missing or unreadable; other errors raise.
---@param storagePath string
---@return Json
function versioning.loadVersionedJson(storagePath) end
