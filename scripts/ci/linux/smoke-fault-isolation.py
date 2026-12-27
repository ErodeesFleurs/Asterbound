#!/usr/bin/env python3
"""Inject content faults, save, restart the real client and check the surviving player."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time


ASSETS = Path(__file__).resolve().parents[3] / "assets"

# The second process has no item-granting script. A lost save must not be
# confused with successful recovery by silently reinitializing the fixture.
CHECK = r"""
local function inventory()
  local counts = {}
  for i = 1, 3 do
    local item = player.item({'mainBag', 10 + i})
    assert(item and item.name == 'faultprobe' and item.parameters.probeSlot == i)
    counts[i] = item.count
  end
  return table.concat(counts, ',')
end

local function snapshot(phase)
  assert(player.getProperty('faultProbeOwner') == player.uniqueId())
  sb.logInfo('fault-probe %s %s %s', phase, player.uniqueId(), inventory())
end
"""

INJECT = CHECK + r"""
function init()
  script.setUpdateDelta(1)
  self.step = 0
end

function update()
  self.step = self.step + 1
  if self.step == 60 then
    assert(not player.getProperty('faultProbeOwner'))
    player.setProperty('faultProbeOwner', player.uniqueId())
    local cases = {
      {projectileType='faultprobe-absent', ammoUsage=3},
      {projectileConfig={referenceVelocity='invalid'}},
      {}
    }
    for i, parameters in ipairs(cases) do
      local slot = {'mainBag', 10 + i}
      parameters.probeSlot = i
      player.setItem(slot, {name='faultprobe', count=i == 2 and 1 or 10, parameters=parameters})
      player.setActionBarSlotLink(i, 'primary', slot)
    end
    status.addEphemeralEffect('faultprobeeffect', 5)
    assert(status.uniqueStatusEffectActive('faultprobeeffect'))
    player.interact('ScriptPane', {baseConfig=42}, entity.id())
    world.spawnProjectile('invisibleprojectile', mcontroller.position(), entity.id(), {1,0}, false,
      {timeToLive=0.1, speed=0, power=0, actionOnReap={
        {action='particle', specification='faultprobe-missing-particle'},
        {action='particle', specification={type='text', text='survived', timeToLive=6,
          velocity={0,0}, collidesForeground=false}}
      }})
    snapshot('ready')
  elseif self.step == 120 then
    player.setSelectedActionBarSlot(1)
  elseif self.step >= 180 and not self.committed and self.step % 5 == 0 then
    local held = player.primaryHandItem()
    if held and held.name == 'faultprobe' and held.parameters.probeSlot ~= self.equipped then
      self.equipped = held.parameters.probeSlot
      -- ToolUser starts the item's 0.5 second cooldown even on equip.
      self.readyAt = self.step + 35
    end
    if self.step == self.readyAt then
      sb.logInfo('fault-probe equipped %s', self.equipped)
    end
    if player.item({'mainBag',13}).count < 10 then
      self.committed = true
      snapshot('committed')
    end
  end
end
"""

RESTORE = CHECK + r"""
function init() script.setUpdateDelta(1); self.step = 0 end
function update()
  self.step = self.step + 1
  if self.step == 120 then snapshot('restored') end
