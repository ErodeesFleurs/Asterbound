#!/usr/bin/env python3
"""Check the Asterbound compatibility collection without installing Workshop assets."""

import argparse
import json
import re
import sys
from pathlib import Path

PREFIX = "/scripts/asterbound/compat/"
RECIPES = "/recipes/asterbound-compat/collection/"
HELD = {"loadscript", "patch", "recipes"}
LUA55 = {
    "dump": "indent iterator step",
    "loop": "before iterator step init",
    "local": "before",
    "global": "before rename",
}
EFFECT = {
    "bindHeld": "before afterRequire adjacent deferred",
    "bindFinite": "before afterRequire adjacent",
    "tickHeld": "before indent",
    "tickMonster": "",
    "tickTech": "",
    "resumeOwn": "",
    "resumeSaved": "name expression storage",
    "renewAfterExpiry": "below",
    "start": "name expression compact indent",
    "stop": "name expression indent",
    "default": "name expression compact indent",
    "renew": "name expression compact indent source duration",
}


def check(condition, message):
    if not condition:
        raise ValueError(message)


def text(value):
    return isinstance(value, str) and value != ""


def positive(value):
    return type(value) is int and value > 0


def path(value):
    return text(value) and value.startswith("/")


def unique(values, label):
    check(
        isinstance(values, list) and all(map(text, values)),
        f"expected string array: {label}",
    )
    check(len(set(values)) == len(values), f"duplicate {label}")
    return set(values)


def object_pairs(pairs):
    result = dict(pairs)
    check(len(result) == len(pairs), f"duplicate JSON key in {list(result)[:5]}")
    return result


def load(file):
    return json.loads(file.read_text(encoding="utf-8"), object_pairs_hook=object_pairs)


def check_source(row):
    if "steamContentId" in row:
        check(text(row["steamContentId"]), "expected exact steamContentId string")
    if "binary" in row:
        check(isinstance(row["binary"], bool), "expected boolean binary")


def fingerprint(row):
    check(positive(row.get("size")), "expected positive byte size")
    check(
        re.fullmatch("[0-9a-f]{16}", row.get("hash", "")),
        "expected 16 lowercase FNV64 hex digits",
    )
    return row["size"], row["hash"]


def versions(row, singular="version", plural="versions"):
    if plural in row:
        check(singular not in row and row[plural], f"ambiguous or empty {plural}")
        return unique(row[plural], plural)
    check(singular not in row or text(row[singular]), f"bad {singular}")
    return {row.get(singular)}


def literal(edit):
    check(
        text(edit.get("before"))
        and isinstance(edit.get("after"), str)
        and edit["before"] != edit["after"],
        "invalid literal before/after",
    )


def check_edit(edit, templates, used):
    check(positive(edit.get("count")), "expected positive edit count")
    selectors = edit.keys() & {"template", "lua55", "effect"}
    if not selectors:
        literal(edit)
        check(edit.keys() == {"before", "after", "count"}, "unknown literal argument")
        return
    check(len(selectors) == 1, "multiple edit modes")
    key = selectors.pop()
    mode = edit[key]
    if key == "template":
        check(
            mode in templates and edit.keys() == {key, "count"},
            f"invalid template reference {mode}",
        )
        used.add(mode)
        return
    modes = LUA55 if key == "lua55" else EFFECT
    check(mode in modes, f"unknown {key} mode {mode}")
    args = edit.keys() - {key, "count"}
    check(args <= set(modes[mode].split()), f"invalid {mode} arguments: {sorted(args)}")
    for arg in args:
        value = edit[arg]
        if arg in {"deferred", "adjacent", "compact"}:
            ok = isinstance(value, bool)
        elif arg == "step" or (arg == "indent" and key == "lua55"):
            ok = type(value) is int and value >= 0
        elif arg == "below":
            ok = type(value) in (float, int) and value > 0
        else:
            ok = text(value)
        check(ok, f"bad {mode}.{arg}")
    if mode in {"loop", "local"}:
        pattern = (
            r"[ \t]*for [a-zA-Z_][\w]*[^\n]* do"
            if mode == "loop"
            else r"[ \t]*[a-zA-Z_]"
        )
        check(re.match(pattern, edit.get("before", "")), f"bad {mode} before")
    if "name" in modes[mode].split():
        check(
            len(args & {"name", "expression"}) == 1,
            f"{mode} needs exactly one name or expression",
        )
    if mode == "resumeSaved" or mode == "renewAfterExpiry":
        check(
            ("storage" if mode == "resumeSaved" else "below") in args,
            f"missing {mode} argument",
        )
    check(
        not ("afterRequire" in args and args & {"before", "adjacent"}),
        "ambiguous effect binding",
    )


