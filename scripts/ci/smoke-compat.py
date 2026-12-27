#!/usr/bin/env python3
"""Run the collection loader and patch-slot regressions using game_tests and packed.pak."""

import argparse
import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ASSETS = Path(__file__).resolve().parents[2] / "assets"
COMPAT = "scripts/asterbound/compat"


def put(root, path, data):
    dest = root / path.lstrip("/")
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not isinstance(data, str):
        data = json.dumps(data)
    dest.write_bytes(data.encode())
    return data


def pin(path, text):
    data = text.replace("\r\n", "\n").encode()
    digest = 0xCBF29CE484222325
    for byte in data:
        digest = (digest ^ byte) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return {"path": path, "size": len(data), "hash": f"{digest:016x}"}


def structural_fixtures(tmp):
    """Use the shipped rules with future revisions, not copies of the selectors."""
    providers = []
    for name in (
        "Maple32", "M32CN", "The Aether Mod", "The Aether mod 中文汉化",
        "FrackinUniverse", "XRC_BETA_STARBOUND", "Weapon Fusion Station", "Halloween",
    ):
        root = tmp / name
        put(root, "_metadata", {"name": name, "version": "future", "priority": -200 + len(providers)})
        providers.append(root)

    effect = "/stats/effects/augments/photosynthaug/photosynthaug.statuseffect"
    put(tmp / "Maple32", effect, {"name": "photosynthaug", "defaultDuration": 15})
    put(tmp / "M32CN", effect + ".patch", "\ufeff[\r\n"
        '{"op":"add","path":"/extra","value":true},\r\n'
        '{"op":"replace","path":"/label","value":"new text"}\r\n]')
    fields = ["glitch", "floran", "novakid"]
    for material in ("agrbrick", "canvas", "dirt", "log", "crudeScatterglass"):
        path = f"/tiles/materials/AM_{material}.material"
        put(tmp / "The Aether Mod", path, {
            "materialName": f"AM_{material}", **{f"{race}Description": race for race in fields}
        })
        # An earlier slot makes even the erroneous paths readable. Verify
        # actual field values rather than relying on patch error handling.
        put(tmp / "The Aether Mod", path + ".patch",
            {f"{race}description": "old" for race in fields})
        ops = [
            {"op": "replace", "path": f"/{race}description", "value": f"new {race}"}
            for race in reversed(fields)
        ]
        if material == "canvas":
            ops[1] = ops[0]  # Same count, but one selector missing.
        elif material == "dirt":
            ops[1]["value"] = 42
        elif material == "log":
            ops.append({"op": "replace", "path": "/glitchDescription", "value": "mixed"})
        elif material == "crudeScatterglass":
            ops[1]["op"] = "add"
        put(tmp / "The Aether mod 中文汉化", path + ".patch", ops)

    fu = tmp / "FrackinUniverse"
    put(fu, "/items/armors/backitems/battlepack/battlepack.back", {
        "itemName": "battlepack", "description": "bob3b6",
        "colorOptions": [{"a85636": "bob3b6"}, {"a85636": "ff1122"}],
    })
    # A partial palette must not be mixed with an author's replacement.
    palette = [
        {"op": "add", "path": f"/bodyColor/{i}/odb100", "value": "123456"}
        for i in range(10)
    ]
    palette[4]["path"] = "/bodyColor/4/0db100"
    put(fu, "/species/shadow.species", {"bodyColor": [{} for _ in palette]})
    put(fu, "/species/shadow.species.patch", palette)
    put(tmp / "XRC_BETA_STARBOUND", "/sky.config.patch", [
        [{"op": "test", "path": "/off", "inverse": True},
         {"op": "add", "path": "/spaceDebrisFields/-", "value": {"velocityRange": [-7, -11]}}],
        {"op": "add", "path": "/other", "value": {"velocityRange": [-7, -11]}},
    ])
    put(tmp / "Weapon Fusion Station", "/interface/WFstation/WFstation.config", {
        "gui": {"close": {"type": "button", "base": "/interface/inventory/x.png",
                          "hover": "/interface/xhover.png", "press": "/interface/inventory/xpress.png"}}
    })
    # An update may drop the duplicate without fixing the missing physics.
    put(tmp / "Halloween", "/projectiles/pumpbomb/pumpkinfrag.projectile", {
        "projectileName": "pumpkinfrag", "physics": "pumpkinfrag",
        "speed": 31, "movementSettings": {"bounceFactor": 0.4},
    })
    egg, later = tmp / "egg", tmp / "later"
    put(egg, "_metadata", {"name": "Draconis Race(Humanoid Dragon Race)", "priority": -10})
    put(egg, "/objects/generic/raptoregg/dragonpetspawner.object", {
        "objectName": "raptorpeteggs", "shipPetType": "dragonpet",
        "scripts": ["/objects/spawner/shipPetSpawner.lua"],
    })
    put(egg, "/objects/generic/raptoregg/shipPetSpawner.lua", "return 'bundled'")
    put(later, "_metadata", {"name": "restored", "requires": ["asterbound_compat"]})
    put(later, "/objects/spawner/shipPetSpawner.lua", "return 'restored'")
    return [*providers, egg, later]


