#!/usr/bin/env python3
"""Retain build snapshots, sweep stale caches, or clean one closed PR.

Dry-run is the default; --apply deletes the printed cache IDs, not key prefixes.
"""

import argparse
import ipaddress
import json
import os
import re
import sys
import urllib.error
import urllib.parse
import urllib.request
from collections import defaultdict
from datetime import datetime, timedelta, timezone
from pathlib import Path

HEX = r"[0-9a-f]{64}"
RELEASE = r"[0-9]+(?:\.[0-9]+){3}"
NATIVE = re.compile(
    rf"(?P<namespace>(?:(?P<vcpkg>vcpkg-v2)|sccache0\.22-(?:v1|win-clang-rsp-{HEX})|thinlto-v1)-"
    r"(?P<os>Windows|Linux|macOS)-(?P<arch>X64|ARM64)-"
    r"(?P<preset>windows-release|linux-release|linux-arm-release|macos-arm-release)-"
    rf"xclang(?P<release>{RELEASE})-{HEX})(?(vcpkg)-{HEX})-{HEX}"
)
NIX = re.compile(rf"nix-(?:sanitized|tsan)-v1-Linux-X64-{HEX}-{HEX}")
PR_REF = re.compile(r"refs/pull/([1-9][0-9]*)/merge")
NATIVE_TARGETS = {
    ("Windows", "X64", "windows-release"),
    ("Linux", "X64", "linux-release"),
    ("Linux", "ARM64", "linux-arm-release"),
    ("macOS", "ARM64", "macos-arm-release"),
}


def timestamp(value):
    try:
        # Python before 3.11 requires a numeric UTC offset.
        if isinstance(value, str) and value.endswith("Z"):
            value = value[:-1] + "+00:00"
        parsed = datetime.fromisoformat(value)
    except (TypeError, ValueError):
        raise ValueError("expected an ISO-8601 timestamp") from None
    if parsed.tzinfo is None or parsed.utcoffset() is None:
        raise ValueError("timestamp must include a timezone")
    return parsed


class NoRedirect(urllib.request.HTTPRedirectHandler):
    # Never forward the Authorization header to a redirect target.
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


class CacheAPI:
    def __init__(self, repository, token):
        base = os.environ.get("GITHUB_API_URL", "https://api.github.com").rstrip("/")
        parts = urllib.parse.urlsplit(base)
        hostname = parts.hostname
        try:
            loopback = (
                hostname == "localhost"
                or (hostname is not None and ipaddress.ip_address(hostname).is_loopback)
            )
        except ValueError:
            loopback = False
        if (
            parts.scheme != "https"
            and not (parts.scheme == "http" and loopback)
            or not hostname
            or parts.username
            or parts.password
            or parts.query
            or parts.fragment
        ):
            raise ValueError(
                "GITHUB_API_URL must be HTTPS (or a loopback HTTP fixture) without credentials"
            )
        self.url = f"{base}/repos/{repository}"
        self.token = token
        self.opener = urllib.request.build_opener(NoRedirect())

    def request(self, method, suffix):
        request = urllib.request.Request(
            self.url + suffix,
            method=method,
            headers={
                "Authorization": f"Bearer {self.token}",
                "Accept": "application/vnd.github+json",
                "X-GitHub-Api-Version": "2022-11-28",
                "User-Agent": "asterbound-native-cache-retention",
            },
        )
        try:
            with self.opener.open(request, timeout=30) as response:
                if method == "GET":
                    return json.load(response)
        except urllib.error.HTTPError as error:
            if method == "DELETE" and error.code == 404:
                return False
            # Do not print request headers, response bodies or exception URLs.
            raise RuntimeError(
                f"cache API {method} failed with HTTP {error.code}"
            ) from None
        except (OSError, urllib.error.URLError):
            raise RuntimeError(f"cache API {method} failed (network error)") from None
        return True

    def closed(self, number):
        pull = self.request("GET", f"/pulls/{number}")
        return pull.get("number") == number and pull.get("state") == "closed"

    def delete(self, number):
        return self.request("DELETE", f"/actions/caches/{number}")

    def caches(self, closed_pr):
        query = "/actions/caches?per_page=100"
        if closed_pr:
            query += f"&ref=refs/pull/{closed_pr}/merge"
        caches = {}
        page = 1
        while True:
            payload = self.request("GET", f"{query}&page={page}")
            if not isinstance(payload, dict) or not isinstance(
                payload.get("actions_caches"), list
            ):
                raise TypeError("cache API returned an invalid cache list")
            entries = payload["actions_caches"]
            for entry in entries:
                if (
                    not isinstance(entry, dict)
                    or type(entry.get("id")) is not int
                    or entry["id"] <= 0
                ):
                    raise ValueError("cache API returned an invalid cache ID")
                if entry["id"] in caches:
                    # A moving page boundary must not turn a partial inventory into a deletion plan.
                    raise ValueError(
                        "cache API pagination repeated a cache ID; refusing to prune"
                    )
                caches[entry["id"]] = entry
            if len(entries) < 100:
                return list(caches.values())
            page += 1