end
"""


def write_json(path, config):
    path.write_text(json.dumps(config), encoding="utf-8")


def setup(root, pak):
    mod = root / "mod"
    mod.mkdir()
    (root / "logs").mkdir()
    (root / "storage").mkdir()
    write_json(root / "boot.config", {
        "assetSources": [str(pak), str(ASSETS / "asterbound"), str(ASSETS / "asterbound-compat"),
                         str(ASSETS / "asterbound-legacy"), str(mod)],
        "storageDirectory": str(root / "storage"), "logDirectory": str(root / "logs"),
        "includeUGC": False,
        "defaultConfiguration": {
            "modsWarningShown": True, "checkForUpdates": False, "skipIntro": True,
            "windowedResolution": [1000, 680], "interfaceScale": 2, "zoomLevel": 3,
            "fullscreen": False, "maximized": False, "vsync": False, "renderFpsLimit": 60,
            "clientIPJoinable": False, "p2pJoinable": False, "allowIPJoin": False,
            "allowP2PJoin": False, "enhancedLighting": False, "waterEffects": False,
        },
    })
    write_json(mod / "_metadata", {"name": "fault-probe", "priority": 9999})
    write_json(mod / "probe.thrownitem", {
        "itemName": "faultprobe", "rarity": "common", "shortdescription": "Probe",
        "description": "Probe", "image": "/assetmissing.png", "inventoryIcon": "/assetmissing.png",
        "projectileType": "invisibleprojectile", "fireTime": 0.5,
    })
    write_json(mod / "probe.statuseffect", {
        "name": "faultprobeeffect", "animationConfig": "/broken.animation",
    })
    write_json(mod / "broken.animation", {"version": "malformed"})
    (mod / "fail.lua").write_text(
        'function update() error("isolated script fault") end\n', encoding="utf-8")


def run(client, root, evidence, restore):
    phase = "rejoin" if restore else "inject"
    contexts = {"faultProbe": "/probe.lua"}
    if not restore:
        contexts["faultSibling"] = "/fail.lua"
    write_json(root / "mod/player.config.patch", {"genericScriptContexts": contexts})
    (root / "mod/probe.lua").write_text(RESTORE if restore else INJECT, encoding="utf-8")
    log = evidence / f"{phase}.log"
    with log.open("wb") as output, subprocess.Popen(
        [client, "-bootconfig", root / "boot.config"], cwd=root, stdout=output,
        stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
    ) as process:
        def wait_for(pattern, timeout=45):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                text = log.read_text(encoding="utf-8", errors="replace")
                if match := re.search(pattern, text):
                    return match
                if process.poll() is not None or "[Fatal]" in text:
                    break
                time.sleep(0.1)
            raise RuntimeError(f"missing {pattern!r} in {log}\n{text[-2000:]}")

        def xdo(*args):
            subprocess.run(["xdotool", *map(str, args)], check=True, timeout=10)

        def click(x, y):
            xdo("mousemove", "--window", window, x, y, "sleep", .1, "mousedown", 1,
                "sleep", .15, "mouseup", 1, "sleep", .6)

        def capture(name):
            subprocess.run(["import", "-window", window, evidence / f"{name}.png"],
                           check=True, timeout=10)

        try:
            wait_for("Title world is")
            window = subprocess.check_output(
                ["xdotool", "search", "--sync", "--onlyvisible", "--all", "--pid",
                 str(process.pid), "--name", "Asterbound"], text=True, timeout=10).splitlines()[0]
            xdo("windowfocus", window, "sleep", 2)
            click(105, 456)  # Single player
            if not restore:
                click(500, 203)  # New character
                click(335, 106)  # Human
                click(430, 568)  # Skip intro mission
                click(591, 612)  # Done
            click(500, 203)
            if restore:
                owner = wait_for(r"fault-probe restored ([0-9a-f]+) 10,1,9\b")[1]
            else:
                owner = wait_for(r"fault-probe ready ([0-9a-f]+) 10,1,10\b")[1]
                for marker in ("Lua runtime error: .*isolated script fault", "Skipping status animation",
                               "Ignoring malformed ScriptPane", "Unknown particle .*faultprobe-missing-particle"):
                    wait_for(marker, 10)
                for slot in (1, 2, 3):
                    if slot != 1:
                        xdo("key", slot)
                    wait_for(f"fault-probe equipped {slot}", 10)
                    click(700, 320)
                    if slot == 1:
                        wait_for("Cancelled throw of 'faultprobe'.*Unknown projectile.*faultprobe-absent", 8)
                    elif slot == 2:
                        wait_for("Cancelled throw of 'faultprobe'.*invisibleprojectile.*jsonToVec2F", 8)
                wait_for(rf"fault-probe committed {owner} 10,1,9\b", 8)
                xdo("key", "Return", "sleep", .3)
                xdo("type", "--delay", 50, "/faults")
                xdo("key", "Return")
                wait_for(r"Chat: Error x1 .*Cancelled throw of 'faultprobe'", 5)
                wait_for("Local faults: page 1", 5)
                time.sleep(.4)
                capture("faults")
            xdo("key", "i", "sleep", .7)
            capture(phase)
            xdo("key", "Escape", "sleep", .6, "key", "Escape", "sleep", .6)
            click(500, 368)  # Save & quit
            wait_for("UniverseServer: Stopping UniverseServer", 20)
            xdo("sleep", 2)
            click(60, 648)
            if process.wait(timeout=20) != 0:
                raise RuntimeError(f"client failed on exit: {log}")
            wait_for("Root: Shutting down Root")
            return owner
        finally:
            if process.poll() is None:
                process.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("client", type=Path)
    parser.add_argument("pak", type=Path)
    parser.add_argument("evidence", type=Path, help="new directory for logs and screenshots")
    args = parser.parse_args()
    lease = os.getenv("ASTERBOUND_RENDER_TEST_DISPLAY")
    if not lease or not os.getenv("DISPLAY") or Path(lease).read_text().strip() != os.environ["DISPLAY"]:
        parser.error("requires scripts/ci/linux/with-test-display.py")
    client = args.client.resolve(strict=True)
    evidence = args.evidence.resolve()
    evidence.mkdir()
    with tempfile.TemporaryDirectory(prefix="asterbound-fault-") as directory:
        root = Path(directory)
        setup(root, args.pak.resolve(strict=True))
        owner = run(client, root, evidence, False)
        if run(client, root, evidence, True) != owner:
            raise RuntimeError("character identity changed after restart")
        print(f"PASS: {owner} kept both rejected stacks and spent one valid item across restart")


if __name__ == "__main__":
    main()
