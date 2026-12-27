-- Run after duplicate removal. Never pick between divergent registrations.
if not AsterCompat.sources.Halloween then return end
local bomb = "/projectiles/pumpbomb/pumpkinfrag.projectile"
local copy = "/projectiles/pumpkingfrag/pumpkinfrag.projectile"
if assets.exists(bomb) and assets.exists(copy) then return end
local path = assets.exists(bomb) and bomb or copy
if not AsterCompat.provider(path, "Halloween") then return end

-- The original fragment mirrors vanilla shrapnel. Keep the preset local to
-- this projectile rather than defining a global physics key for other mods.
local physics = assets.json("/projectiles/physics.config")
if physics.pumpkinfrag ~= nil or not physics.shrapnel then return end
local patch = "/scripts/asterbound/compat/halloween-fragment.patch"
assets.add(patch, { {
  { op = "test", path = "/projectileName", value = "pumpkinfrag" },
  { op = "test", path = "/physics", value = "pumpkinfrag" },
  { op = "replace", path = "/physics", value = "shrapnel" },
} })
assert(assets.patch(path, patch))
