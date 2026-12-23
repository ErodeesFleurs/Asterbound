#!/usr/bin/env python3
"""Publish an exact, verified Asterbound release staging directory through gh."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
from urllib.parse import urlencode


DISTRIBUTIONS = (
    "Asterbound-Windows-Client.zip",
    "Asterbound-Windows-Server.zip",
    "Asterbound-Windows-Installer.exe",
    *(
        f"{platform}{suffix}.tar.zst"
        for platform in ("Asterbound-Linux-xclang", "Asterbound-Linux-ARM-xclang")
        for suffix in ("", "-Client", "-Server")
    ),
    "Asterbound-macOS-Silicon.tar.zst",
    "Asterbound-macOS-Silicon-Client.tar.zst",
)
UPDATES = tuple(
    f"Asterbound-update-{platform}.zip{suffix}"
    for platform in (
        "windows-amd64",
        "windows-amd64-combined",
        "linux-amd64",
        "linux-arm64",
        "darwin-arm64",
    )
    for suffix in ("", ".sig")
)
PAYLOADS = frozenset(DISTRIBUTIONS + UPDATES)
MANIFEST = "SHA256SUMS"
VERSION = re.compile(r"(?:0|[1-9][0-9]{0,4})(?:\.(?:0|[1-9][0-9]{0,4})){3}")
SHA = re.compile(r"[0-9a-f]{40}")
UPLOAD_ATTEMPTS = 3


def version_parts(version):
    if not VERSION.fullmatch(version):
        raise ValueError(f"expected a canonical four-part version, got {version!r}")
    parts = tuple(map(int, version.split(".")))
    if max(parts) > 65535:
        raise ValueError(f"version component exceeds 65535 in {version!r}")
    return parts


def verify_staged(directory):
    paths = {path.name: path for path in directory.iterdir()}
    expected = PAYLOADS | {MANIFEST}
    if paths.keys() != expected:
        raise ValueError(
            f"staged file set differs: missing {sorted(expected - paths.keys())!r}; "
            f"unexpected {sorted(paths.keys() - expected)!r}"
        )
    for path in paths.values():
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"staged path is not a regular file: {path.name}")

    raw = paths[MANIFEST].read_bytes()
    expected_digests = {}
    for line in raw.splitlines(keepends=True):
        entry = re.fullmatch(rb"([0-9a-f]{64})  ([A-Za-z0-9_.-]+)\n", line)
        if not entry:
            raise ValueError(f"invalid {MANIFEST} line: {line!r}")
        digest, name = (value.decode("ascii") for value in entry.groups())
        if name not in PAYLOADS or name in expected_digests:
            raise ValueError(f"unexpected or repeated {MANIFEST} entry: {name}")
        expected_digests[name] = "sha256:" + digest
    if expected_digests.keys() != PAYLOADS:
        raise ValueError(
            f"missing {MANIFEST} entries: {sorted(PAYLOADS - expected_digests.keys())!r}"
        )

    for name, digest in expected_digests.items():
        with paths[name].open("rb") as stream:
            actual = "sha256:" + hashlib.file_digest(stream, "sha256").hexdigest()
        if actual != digest:
            raise ValueError(f"staged payload has a {MANIFEST} digest mismatch: {name}")
    expected_digests[MANIFEST] = "sha256:" + hashlib.sha256(raw).hexdigest()
    return expected_digests


class GitHubError(RuntimeError):
    pass


class GitHub:
    def __init__(self, repository):
        if not re.fullmatch(
            r"[A-Za-z0-9-]+/[A-Za-z0-9_.-]+", repository
        ) or repository.split("/")[1] in (".", ".."):
            raise ValueError("GITHUB_REPOSITORY must be an owner/repository name")
        self.repo_path = f"repos/{repository}"

    def request(self, path, method="GET", *, flags=(), missing_ok=False, timeout=60):
        # Only the release-ID upload URL is absolute; all metadata uses the same GitHub repo.
        endpoint = (
            path
            if path.startswith("https://uploads.github.com/")
            else f"{self.repo_path}/{path}"
        )
        command = [
            "gh",
            "api",
            "--hostname",
            "github.com",
            "--method",
            method,
            "-H",
            "Accept: application/vnd.github+json",
            "-H",
            "X-GitHub-Api-Version: 2022-11-28",
            *flags,
            endpoint,
        ]
        if missing_ok:
            command.append("--include")
        try:
            result = subprocess.run(
                command, capture_output=True, text=True, check=False, timeout=timeout
            )
        except subprocess.TimeoutExpired as error:
            raise GitHubError(f"GitHub {method} {path} timed out") from error
        output = result.stdout
        if missing_ok and re.match(r"HTTP/\S+ 404(?:\s|$)", output):
            return None
        if result.returncode:
            raise GitHubError(
                f"GitHub {method} {path} failed: {result.stderr.strip()!r}"
            )
        if missing_ok:
            headers, separator, output = output.partition("\n\n")
            if not separator or not headers.startswith("HTTP/"):
                raise ValueError(f"missing GitHub response headers for {path}")
        if method == "DELETE":
            return None
        payload = json.loads(output)
        if payload is None:
            raise ValueError(f"missing GitHub response payload for {path}")
        return payload

    def pages(self, path):
        pages = self.request(path, flags=("--paginate", "--slurp"))
        if not isinstance(pages, list) or not all(
            isinstance(page, list) for page in pages
        ):
            raise ValueError(f"invalid paginated GitHub response for {path}")
        return (entry for page in pages for entry in page)

    def upload(self, release_id, file):
        url = (
            f"https://uploads.github.com/{self.repo_path}/releases/{release_id}/assets?"
        )
        self.request(
            url + urlencode({"name": file.name}),
            "POST",
            timeout=1800,
            flags=(
                "-H",
                "Content-Type: application/octet-stream",
                "--input",
                str(file),
            ),
        )


def positive_id(obj):
    identifier = obj.get("id")
    if type(identifier) is not int or identifier <= 0:
        raise ValueError("invalid GitHub release or asset ID")
    return identifier


class Release:
    def __init__(self, github, version, sha, directory, expected):
        self.github = github
        self.tag = "v" + version
        self.version = version_parts(version)
        self.sha = sha
        self.directory = directory
        self.expected = expected

    def find(self):
        releases = [
            release
            for release in self.github.pages("releases")
            if release["tag_name"] == self.tag
        ]
        if len(releases) > 1:
            raise ValueError(f"multiple releases use {self.tag}")
        return releases[0] if releases else None

    def require_draft(self, release, release_id=None):
        if release is None or release["tag_name"] != self.tag:
            raise ValueError(f"no matching draft for {self.tag}")
        identifier = positive_id(release)
        if release_id is not None and identifier != release_id:
            raise ValueError(f"release ID for {self.tag} changed")
        if release["draft"] is not True:
            raise ValueError(f"release {self.tag} is already public")
        if (
            release["prerelease"] is not False
            or release["target_commitish"] != self.sha
        ):
            raise ValueError(
                f"conflicting draft for {self.tag}; expected a stable draft targeting {self.sha}"
            )
        return identifier

    def verify_tag_ref(self, *, required=False):
        ref = self.github.request(f"git/ref/tags/{self.tag}", missing_ok=True)
        if ref is None and not required:
            return
        if ref is None or ref["ref"] != f"refs/tags/{self.tag}":
            raise ValueError(f"missing exact tag ref for {self.tag}")
        obj = ref["object"]
        seen = set()
        # Annotated tag refs contain the tag object ID, not the commit ID.
        while obj["type"] == "tag":
            oid = obj["sha"]
            if not SHA.fullmatch(oid) or oid in seen:
                raise ValueError(f"invalid annotated tag chain for {self.tag}")
            seen.add(oid)
            obj = self.github.request(f"git/tags/{oid}")["object"]
        if obj["type"] != "commit" or obj["sha"] != self.sha:
            raise ValueError(f"conflicting tag {self.tag}; expected commit {self.sha}")

    def require_newer_than_latest(self):
        latest = self.github.request("releases/latest", missing_ok=True)
        if latest is None:
            return
        tag = latest["tag_name"]
        if (
            latest["draft"] is not False
            or latest["prerelease"] is not False
            or not tag.startswith("v")
        ):
            raise ValueError(f"Latest does not identify a stable version tag: {tag!r}")
        if self.version <= version_parts(tag[1:]):
            raise ValueError(f"{self.tag} is not newer than Latest {tag}")

    def uploaded(self, asset, name):
        if asset["name"] != name:
            raise ValueError(f"asset ID no longer identifies {name}")
        digest = asset.get("digest")
        if asset["state"] == "uploaded" and digest == self.expected[name]:
            return True
        if asset["state"] == "starter" and digest in (None, ""):
            return False
        raise ValueError(
            f"unexpected state or SHA-256 digest for asset {name}: {asset['state']!r}, {digest!r}"
        )

    def inventory(self, release_id, *, complete=False):
        assets, ids = {}, set()
        for asset in self.github.pages(f"releases/{release_id}/assets"):
            name = asset["name"]
            identifier = positive_id(asset)
            if name not in self.expected or name in assets or identifier in ids:
                raise ValueError(
                    f"unexpected or repeated remote asset: {name!r} (ID {identifier})"
                )
            if not self.uploaded(asset, name) and complete:
                raise ValueError(f"remote asset is not uploaded: {name}")
            assets[name] = asset
            ids.add(identifier)
        if complete and assets.keys() != self.expected.keys():
            raise ValueError(
                f"missing remote assets: {sorted(self.expected.keys() - assets.keys())!r}"
            )
        return assets

    def upload_missing(self, release_id):
        assets = self.inventory(release_id)
        for name in sorted(self.expected):
            for attempt in range(1, UPLOAD_ATTEMPTS + 1):
                asset = assets.get(name)
                if asset is not None and self.uploaded(asset, name):
                    break
                self.require_draft(
                    self.github.request(f"releases/{release_id}"), release_id
                )
                if asset is not None:
                    asset_id = positive_id(asset)
                    # Recheck the starter on the release's asset list just before removal.
                    assets = self.inventory(release_id)
                    current = assets.get(name)
                    if current is not None:
                        if self.uploaded(current, name):
                            break
                        if positive_id(current) != asset_id:
                            raise ValueError(
                                f"interrupted upload ID changed for {name}"
                            )
                        print(
                            f"Removing interrupted upload for {name} (asset {asset_id})",
                            flush=True,
                        )
                        self.github.request(f"releases/assets/{asset_id}", "DELETE")

                print(
                    f"Uploading {name} (attempt {attempt}/{UPLOAD_ATTEMPTS})",
                    flush=True,
                )
                failure = None
                try:
                    self.github.upload(release_id, self.directory / name)
                except GitHubError as error:
                    failure = error
                # A failed upload can already be complete or have left a starter asset.
                # Only retry after examining the actual draft inventory again.
                assets = self.inventory(release_id)
                asset = assets.get(name)
                if asset is not None and self.uploaded(asset, name):
                    break
                if failure is None:
                    raise ValueError(
                        f"upload reported success but {name} was not verified in the draft"
                    )
                if attempt == UPLOAD_ATTEMPTS:
                    raise failure
                print(
                    f"{failure}; draft does not yet contain a verified {name}",
                    flush=True,
                )

    def require_public(self, release, release_id):
        if (
            positive_id(release) != release_id
            or release["tag_name"] != self.tag
            or release["draft"] is not False
            or release["prerelease"] is not False
        ):
            raise ValueError(
                f"expected {self.tag} (release {release_id}) to be published as stable"
            )

    def publish(self):
        draft = self.find()
        release_id = self.require_draft(draft) if draft is not None else None
        self.verify_tag_ref()
        self.require_newer_than_latest()
        if release_id is None:
            draft = self.github.request(
                "releases",
                "POST",
                flags=(
                    "-f",
                    f"tag_name={self.tag}",
                    "-f",
                    f"target_commitish={self.sha}",
                    "-F",
                    "draft=true",
                    "-F",
                    "prerelease=false",
                    "-F",
                    "generate_release_notes=true",
                ),
            )
            release_id = self.require_draft(draft)
        print(f"Using draft {self.tag} (release {release_id})", flush=True)

        self.upload_missing(release_id)
        self.inventory(release_id, complete=True)
        self.require_draft(self.find(), release_id)
        self.verify_tag_ref()
        self.require_newer_than_latest()
        # Patch only publication state, leaving custom title and notes intact.
        published = self.github.request(
            f"releases/{release_id}",
            "PATCH",
            flags=("-F", "draft=false", "-f", "make_latest=true"),
        )
        self.require_public(published, release_id)
        latest = self.github.request("releases/latest")
        self.require_public(latest, release_id)
        self.verify_tag_ref(required=True)
        self.inventory(release_id, complete=True)
        print(
            f"Verified {self.tag} is Latest at {self.sha} with {len(self.expected)} assets",
            flush=True,
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version")
    parser.add_argument("sha")
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()
    if not SHA.fullmatch(args.sha):
        parser.error("expected the full lowercase 40-hex source commit SHA")
    if not os.environ.get("GH_TOKEN"):
        parser.error("GH_TOKEN is required")
    try:
        version_parts(args.version)
        github = GitHub(os.environ.get("GITHUB_REPOSITORY", ""))
        directory = args.output_dir.resolve(strict=True)
        expected = verify_staged(directory)
        Release(github, args.version, args.sha, directory, expected).publish()
    except (
        GitHubError,
        OSError,
        ValueError,
        KeyError,
        TypeError,
        AttributeError,
    ) as error:
        parser.exit(1, f"Release failed: {error}\n")


if __name__ == "__main__":
    main()
