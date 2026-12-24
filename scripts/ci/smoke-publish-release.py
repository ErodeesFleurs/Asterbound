#!/usr/bin/env python3
"""Exercise release publisher gates without GitHub credentials or network access."""

import hashlib
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from runpy import run_path
from tempfile import TemporaryDirectory

publisher = run_path(str(Path(__file__).with_name("publish-release.py")))
Release = publisher["Release"]
GitHubError = publisher["GitHubError"]
SHA = "a" * 40
TAG = "v0.10.0.0"
ARCHIVE = "archive.zip"
MANIFEST = "SHA256SUMS"
DIGESTS = {ARCHIVE: "sha256:" + "b" * 64, MANIFEST: "sha256:" + "c" * 64}


def draft(**overrides):
    return {
        "id": 42,
        "tag_name": TAG,
        "target_commitish": SHA,
        "draft": True,
        "prerelease": False,
        "body": "Maintainer's notes",
        **overrides,
    }


def asset(identifier, name, state="uploaded", digest=None):
    return {
        "id": identifier,
        "name": name,
        "state": state,
        "digest": DIGESTS[name] if state == "uploaded" and digest is None else digest,
    }


def tag_ref(sha=SHA, kind="commit"):
    return {"ref": f"refs/tags/{TAG}", "object": {"type": kind, "sha": sha}}


class ReleaseFixture:
    def __init__(self, release=None):
        self.release = release
        self.ref = None
        self.latest = draft(tag_name="v0.9.0.0", draft=False)
        self.assets = {}
        self.writes = []
        self.upload_outcomes = []
        self.latest_at_publish = None
        self.latest_requests = 0

    def pages(self, path):
        if path == "releases":
            return [self.release] if self.release is not None else []
        if path == "releases/42/assets":
            return list(self.assets.values())
        raise AssertionError(path)

    def request(self, path, method="GET", *, flags=(), missing_ok=False):
        if method == "GET":
            if path == "releases/latest":
                self.latest_requests += 1
                if self.latest_at_publish and self.latest_requests == 2:
                    return self.latest_at_publish
                return self.latest
            if path == f"git/ref/tags/{TAG}":
                return self.ref
            if path == "git/tags/" + "d" * 40:
                return {"object": tag_ref()["object"]}
            if path == "releases/42":
                return self.release
        self.writes.append((method, path, flags))
        if (method, path) == ("POST", "releases"):
            self.release = draft(body="Generated notes")
            return self.release
        if method == "DELETE":
            identifier = int(path.removeprefix("releases/assets/"))
            (name,) = (
                name for name, item in self.assets.items() if item["id"] == identifier
            )
            del self.assets[name]
            return None
        if (method, path) == ("PATCH", "releases/42"):
            if self.release is None:
                raise AssertionError("Cannot publish a missing release")
            self.release["draft"] = False
            self.latest = self.release
            self.ref = self.ref or tag_ref()
            return self.release
        raise AssertionError((method, path, missing_ok))

    def upload(self, release_id, path):
        if release_id != 42 or path.name in self.assets:
            raise AssertionError(f"unexpected upload to release {release_id}: {path}")
        self.writes.append(("UPLOAD", path.name, ()))
        state = self.upload_outcomes.pop(0) if self.upload_outcomes else "ok"
        self.assets[path.name] = asset(
            100 + len(self.writes),
            path.name,
            "starter" if state == "starter" else "uploaded",
        )
        if state != "ok":
            raise GitHubError("interrupted upload")


