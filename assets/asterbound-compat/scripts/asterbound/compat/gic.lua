-- Official Galaxy in Conflict Workshop 2754886445, metadata v4.3.2a.
-- Fingerprints cover complete original provider bytes after CRLF-to-LF
-- normalization only. Preserve every unrelated byte and original line ending.
local function repair(path, size, expected, before, after, requiredAsset)
  local source = assets.origin(path)
  if not source then return end
  local metadata = assets.sourceMetadata(source)
  if not metadata or metadata.name ~= "Galaxy_in_Conflict" then return end
  if metadata.version ~= "v4.3.2a" then
    sb.logWarn("[Asterbound Compatibility] GIC %s has an unsupported version; left unchanged", path)
    return
  end
  if requiredAsset and assets.origin(requiredAsset) ~= source then return end

  local bytes = assets.sourceBytes(source, path)
  local normalized = bytes:gsub("\r\n", "\n")
  local fingerprint = 0xcbf29ce484222325
  for i = 1, #normalized do
    fingerprint = (fingerprint ~ normalized:byte(i)) * 0x100000001b3
  end
  if #normalized ~= size or fingerprint ~= expected then
    sb.logWarn("[Asterbound Compatibility] GIC %s has unrecognized source bytes; left unchanged", path)
    return
  end

  local newline = bytes:find("\r\n", 1, true) and "\r\n" or "\n"
  before = before:gsub("\n", newline)
  after = after:gsub("\n", newline)
  local first, last = bytes:find(before, 1, true)
  -- Exactly one original fragment and no already-repaired fragment are allowed.
  if not first or bytes:find(before, last + 1, true) or bytes:find(after, 1, true) then
    sb.logWarn("[Asterbound Compatibility] GIC %s has an unrecognized repair site; left unchanged", path)
    return
  end
  assets.add(path, bytes:sub(1, first - 1) .. after .. bytes:sub(last + 1))
  sb.logInfo("[Asterbound Compatibility] Repaired GIC asset %s", path)
end

-- Normalized SHA-256: ca2012f06136a5e90ae22423102adce6532f412f7196f98ad09ba5337e1ad98c.
-- Keep the integral iteration range and clamp its local working value, including
-- fractional min/max endpoints, exactly as the original Lua 5.3 code did.
repair("/stagehands/coordinator/gic_npccombat.lua", 9221, 0xe6a08c3faaf2230d,
  "  for range = math.floor(minRange), math.ceil(maxRange) do\n"
    .. "    range = math.max(minRange, math.min(maxRange, range))",
  "  for originalRange = math.floor(minRange), math.ceil(maxRange) do\n"
    .. "    local range = math.max(minRange, math.min(maxRange, originalRange))")

-- Normalized SHA-256: 30b046a95a03cf34e29665b36574c413a489b768ccf0537f12d255bc4f63da9a.
-- The iterator remains one-based; drawing and damage indexing use its local
-- zero-based working index without assigning to Lua 5.5's read-only variable.
repair("/interface/games/gic_bombdefusalgame/tileset.lua", 7167, 0x843c2874f21549c2,
  "  for i,value in ipairs(self.tiles) do\n"
    .. "    i = i - 1 -- Lua is 1-indexed but we want to start at 0",
  "  for originalIndex,value in ipairs(self.tiles) do\n"
    .. "    local i = originalIndex - 1 -- Lua is 1-indexed but we want to start at 0")

-- Normalized SHA-256: 72b637011dde95090c6a2742426a9f000bf9b2563f6bb8516697cfb25a6e17b9.
-- Separate the malformed numeric token from the keyword; no missile logic changes.
repair("/vehicles/gic_sika_helicopter/gic_sika_helicopter_updated.lua", 55521, 0xbfd3e3dbf00e64c4,
  '\telseif (vehicle.controlHeld("copilotSeat","AltFire")) and storage.missileLoaded > 0 and self.missileFireTimer == 0then',
  '\telseif (vehicle.controlHeld("copilotSeat","AltFire")) and storage.missileLoaded > 0 and self.missileFireTimer == 0 then')