def fixtures(tmp):
    base, mod, overlay = (tmp / name for name in ("targets", "source", "overlay"))
    compat = tmp / "compat"
    shutil.copytree(ASSETS / "asterbound-compat", compat)
    put(base, "_metadata", {"name": "targets", "priority": -500})
    put(mod, "_metadata", {"name": "source", "version": "2", "priority": -400, "requires": ["targets"]})
    put(
        overlay,
        "_metadata",
        {"name": "overlay", "priority": -300, "requires": ["source"]},
    )
    # Both good files must survive the changed middle file. The same dependency
    # checked as raw bytes must not hit a normalized fingerprint cache entry.
    dep = "/dep.txt"
    guard = dict(name="source", version="1", **pin(dep, put(mod, dep, "a\r\nb")))
    files = []
    for name in ("first", "changed", "raw", "last"):
        path = f"/{name}.txt"
        put(mod, path, "input\r\n" if name != "changed" else "other\r\n")
        files.append(pin(path, "input\n"))
    files[2]["guards"] = [dict(guard, binary=True)]
    rules = [
        {
            "kind": "asset",
            "name": "source",
            "version": "1",
            "files": files,
            "guardSet": "shared",
            "edits": [{"before": "input\n", "after": "done\n", "count": 1}],
        }
    ]
    # Release changes may leave a script's repair sites intact. Changed,
    # repeated and partially fixed sites must not publish a partial repair.
    old = "local x = widget.left()\nreturn widget.right() - x\n"
    scripts = {
        "updated": "-- unrelated\r\n" + old.replace("\n", "\r\n"),
        "repeated": old + old,
        "diverged": old.replace("right", "width"),
        "partial": old.replace("right", "maxX"),
        "shadowed": old,
    }
    for name, data in scripts.items():
        put(mod, f"/{name}.lua", data)
    put(overlay, "/shadowed.lua", old)
    rules.append(
        {
            "kind": "asset",
            "name": "source",
            "version": "1",
            "files": [pin(f"/{name}.lua", old) for name in scripts],
            "edits": [
                {"before": "widget.left()", "after": "widget.minX()", "count": 1},
                {"before": "widget.right()", "after": "widget.maxX()", "count": 1},
            ],
        }
    )
    # One wrapper has a real independent copy; a second pair differs. A later
    # registration shadows the first patch path without replacing its slot.
    for name in ("equal", "different"):
        wrapper, kept = f"/{name}.config", f"/{name}-original.config"
        put(base, wrapper, {})
        target = pin(kept, put(base, kept, {}))
        raw = put(mod, wrapper + ".patch", {"fromSource": 1})
        put(mod, kept + ".patch", raw if name == "equal" else {"fromSource": 2})
        put(overlay, wrapper + ".patch", {"later": True})
        rules.append(
            dict(
                kind="patch",
                name="source",
                target=wrapper,
                suppressDuplicatePatch=kept + ".patch",
                guards=[dict(name="targets", **target)],
                **pin(wrapper + ".patch", raw),
            )
        )
    structural = structural_fixtures(tmp)
    groups = json.loads((compat / COMPAT / "collection.config").read_text())
    groups.append({"group": "smoke", "providers": ["source"], "guardSets": {"shared": [guard]}})
    put(compat, f"{COMPAT}/collection.config", groups)
    put(compat, f"{COMPAT}/collection_smoke.config", rules)
    # Check the merged object, including a period introduced by another provider.
    put(base, "/steady.object", {"lightColor": [10, 20, 30], "lightType": "Point"})
    put(
        overlay,
        "/steady.object.patch",
        {"flickerPeriod": 0, "flickerIntensityVariance": -2},
    )
    put(mod, "/negative.object", {"flickerPeriod": -1, "pointLight": True})
    put(
        mod,
        "/clamp.object",
        {
            "flickerPeriod": 1,
            "flickerPeriodVariance": -0.5,
            "flickerIntensityVariance": -1,
            "flickerMinIntensity": 0.8,
        },
    )
    put(
        mod,
        "/valid.object",
        {
            "flickerPeriod": 1,
            "flickerPeriodVariance": 2,
            "flickerMinIntensity": 1,
            "flickerMaxIntensity": 0,
        },
    )
    put(
        mod,
        "/inactive.object",
        {"flickerPeriodVariance": -1, "scriptConfig": {"flickerPeriod": 0}},
    )
    put(
        mod, "/malformed.object", {"flickerPeriod": "0", "flickerIntensityVariance": -1}
    )
    put(
        mod,
        "/interface/font-smoke.config",
        {
            "plain": {"type": "label", "fontSize": 0},
            "string": {"type": "label", "fontSize": "0"},
            "action": {"type": "button", "fontSize": 8.5},
            "edit": {"type": "textbox", "fontSize": 0},
            "decimal": {"type": "label", "fontSize": "8.5"},
            "tiny": {"type": "label", "fontSize": 0.5},
            "tinyEdit": {"type": "textbox", "fontSize": "0.5"},
            "fractionalEdit": {"type": "textbox", "fontSize": 9.99},
            "negative": {"type": "label", "fontSize": -0.5},
            "invalid": {"type": "label", "fontSize": -1},
            "null": {"type": "label", "fontSize": None},
            "data": {"type": "textbox", "fontSize": 0},
        },
    )
    put(
        mod,
        "/objects/font-rows.config",
        {
            "paneLayout": {
                "itemList": {
                    "type": "list",
                    "schema": {
                        "listTemplate": {
                            "priceLabel": {"type": "label", "fontSize": 0},
                            "itemName": {
                                "type": "label",
                                "fontSize": 0.5,
                                "visible": True,
                            },
                        }
                    },
                }
            }
        },
    )
    probe = tmp / "probe"
    put(
        probe,
        "_metadata",
        {
            "name": "probe",
            "priority": 1900000000,
            "requires": ["asterbound_compat"],
            "scripts": {"postLoad": ["/probe.lua"]},
        },
    )
    put(
        probe,
        "/probe.lua",
        r"""
local save = {global = {}}
local global = save.global
for k,v in pairs({Alpha=1, Beta=2}) do
  k = k:lower()
  assert(global[k] == nil)
  global[k] = v
end
assert(save["global"].alpha == 1 and save.global.beta == 2)
assert(assets.bytes('/first.txt') == 'done\r\n' and assets.bytes('/last.txt') == 'done\r\n')
assert(assets.bytes('/changed.txt') == 'other\r\n' and assets.bytes('/raw.txt') == 'input\r\n')
assert(assets.bytes('/updated.lua') == '-- unrelated\r\nlocal x = widget.minX()\r\nreturn widget.maxX() - x\r\n')
local old = 'local x = widget.left()\nreturn widget.right() - x\n'
assert(assets.bytes('/shadowed.lua') == old and assets.bytes('/repeated.lua') == old .. old)
assert(assets.bytes('/diverged.lua') == old:gsub('right', 'width'))
assert(assets.bytes('/partial.lua') == old:gsub('right', 'maxX'))
assert(sb.jsonEqual(assets.json('/equal.config'), {later=true}))
assert(sb.jsonEqual(assets.json('/equal-original.config'), {fromSource=1}))
assert(sb.jsonEqual(assets.json('/different.config'), {fromSource=1,later=true}))
assert(sb.jsonEqual(assets.json('/different-original.config'), {fromSource=2}))
assert(sb.jsonEqual(assets.json('/steady.object'), {lightColor={10,20,30},lightType='Point',flickerIntensityVariance=-2}))
assert(sb.jsonEqual(assets.json('/negative.object'), {pointLight=true}))
assert(sb.jsonEqual(assets.json('/clamp.object'), {
  flickerPeriod=1,flickerPeriodVariance=0,flickerIntensityVariance=0,flickerMinIntensity=0.8}))
assert(sb.jsonEqual(assets.json('/valid.object'), {
  flickerPeriod=1,flickerPeriodVariance=2,flickerMinIntensity=1,flickerMaxIntensity=0}))
assert(sb.jsonEqual(assets.json('/inactive.object'), {flickerPeriodVariance=-1,scriptConfig={flickerPeriod=0}}))
assert(sb.jsonEqual(assets.json('/malformed.object'), {flickerPeriod='0',flickerIntensityVariance=-1}))
local ui = assets.json('/interface/font-smoke.config')
assert(sb.jsonEqual(ui.plain, {type='label', fontSize=0}) and ui.string.fontSize == 0)
assert(ui.decimal.fontSize == 8.5 and ui.data.fontSize == 0)
assert(ui.tiny.fontSize == 0.5 and ui.action.fontSize == 8.5 and ui.fractionalEdit.fontSize == 9.99)
assert(sb.jsonEqual(ui.tinyEdit, {type='textbox'}) and sb.jsonEqual(ui.negative, {type='label'}))
assert(sb.jsonEqual(ui.edit, {type='textbox'}))
assert(sb.jsonEqual(ui.invalid, {type='label'}) and sb.jsonEqual(ui.null, {type='label'}))
local row = assets.json('/objects/font-rows.config').paneLayout.itemList.schema.listTemplate
assert(sb.jsonEqual(row.priceLabel, {type='label', visible=false}))
assert(sb.jsonEqual(row.itemName, {type='label', visible=true}))
local effect = assets.json('/stats/effects/augments/photosynthaug/photosynthaug.statuseffect')
assert(effect.extra and effect.label == 'new text' and effect.defaultDuration == 15)
local material = assets.json('/tiles/materials/AM_agrbrick.material')
assert(material.glitchDescription == 'new glitch' and material.floranDescription == 'new floran'
  and material.novakidDescription == 'new novakid')
for _, name in ipairs({'canvas', 'dirt', 'log', 'crudeScatterglass'}) do
  local target = '/tiles/materials/AM_' .. name .. '.material'
  local original = assets.json(target)
  assert(original.floranDescription == 'floran' and original.novakidDescription == 'novakid', name)
  assert(original.glitchDescription == (name == 'log' and 'mixed' or 'glitch'), name)
  assert(original.novakiddescription == 'new novakid', name)
end
local pack = assets.json('/items/armors/backitems/battlepack/battlepack.back')
assert(pack.description == 'bob3b6' and pack.colorOptions[1].a85636 == 'b0b3b6'
  and pack.colorOptions[2].a85636 == 'ff1122')
local colors = assets.json('/species/shadow.species').bodyColor
assert(colors[1].odb100 == '123456' and colors[5]['0db100'] == '123456')
local sky = assets.json('/sky.config')
assert(sb.jsonEqual(sky.spaceDebrisFields[#sky.spaceDebrisFields].velocityRange, {-11,-7}))
assert(sb.jsonEqual(sky.other.velocityRange, {-7,-11}))
local close = assets.json('/interface/WFstation/WFstation.config').gui.close
assert(close.base == '/interface/inventory/x.png' and close.hover == '/interface/xhover.png')
local fragment = assets.json('/projectiles/pumpbomb/pumpkinfrag.projectile')
assert(fragment.physics == 'shrapnel' and fragment.projectileName == 'pumpkinfrag')
assert(fragment.speed == 31 and fragment.movementSettings.bounceFactor == 0.4)
assert(assets.json('/projectiles/physics.config').pumpkinfrag == nil)
local egg = assets.json('/objects/generic/raptoregg/dragonpetspawner.object')
assert(egg.scripts[1] == '/objects/spawner/shipPetSpawner.lua')
sb.logInfo('Compatibility fixtures passed')
""",
    )
    return [base, mod, overlay, *structural, compat, probe]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_tests", type=Path)
    parser.add_argument("packed", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory).resolve()
        sources = [
            args.packed.resolve(),
            ASSETS / "asterbound",
            ASSETS / "asterbound-legacy",
            *fixtures(tmp),
        ]
        (tmp / "storage").mkdir()
        (tmp / "logs").mkdir()
        put(
            tmp,
            "sbinit.config",
            {
                "assetSources": list(map(str, sources)),
                "includeUGC": False,
                "storageDirectory": str(tmp / "storage"),
                "logDirectory": str(tmp / "logs"),
            },
        )
        env = dict(
            os.environ,
            HOME=directory,
            XDG_RUNTIME_DIR=directory,
            XDG_CONFIG_HOME=directory,
            XDG_CACHE_HOME=directory,
        )
        for key in (
            "DISPLAY",
            "WAYLAND_DISPLAY",
            "ASTERBOUND_ASSETS",
            "STAR_TEST_ASSETS",
            "LD_PRELOAD",
            "LD_LIBRARY_PATH",
        ):
            env.pop(key, None)
        result = subprocess.run(
            [
                args.game_tests.resolve(),
                "-bootconfig",
                tmp / "sbinit.config",
                "-verbose",
                "-loglevel",
                "info",
                "--gtest_filter=AssetsPatchReadTest.CollectionRepairsKeepUnknownContentAndRejectPartialEdits",
            ],
            check=False,
            cwd=tmp,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
            timeout=30,
        )
        output = result.stdout
        if (
            result.returncode
            or "Compatibility fixtures passed" not in output
            or "[Error]" in output
        ):
            raise SystemExit(
                output[-4000:] + "\nCompatibility fixtures failed or did not run"
            )
        print("Compatibility fixtures passed")


if __name__ == "__main__":
    main()