def check_operations(ops):
    check(
        positive(ops.get("count")) and len(ops) > 1,
        "expected operations and positive count",
    )
    if "search" in ops:
        check(
            ops.keys() == {"path", "count", "search"}
            and path(ops["path"])
            and isinstance(ops["search"], dict)
            and ops["search"],
            "invalid search operation",
        )
        return
    for mode in ops.keys() - {"count"}:
        entries = ops[mode]
        if mode in {"whenMissing", "whenExists"} and path(entries):
            check(
                len(ops) == 2 and ops["count"] == 1, "expected single group condition"
            )
            continue
        check(
            isinstance(entries, dict) and entries and all(map(path, entries)),
            f"bad {mode} paths",
        )
        for key, value in entries.items():
            if mode in {"whenExists", "whenMissing", "remapPath"}:
                ok = path(value)
            elif mode == "optional":
                ok = value is True
            elif mode in {"append", "removeOperation"}:
                ok = text(value) and (mode != "append" or re.search(r"/\d+$", key))
            elif mode == "remapIndex":
                ok = (
                    isinstance(value, dict)
                    and value
                    and all(
                        re.fullmatch(r"0|[1-9][0-9]*", i) and type(n) is int and n >= 0
                        for i, n in value.items()
                    )
                )
            elif mode == "setValue":
                ok = value is not None
            elif mode == "mergeValue":
                ok = (
                    isinstance(value, dict)
                    and text(value.get("by"))
                    and isinstance(value.get("values"), dict)
                    and value["values"]
                    and all(isinstance(v, dict) and v for v in value["values"].values())
                )
            else:
                raise ValueError(f"unknown operation {mode}")
            check(ok, f"invalid {mode} argument for {key}")


def expand(rule, sets, used):
    guards = rule.get("guards", [])
    if "guardSet" in rule:
        name = rule["guardSet"]
        check(name in sets and sets[name], f"missing or empty guardSet {name}")
        used.add(name)
        guards = sets[name] + guards
    if "files" not in rule:
        yield rule, guards
        return
    check(
        isinstance(rule["files"], list)
        and rule["files"]
        and not rule.keys() & {"path", "size", "hash", "variants"},
        "expected files instead of path/size/hash",
    )
    for file in rule["files"]:
        check(
            file.keys() <= {"path", "size", "hash", "guards", "target", "variants"},
            "invalid file override",
        )
        yield rule | file, guards + file.get("guards", [])


def check_guards(guards, providers):
    check(isinstance(guards, list), "expected guards array")
    seen = set()
    for guard in guards:
        check(
            path(guard.get("path")) and guard["name"] in providers,
            f"bad guard path or provider: {guard}",
        )
        check_source(guard)
        kind = guard.get("kind", "asset")
        check(kind in HELD | {"asset"}, f"unknown guard kind {kind}")
        pin = fingerprint(guard) if guard.keys() & {"size", "hash"} else None
        for version in versions(guard):
            key = (
                kind in HELD,
                guard["path"].lower(),
                guard["name"],
                version,
                guard.get("steamContentId"),
                pin,
                guard.get("binary", False),
            )
            check(key not in seen, f"duplicate guard {key}")
            seen.add(key)