class PublishTests(unittest.TestCase):
    def publish(self, api):
        with redirect_stdout(StringIO()):
            Release(api, TAG[1:], SHA, Path("staged"), DIGESTS).publish()

    def test_create_and_verify_first_release(self):
        api = ReleaseFixture()
        api.latest = None
        self.publish(api)
        self.assertEqual(
            api.writes[0],
            (
                "POST",
                "releases",
                (
                    "-f",
                    f"tag_name={TAG}",
                    "-f",
                    f"target_commitish={SHA}",
                    "-F",
                    "draft=true",
                    "-F",
                    "prerelease=false",
                    "-F",
                    "generate_release_notes=true",
                ),
            ),
        )
        self.assertEqual(
            api.writes[-1],
            ("PATCH", "releases/42", ("-F", "draft=false", "-f", "make_latest=true")),
        )
        self.assertEqual(api.ref, tag_ref())
        self.assertEqual(api.latest, draft(body="Generated notes", draft=False))
        self.assertEqual(api.latest_requests, 3)

    def test_resume_keeps_uploaded_asset_and_custom_notes(self):
        api = ReleaseFixture(draft())
        api.ref = tag_ref("d" * 40, "tag")
        api.assets[ARCHIVE] = asset(9, ARCHIVE)
        api.assets[MANIFEST] = asset(10, MANIFEST, "starter")
        api.upload_outcomes = ["completed_but_connection_failed"]
        self.publish(api)
        self.assertEqual(
            api.writes,
            [
                ("DELETE", "releases/assets/10", ()),
                ("UPLOAD", MANIFEST, ()),
                (
                    "PATCH",
                    "releases/42",
                    ("-F", "draft=false", "-f", "make_latest=true"),
                ),
            ],
        )
        self.assertEqual(api.latest, draft(draft=False))
        self.assertEqual(api.assets[ARCHIVE]["id"], 9)

    def test_interrupted_upload_is_retried_after_checking_starter(self):
        api = ReleaseFixture(draft())
        api.upload_outcomes = ["starter"]
        self.publish(api)
        self.assertEqual(
            api.writes[:3],
            [
                ("UPLOAD", MANIFEST, ()),
                ("DELETE", "releases/assets/101", ()),
                ("UPLOAD", MANIFEST, ()),
            ],
        )

    def test_preexisting_conflicts_leave_github_untouched(self):
        for release, ref, remote, message in (
            (draft(draft=False), None, {}, "already public"),
            (draft(target_commitish="main"), None, {}, "conflicting draft"),
            (draft(prerelease=True), None, {}, "conflicting draft"),
            (None, tag_ref("d" * 40), {}, "conflicting tag"),
            (
                draft(),
                None,
                {"unknown": asset(9, "unknown", "starter")},
                "unexpected or repeated remote asset",
            ),
            (
                draft(),
                None,
                {ARCHIVE: asset(9, ARCHIVE, digest="sha256:" + "d" * 64)},
                "unexpected state or SHA-256",
            ),
            (
                draft(),
                None,
                {ARCHIVE: asset(9, ARCHIVE, "starter", DIGESTS[ARCHIVE])},
                "unexpected state or SHA-256",
            ),
        ):
            with self.subTest(message=message, release=release, ref=ref, remote=remote):
                api = ReleaseFixture(release)
                api.ref, api.assets = ref, remote
                with self.assertRaisesRegex(ValueError, message):
                    self.publish(api)
                self.assertEqual(api.writes, [])

    def test_latest_version_checked_before_create_and_again_before_publish(self):
        newer = draft(tag_name="v0.10.0.1", draft=False)
        api = ReleaseFixture()
        api.latest = newer
        with self.assertRaisesRegex(ValueError, "not newer than Latest"):
            self.publish(api)
        self.assertEqual(api.writes, [])

        api = ReleaseFixture(draft())
        api.latest_at_publish = newer
        with self.assertRaisesRegex(ValueError, "not newer than Latest"):
            self.publish(api)
        self.assertEqual([method for method, _, _ in api.writes], ["UPLOAD", "UPLOAD"])

    def test_staged_manifest_and_own_digest_are_verified(self):
        with TemporaryDirectory() as tmp:
            directory = Path(tmp)
            rows = []
            for name in sorted(publisher["PAYLOADS"]):
                data = name.encode("ascii")
                (directory / name).write_bytes(data)
                rows.append(f"{hashlib.sha256(data).hexdigest()}  {name}\n")
            manifest = "".join(rows).encode("ascii")
            (directory / MANIFEST).write_bytes(manifest)
            verify = publisher["verify_staged"]
            digests = verify(directory)
            self.assertEqual(len(digests), 22)
            self.assertEqual(
                digests[MANIFEST], "sha256:" + hashlib.sha256(manifest).hexdigest()
            )

            extra = directory / "extra"
            extra.touch()
            with self.assertRaisesRegex(ValueError, "unexpected.*extra"):
                verify(directory)
            extra.unlink()

            payload = directory / "Asterbound-Windows-Client.zip"
            payload.write_text("changed")
            with self.assertRaisesRegex(ValueError, "digest mismatch"):
                verify(directory)


if __name__ == "__main__":
    unittest.main()