def release_number(text):
    return tuple(map(int, text.split(".")))


def pinned_release():
    installer = Path(__file__).with_name("install-xclang.cmake")
    pins = re.findall(
        rf'^set\(XCLANG_VERSION "({RELEASE})"\)$',
        installer.read_text(encoding="utf-8"),
        re.MULTILINE,
    )
    if len(pins) != 1:
        raise ValueError("cannot identify the pinned xclang release")
    return release_number(pins[0])


def snapshot_plan(groups, since, until, keep):
    for (_, namespace), snapshots in sorted(groups.items()):
        snapshots.sort(key=lambda item: (item[0], item[1]["id"]), reverse=True)
        # Builds must have saved in their own window. The daily sweep can catch
        # up on missed events, but an empty upload never displaces a good save.
        if since is not None and not any(
            since <= created <= until and cache["size_in_bytes"] > 0
            for created, cache in snapshots
        ):
            continue
        saved = 0
        for _, cache in snapshots:
            if saved >= keep:
                yield cache, f"excess snapshot: {namespace}"
            elif cache["size_in_bytes"] > 0:
                saved += 1


def plan(caches, args, api, now):
    groups = defaultdict(list)
    pulls = defaultdict(list)
    native = []
    latest = {}
    last_use = {}
    current = pinned_release() if args.sweep else None
    for cache in caches:
        size = cache.get("size_in_bytes")
        if type(size) is not int or size < 0:
            continue
        ref = cache.get("ref")
        if not isinstance(ref, str):
            continue
        if args.sweep or args.closed_pr:
            pull = PR_REF.fullmatch(ref)
            if pull:
                number = int(pull[1])
                if args.sweep or number == args.closed_pr:
                    pulls[number].append(cache)
                continue
        if args.closed_pr or ref != args.ref:
            continue
        key = cache.get("key")
        version = cache.get("version")
        if not isinstance(key, str) or not isinstance(version, str) or not version:
            continue
        try:
            created = timestamp(cache.get("created_at"))
            if args.sweep:
                accessed = max(created, timestamp(cache.get("last_accessed_at")))
        except ValueError:
            continue
        if args.sweep and NIX.fullmatch(key):
            if now - accessed >= timedelta(days=5):
                yield cache, "inactive Nix store"
            continue
        match = NATIVE.fullmatch(key)
        if not match:
            continue
        target = match["os"], match["arch"], match["preset"]
        if target not in NATIVE_TARGETS or (
            key.startswith("sccache0.22-win-clang-rsp-") and match["os"] != "Windows"
        ):
            continue
        if not args.sweep:
            if not match["vcpkg"]:
                groups[version, match["namespace"]].append((created, cache))
            continue

        # Compare SDK / compiler revisions only within one target, cache
        # family and storage version. Never infer retirement from a PR cache.
        scope = target, version, key.split("-", 1)[0]
        release = release_number(match["release"])
        group = version, match["namespace"]
        if release == current:
            last_use[group] = max(last_use.get(group, accessed), accessed)
            if size and created <= now and (scope not in latest or created > latest[scope]):
                latest[scope] = created
        native.append((scope, group, release, match["vcpkg"], created, accessed, cache))

    for scope, group, release, vcpkg, created, accessed, cache in native:
        retired = release < current or (
            release == current and scope in latest and latest[scope] > last_use[group]
        )
        idle = now - accessed
        if retired and idle >= timedelta(days=3):
            yield cache, "inactive retired toolchain"
        elif vcpkg:
            if idle >= timedelta(days=5):
                yield cache, "inactive vcpkg"
        else:
            groups[group].append((created, cache))

    yield from snapshot_plan(groups, args.since, args.until, args.keep)
    for number, entries in pulls.items():
        # A PR may have reopened while the close event was queued.
        if api.closed(number):
            for cache in entries:
                yield cache, f"closed PR #{number}"