def check_rule(rule, guards, providers, templates, used, seen, label):
    kind = rule["kind"]
    check(kind in HELD | {"asset", "orphanPatch", "erase"}, f"unknown kind {kind}")
    check(path(rule["path"]), "expected absolute path")
    for key in ("name", "targetName", "canonicalName"):
        if key in rule:
            check(rule[key] in providers, f"{key} missing from metadata: {rule[key]}")
    if "targetName" in rule:
        versions(rule, "targetVersion", "targetVersions")
    if kind in {"patch", "orphanPatch", "recipes"} or "targetName" in rule:
        check(path(rule.get("target")), "missing target")
    check_source(rule)
    for key in ("unlockRecipes", "rejectPatched", "missingCopyArt", "rawPair"):
        check(key not in rule or isinstance(rule[key], bool), f"expected boolean {key}")
    if "sameSource" in rule:
        check(
            all(map(path, unique(rule["sameSource"], "sameSource"))),
            "bad sameSource paths",
        )
    if "suppressDuplicatePatch" in rule:
        check(
            kind == "patch"
            and path(rule["suppressDuplicatePatch"])
            and rule["suppressDuplicatePatch"].lower() != rule["path"].lower(),
            "bad suppressDuplicatePatch path",
        )
    if kind in {"recipes", "erase", "orphanPatch"}:
        check(
            not rule.get("edits") and not rule.keys() & {"operations", "variants"},
            f"unused edits in {kind}",
        )
    check_guards(guards, providers)
    if "anyGuards" in rule:
        check(rule["anyGuards"], "empty anyGuards")
        check_guards(rule["anyGuards"], providers)
    if kind == "erase":
        check(path(rule["canonical"]) and text(rule["id"]), "invalid canonical asset")
        if "translation" in rule:
            check(
                rule["translation"]["name"] in providers,
                "translation missing from metadata",
            )
            fingerprint(rule["translation"])
        for pin in rule.get("relative", {}).values():
            if pin is not False:
                fingerprint(pin)
    elif kind == "recipes":
        check(
            positive(rule["recipeCount"])
            and text(rule["recipePrefix"])
            and unique(rule["addGroups"], "addGroups"),
            "invalid recipe arguments",
        )
        check(
            set(rule.get("reuse", {}).values()) <= {g["path"] for g in guards},
            "unguarded recipe reuse",
        )
    elif kind == "orphanPatch":
        check(path(rule["replacementTarget"]), "missing replacementTarget")
    elif "suppressDuplicatePatch" in rule:
        check(
            not rule.keys() & {"edits", "operations", "variants"},
            "ambiguous suppressDuplicatePatch",
        )
        other = rule["suppressDuplicatePatch"]
        check(
            other.endswith(".patch")
            and any(g["path"] == other[:-6] and g.get("hash") for g in guards),
            "missing fingerprint for the retained patch target",
        )
    elif "operations" in rule:
        check(
            kind == "patch" and "edits" not in rule and "variants" not in rule,
            "ambiguous operations",
        )
        check_operations(rule["operations"])
    else:
        check(isinstance(rule.get("edits"), list) and rule["edits"], "missing edits")
    for row in [rule, *rule.get("variants", [])]:
        pin = fingerprint(row)
        for version in versions(rule):
            key = (rule["name"], version, rule["path"].lower(), pin)
            sources = seen.setdefault(key, {})
            steam_id = rule.get("steamContentId")
            if sources and (not steam_id or None in sources or steam_id in sources):
                raise ValueError(
                    f"duplicate/conflicting rule for {key}, also in {next(iter(sources.values()))}"
                )
            sources[steam_id] = label
        if row is not rule:
            check(row.get("edits"), "missing variant edits")
        for edit in row.get("edits", []):
            check_edit(edit, templates, used)


def check_generated(root, generated, seen):
    # The first source has no suffix; subsequent sources insert -2, -3, ...
    # before the extension (or before the final recipe index).
    suffix = re.compile(r"-(?:[2-9]|[1-9]\d+)(?=\.[^./]+$|$)")
    for name in generated:
        base = suffix.sub("", name)
        check(
            base == name or base not in generated, f"generated path collision: {name}"
        )
    reserved = {key[2] for key in seen}
    reserved.update(
        "/" + f.relative_to(root).as_posix().lower()
        for f in root.rglob("*")
        if f.is_file()
    )
    for name in reserved:
        key = name
        if name.startswith(RECIPES):
            match = re.fullmatch(r"(.+)-([1-9]\d*)\.recipe", name)
            if not match:
                continue
            key, number = match.groups()
            if int(number) > max(
                generated.get(key, 0), generated.get(suffix.sub("", key), 0)
            ):
                continue
        check(
            key not in generated and suffix.sub("", key) not in generated,
            f"generated path shadows packaged asset: {name}",
        )