-- Normalized SHA-256: 2827a5e86d5f4790d25a7cec943647706b00e45378d37b8bf7fbd409246c5f2d.
-- Retain the skeleton's silent hurt response using GIC's own existing silent
-- sound, while satisfying the species database's two gender sound references.
repair("/species/gic_undeadskeleton.species", 8577, 0xd2b9937236471460,
  '  "ouchNoises" : [ ],',
  '  "ouchNoises" : [ "/sfx/gic_silence.ogg", "/sfx/gic_silence.ogg" ],',
  "/sfx/gic_silence.ogg")

-- The shared grenade template has a zero-duration firing -> armed transition,
-- which the animator rejects regardless of frame count. A positive microsecond
-- keeps the first-tick transition without changing modes, frames or other states.
for _, asset in ipairs({
  {"/items/FIRE_SUPPORT/gic_ammoresupply_droppod_grenade/gic_ammoresupply_droppod_grenade.activeitem", 9389, 0x4bf4ae4e6f059302},
  {"/items/FIRE_SUPPORT/gic_ammoresupply_droppod_grenade/gic_ammoresupply_droppod_grenade_republic.activeitem", 9413, 0x8a9ee8dabe44d944},
  {"/items/FIRE_SUPPORT/gic_goshawk_artillerycoordinator_grenade/gic_goshawk_artillerycoordinator_grenade_old.activeitem", 9357, 0x5c99e5a66e7ef803},
  {"/items/FIRE_SUPPORT/gic_minigunstrike_firesupport_beacon/gic_minigunstrike_firesupport_beacon_old.activeitem", 9217, 0xc431f0f329a053cd},
  {"/items/FIRE_SUPPORT/gic_precisionstrike_firesupport_beacon/gic_precisionstrike_firesupport_beacon_old.activeitem", 9211, 0x0b8e2e4f38085223},
  {"/items/FIRE_SUPPORT/gic_rocketbarrage_firesupport_beacon/gic_rocketbarrage_firesupport_beacon_old.activeitem", 9219, 0x7dcf6fec5f480ba4},
  {"/items/FIRE_SUPPORT/gic_skydancer_flyingbomb_artillerycoordinator_grenade/gic_skydancer_flyingbomb_artillerycoordinator_grenade_old.activeitem", 9451, 0xc7661882d0629ed1},
  {"/items/FIRE_SUPPORT/gic_skywarden_smokestrafe_firesupport_grenade/gic_skywarden_smokestrafe_firesupport_grenade_old.activeitem", 9361, 0x99335799b65bd13c},
  {"/items/FIRE_SUPPORT/gic_strafingrun_firesupport_beacon/gic_strafingrun_firesupport_beacon_old.activeitem", 9233, 0x50f7057b12bcb0cf},
  {"/items/WEAPONS/GRENADES/gic_alliance_grenade/gic_alliance_grenade.activeitem", 9159, 0x2b6319159068ab93},
  {"/items/WEAPONS/GRENADES/gic_alliance_shieldprojector/gic_alliance_shieldprojector.activeitem", 9402, 0x8c8ef6f107ca1584},
  {"/items/WEAPONS/GRENADES/gic_anm20_incendiary_grenade/gic_anm20_incendiary_grenade.activeitem", 9360, 0xaa56e5b1802abdf7},
  {"/items/WEAPONS/GRENADES/gic_bordergap_grenade/gic_bordergap_grenade.activeitem", 9097, 0xf1cec39f10743a65},
  {"/items/WEAPONS/GRENADES/gic_eagle_cocktail_grenade/gic_eagle_cocktail_grenade.activeitem", 9335, 0xb8965ffe467b453b},
  {"/items/WEAPONS/GRENADES/gic_gensokyanroyalist_grenade/gic_gensokyanroyalist_grenade.activeitem", 9548, 0xf6382558be3f14f2},
  {"/items/WEAPONS/GRENADES/gic_hgmk121_grenade/gic_hgmk121_grenade.activeitem", 9240, 0x3f0fc950dd386db4},
  {"/items/WEAPONS/GRENADES/gic_kasapanos_satchelcharge/gic_kasapanos_satchelcharge.activeitem", 9192, 0xbae1dd4d6923f7a8},
  {"/items/WEAPONS/GRENADES/gic_kiwi_grenade/gic_kiwi_grenade.activeitem", 8742, 0xad8ebbb7c7de533c},
  {"/items/WEAPONS/GRENADES/gic_lf2_bundle_grenade/gic_lf2_bundle_grenade.activeitem", 9213, 0xde1aa93e81390815},
  {"/items/WEAPONS/GRENADES/gic_lf2_grenade/gic_lf2_grenade.activeitem", 9327, 0x2702124e4628a0da},
  {"/items/WEAPONS/GRENADES/gic_m26_grenade/gic_m26_grenade.activeitem", 9221, 0xa4b691261a4e916b},
  {"/items/WEAPONS/GRENADES/gic_m39_grenade/gic_m39_grenade.activeitem", 9552, 0x445b89786eec941b},
  {"/items/WEAPONS/GRENADES/gic_m43_bundle_grenade/gic_m43_bundle_grenade.activeitem", 9221, 0xc77933089f838e64},
  {"/items/WEAPONS/GRENADES/gic_m43_stickgrenade/gic_m43_stickgrenade.activeitem", 9371, 0x55397160afb83dbd},
  {"/items/WEAPONS/GRENADES/gic_m86_flashbang_grenade/gic_m86_flashbang_grenade.activeitem", 9246, 0xf2382d13a4eb39b4},
  {"/items/WEAPONS/GRENADES/gic_nail_grenade/gic_nail_grenade.activeitem", 9049, 0x8e326a223227503d},
  {"/items/WEAPONS/GRENADES/gic_occasus_energydisruptor/gic_occasus_energydisruptor.activeitem", 9282, 0x56d56c9ebddad27d},
  {"/items/WEAPONS/GRENADES/gic_projection58/gic_projection58_grenade.activeitem", 8830, 0xcc6122f906052ceb},
  {"/items/WEAPONS/GRENADES/gic_rgd5_grenade/gic_rgd5_grenade.activeitem", 9196, 0xd992de880e8161b8},
  {"/items/WEAPONS/GRENADES/gic_rolling_grenade/gic_rolling_grenade.activeitem", 9027, 0xe22cae386772310d},
  {"/items/WEAPONS/GRENADES/gic_rollingcontact_grenade/gic_rollingcontact_grenade.activeitem", 8978, 0xc04ac80ff21692b9},
  {"/items/WEAPONS/GRENADES/gic_rsm18_smoke_grenade/gic_rsm18_smoke_grenade_old.activeitem", 9254, 0x39149cfd22521de5},
  {"/items/WEAPONS/GRENADES/gic_scrap_bomb/gic_scrap_bomb.activeitem", 9274, 0x08dcb8f836eba203},
  {"/items/WEAPONS/GRENADES/gic_shinobi_smoke_grenade/gic_shinobi_smoke_grenade_old.activeitem", 9285, 0x82ad420b3358bb24},
  {"/items/WEAPONS/GRENADES/gic_shock_grenade/gic_shock_grenade.activeitem", 9032, 0x5152d36c711ab2ef},
  {"/items/WEAPONS/GRENADES/gic_springrazor_bomb/gic_springrazor_bomb.activeitem", 9141, 0x67e6a163fb48bd7c},
  {"/items/WEAPONS/GRENADES/gic_springrazor_bomb/gic_springrazor_bomb_mine.activeitem", 9094, 0x8c261823f301c5e8},
  {"/items/WEAPONS/GRENADES/gic_strelok_realityanchor_grenade/gic_strelok_realityanchor_grenade.activeitem", 9264, 0xae2c7c1166812a0c},
  {"/items/WEAPONS/THROWN/gic_frenzydust/gic_frenzydust.activeitem", 9492, 0x266295cc2006eeea},
  {"/items/WEAPONS/UTILITY/gic_remotelydetonated_explosives/gic_remotebreachingcharge.activeitem", 8169, 0xfb7711a15847142f},
  {"/items/WEAPONS/UTILITY/gic_remotelydetonated_explosives/gic_remoteexplosive.activeitem", 8113, 0x88fb10ff3529a6fb},
  {"/items/active/weapons/thrown/ews_grenade/ews_grenade.activeitem", 9158, 0x5863cea9642dd8f0}
}) do
  repair(asset[1], asset[2], asset[3], '"cycle" : 0.0,', '"cycle" : 0.000001,')
end