def execute(api, deletions, apply):
    planned_bytes = sum(cache["size_in_bytes"] for cache, _ in deletions)
    for cache, reason in deletions:
        print(
            json.dumps({
                "action": "delete",
                "id": cache["id"],
                "size_in_bytes": cache["size_in_bytes"],
                "reason": reason,
            })
        )
    print(json.dumps({"delete_count": len(deletions), "delete_bytes": planned_bytes}))
    count = removed = 0
    try:
        if not apply:
            print("Dry run: no caches deleted. Pass --apply to execute this plan.")
            return
        for cache, _ in deletions:
            deleted = api.delete(cache["id"])
            if deleted:
                count += 1
                removed += cache["size_in_bytes"]
            print(
                json.dumps({
                    "action": "deleted" if deleted else "already_absent",
                    "id": cache["id"],
                    "size_in_bytes": cache["size_in_bytes"],
                })
            )
    finally:
        print(json.dumps({"deleted_count": count, "deleted_bytes": removed}))
        if summary := os.environ.get("GITHUB_STEP_SUMMARY"):
            with open(summary, "a", encoding="utf-8") as stream:
                mode = "apply" if apply else "dry run"
                stream.write(
                    f"### Cache maintenance ({mode})\n\n"
                    "| Action | Caches | Bytes |\n|---|---:|---:|\n"
                    f"| Planned | {len(deletions)} | {planned_bytes:,} |\n"
                    f"| Deleted | {count} | {removed:,} |\n"
                )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", required=True, help="owner/repository")
    parser.add_argument(
        "--ref", required=True, help="exact cache ref, for example refs/heads/main"
    )
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--since", type=timestamp, help="triggering run's run_started_at")
    mode.add_argument("--sweep", action="store_true", help="run daily maintenance")
    mode.add_argument("--closed-pr", type=int, help="only inspect this PR's merge ref")
    parser.add_argument("--until", type=timestamp, help="triggering run's updated_at")
    parser.add_argument("--keep", type=int, default=2)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", args.repository):
        parser.error("--repository must be owner/repository")
    if not args.ref.startswith("refs/heads/") or any(
        ord(char) < 32 for char in args.ref
    ):
        parser.error("--ref must be a full branch ref")
    if args.keep < 1:
        parser.error("--keep must be at least 1")
    if args.closed_pr is not None and args.closed_pr < 1:
        parser.error("--closed-pr must be positive")
    if (args.since is None) != (args.until is None):
        parser.error("--since and --until must be used together")
    if args.since and args.since > args.until:
        parser.error("--since must not be after --until")
    token = os.environ.get("GH_TOKEN")
    if not token:
        parser.error("GH_TOKEN is required")
    if any(ord(char) < 33 or ord(char) > 126 for char in token):
        parser.error("GH_TOKEN contains invalid header characters")
    api = CacheAPI(args.repository, token)
    caches = api.caches(args.closed_pr)
    deletions = list(plan(caches, args, api, datetime.now(timezone.utc)))
    execute(api, deletions, args.apply)


if __name__ == "__main__":
    try:
        main()
    except (TypeError, ValueError, RuntimeError) as error:
        print(f"Cache retention failed: {error}", file=sys.stderr)
        sys.exit(1)