def check_scripts(root, scripts, configs):
    files = {"/" + f.relative_to(root).as_posix(): f for f in root.rglob("*.lua")}
    pending = set()
    for phase, entries in scripts.items():
        pending.update(unique(entries, phase))
    # Replacement Lua includes require paths inside JSON strings. Also follow
    # module directory constants concatenated with a literal patch filename.
    reference = re.compile(re.escape(PREFIX) + r"[\w./-]+\.lua\b")
    for file in configs:
        pending.update(reference.findall(file.read_text(encoding="utf-8")))
    while pending:
        name = pending.pop()
        check(name in files, f"missing script {name}")
        source = files.pop(name).read_text(encoding="utf-8")
        directory_var = (
            r'local\s+(\w+)\s*(?:<const>)?\s*=\s*[\'"]('
            + PREFIX
            + r'(?:[\w-]+/)*)[\'"]'
        )
        for var, directory in re.findall(directory_var, source):
            source = re.sub(r"\b" + var + r'\s*\.\.\s*[\'"]', directory, source)
        pending.update(ref for ref in reference.findall(source) if ref in files)
    check(not files, f"unused scripts: {sorted(files)}")


def validate(root):
    directory = root / PREFIX[1:]
    meta = load(root / "_metadata")
    providers = unique(meta["includes"], "includes") | set(meta.get("requires", []))
    templates = load(directory / "edit_templates.config")
    used, groups, seen, generated = set(), set(), {}, {}
    for edit in templates.values():
        literal(edit)
    configs = set(directory.glob("collection_*.config"))
    for entry in load(directory / "collection.config"):
        group = entry["group"]
        # A numeric suffix is reserved for shadowed registrations (group-index-source).
        check(
            re.fullmatch(r"[a-zA-Z0-9_-]+", group)
            and not re.search(r"-\d+$", group)
            and group.lower() not in groups,
            f"invalid/duplicate group {group}",
        )
        groups.add(group.lower())
        check(
            "postLoad" not in entry or entry["postLoad"] is True,
            f"bad postLoad in {group}",
        )
        sets, used_sets = entry.get("guardSets", {}), set()
        file = directory / f"collection_{group}.config"
        rules = load(file)
        check(isinstance(rules, list) and rules, f"empty or invalid group {group}")
        expected = {r["name"] for r in rules}
        actual = unique(entry["providers"], f"{group} providers")
        check(
            actual == expected,
            f"{group} provider mismatch: {sorted(actual ^ expected)}",
        )
        index = 0
        for i, parent in enumerate(rules, 1):
            label = f"{file.name}[{i}]"
            try:
                for rule, guards in expand(parent, sets, used_sets):
                    index += 1
                    label = f"{file.name}[{i}] {rule['path']}"
                    check_rule(rule, guards, providers, templates, used, seen, label)
                    if rule["kind"] in HELD:
                        ext = (
                            ".lua"
                            if rule["kind"] == "loadscript"
                            or rule["path"].endswith(".lua")
                            else ".patch"
                        )
                        generated[
                            f"{PREFIX}collection/{group.lower()}-{index}{ext}"
                        ] = 1
                    if rule["kind"] == "recipes":
                        prefix = RECIPES + rule["recipePrefix"].lower()
                        check(
                            prefix not in generated,
                            f"generated recipe collision: {prefix}",
                        )
                        generated[prefix] = rule["recipeCount"]
            except (ValueError, TypeError, KeyError, AttributeError) as error:
                raise ValueError(f"{label}: {error}") from error
        check(
            sets.keys() == used_sets,
            f"unused guardSets in {group}: {sorted(sets.keys() - used_sets)}",
        )
    check_generated(root, generated, seen)
    extra = {f.stem.removeprefix("collection_").lower() for f in configs} - groups
    check(not extra, f"unused group configs: {sorted(extra)}")
    check(
        templates.keys() == used, f"unused templates: {sorted(templates.keys() - used)}"
    )
    check_scripts(
        root, meta["scripts"], configs | {directory / "edit_templates.config"}
    )
    print(
        f"Checked {len(groups)} compatibility groups, {len(seen)} version/fingerprint combinations"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[2] / "assets/asterbound-compat",
    )
    try:
        validate(parser.parse_args().root)
    except (ValueError, TypeError, KeyError, AttributeError, OSError) as error:
        sys.exit(f"check-compat: {error}")
