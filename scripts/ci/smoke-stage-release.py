"""Exercise the release stager with tiny API fixtures and real Ed25519 signatures."""

import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile
from pathlib import Path

STAGER = Path(__file__).with_name("stage-release.py")
VERSION = "0.1.5.1"
INSTALLER = "Asterbound-Windows-Installer.exe"
RAW = (
    "Asterbound-Windows-Client.zip",
    "Asterbound-Windows-Server.zip",
    "Asterbound-Linux-xclang.tar.zst",
    "Asterbound-Linux-xclang-Client.tar.zst",
    "Asterbound-Linux-xclang-Server.tar.zst",
    "Asterbound-Linux-ARM-xclang.tar.zst",
    "Asterbound-Linux-ARM-xclang-Client.tar.zst",
    "Asterbound-Linux-ARM-xclang-Server.tar.zst",
    "Asterbound-macOS-Silicon.tar.zst",
    "Asterbound-macOS-Silicon-Client.tar.zst",
)
WINDOWS_CLIENT = "Asterbound-update-windows-amd64.zip"
WINDOWS_COMBINED = "Asterbound-update-windows-amd64-combined.zip"
UPDATES = {
    WINDOWS_CLIENT: ("Update-Windows-x64", "windows", "amd64", ["win/asterbound.exe"]),
    WINDOWS_COMBINED: (
        "Update-Windows-x64",
        "windows",
        "amd64",
        ["win/asterbound.exe", "win/asterbound_server.exe"],
    ),
    "Asterbound-update-linux-amd64.zip": (
        "Update-Linux-x86_64",
        "linux",
        "amd64",
        ["linux/asterbound"],
    ),
    "Asterbound-update-linux-arm64.zip": (
        "Update-Linux-arm64",
        "linux",
        "arm64",
        ["linux/asterbound"],
    ),
    "Asterbound-update-darwin-arm64.zip": (
        "Update-macOS-arm64",
        "darwin",
        "arm64",
        [
            "osx/Asterbound.app/Contents/MacOS/asterbound",
            "osx/asterbound_server",
        ],
    ),
}

# Stand in for the two GitHub CLI transports, not for hashing, ZIP parsing or
# signature verification. Refuse any unexpected API route or diagnostic download.
TRANSPORT = """#!/usr/bin/env python3
import os
from pathlib import Path
import re
import sys

fixture = Path(os.environ["STAGE_FIXTURE"])
args = sys.argv[1:]
if Path(sys.argv[0]).name == "gh":
    assert args == ["api", "--hostname", "github.com", "--paginate", "--slurp",
                    "repos/Test/Release/actions/runs/23/artifacts?per_page=100"]
    sys.stdout.buffer.write((fixture / "metadata.json").read_bytes())
else:
    assert args[0] == "--disable" and "--location" in args and "--location-trusted" not in args
    assert "ghs_test" not in " ".join(args)
    assert sys.stdin.read() == 'header = "Authorization: Bearer ghs_test.segment+/=="\\n'
    endpoint = re.fullmatch(r"https://api\\.github\\.com/repos/Test/Release/actions/artifacts/(\\d+)/zip", args[-1])
    sys.stdout.buffer.write((fixture / endpoint[1]).read_bytes())
"""


def zip_bytes(members):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as archive:
        for name, data in members:
            archive.writestr(name, data)
    return buffer.getvalue()


class ReleaseStaging(unittest.TestCase):
    def setUp(self):
        workspace = tempfile.TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        self.root = Path(workspace.name)
        self.output = self.root / "output"
        tools = self.root / "bin"
        tools.mkdir()
        for tool in ("gh", "curl"):
            path = tools / tool
            path.write_text(TRANSPORT, encoding="ascii")
            path.chmod(0o755)
        self.key = self.root / "signing.pem"
        subprocess.run(
            ["openssl", "genpkey", "-algorithm", "ED25519", "-out", self.key],
            check=True,
        )
        public = subprocess.check_output(
            ["openssl", "pkey", "-in", self.key, "-pubout", "-outform", "DER"]
        )
        self.env = {
            **os.environ,
            "PATH": f"{tools}{os.pathsep}{os.environ['PATH']}",
            "GITHUB_REPOSITORY": "Test/Release",
            "GH_TOKEN": "ghs_test.segment+/==",
            "STAGE_FIXTURE": str(self.root),
            "ASTERBOUND_UPDATE_PUBLIC_KEY": public[-32:].hex(),
        }
        self.assets = {name: name.encode() for name in RAW}
        self.assets[RAW[0]] = zip_bytes([("do-not-unwrap", b"raw Windows ZIP")])
        self.assets[RAW[2]] = b"\x28\xb5\x2f\xfd" + b"x" * (1 << 20)
        self.assets[INSTALLER] = b"MZbytes"
        self.wrappers = {
            "Asterbound-Windows-Installer": [(INSTALLER, self.assets[INSTALLER])]
        }
        self.signatures = {}
        for name in UPDATES:
            self.make_update(name)

    def make_update(self, name, version=VERSION, arch=None, files=None):
        group, system, original_arch, original_files = UPDATES[name]
        files = original_files if files is None else files
        manifest = json.dumps(
            {
                "version": version,
                "os": system,
                "arch": arch or original_arch,
                "files": files,
            }
        )
        archive = zip_bytes(
            [("update.json", manifest), *((file, b"test content") for file in files)]
        )
        self.assets[name] = archive
        members = [
            (other_name, data)
            for other_name, data in self.wrappers.get(group, [])
            if other_name != name
        ]
        self.wrappers[group] = [*members, (name, archive)]
        self.signatures[name] = self.sign(hashlib.sha256(archive).digest()).hex()

    def sign(self, message):
        digest = self.root / "digest"
        digest.write_bytes(message)
        return subprocess.check_output(
            ["openssl", "pkeyutl", "-sign", "-inkey", self.key, "-rawin", "-in", digest]
        )

    def metadata(self):
        artifacts = {name: self.assets[name] for name in RAW}
        artifacts.update(
            {name: zip_bytes(members) for name, members in self.wrappers.items()}
        )
        metadata = [
            {"id": 99, "name": "Test-Diagnostics-linux-release", "expired": True}
        ]
        for index, (name, raw) in enumerate(artifacts.items(), 1):
            (self.root / str(index)).write_bytes(raw)
            metadata.append(
                {
                    "id": index,
                    "name": name,
                    "size_in_bytes": len(raw),
                    "expired": False,
                    "digest": "sha256:" + hashlib.sha256(raw).hexdigest(),
                }
            )
        return metadata

    def run_stage(self, metadata, signatures=None):
        # Required artifacts on both pages test --paginate/--slurp handling.
        (self.root / "metadata.json").write_text(
            json.dumps(
                [
                    {"artifacts": metadata[:10]},
                    {"artifacts": metadata[10:]},
                ]
            ),
            encoding="ascii",
        )
        return subprocess.run(
            [sys.executable, STAGER, "23", VERSION, self.output],
            check=False,
            capture_output=True,
            text=True,
            env={
                **self.env,
                "RELEASE_SIGNATURES": signatures or json.dumps(self.signatures),
            },
        )

    def reject(self, metadata, error, signatures=None):
        result = self.run_stage(metadata, signatures)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn(error, result.stderr)
        self.assertFalse(self.output.exists())
        self.assertEqual(list(self.root.glob(".stage-release-*")), [])

    def test_stages_exact_unchanged_files_and_sorted_sums(self):
        self.output.mkdir()
        result = self.run_stage(self.metadata())
        self.assertEqual(result.returncode, 0, result.stderr)
        expected = {
            **self.assets,
            **{
                name + ".sig": bytes.fromhex(sig)
                for name, sig in self.signatures.items()
            },
        }
        self.assertEqual(len(expected), 21)
        self.assertEqual(
            {path.name for path in self.output.iterdir()}, {"SHA256SUMS", *expected}
        )
        for name, raw in expected.items():
            self.assertEqual((self.output / name).read_bytes(), raw, name)
        sums = "".join(
            f"{hashlib.sha256(expected[name]).hexdigest()}  {name}\n"
            for name in sorted(expected)
        )
        self.assertEqual(
            (self.output / "SHA256SUMS").read_bytes(), sums.encode("ascii")
        )

    def test_requires_exact_artifact_names(self):
        metadata = self.metadata()
        self.reject([*metadata, metadata[-1]], "duplicate artifact")
        metadata[1]["name"] = "Asterbound-Windows-Client"
        self.reject(metadata, "missing artifacts")

    def test_verifies_outer_digest_before_reading_zip(self):
        metadata = self.metadata()
        installer = next(
            item for item in metadata if item["name"] == "Asterbound-Windows-Installer"
        )
        (self.root / str(installer["id"])).write_bytes(
            b"x" * installer["size_in_bytes"]
        )
        self.reject(metadata, "API digest did not match")

    def test_wrapper_rejects_extra_and_duplicate_members(self):
        members = self.wrappers["Asterbound-Windows-Installer"]
        members.append(("../outside", b"unexpected"))
        self.reject(self.metadata(), "unexpected, duplicate or non-regular ZIP members")
        members[-1] = members[0]
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            self.reject(
                self.metadata(), "unexpected, duplicate or non-regular ZIP members"
            )
        self.assertFalse((self.root / "outside").exists())

    def test_disallows_incorrect_signature_input_and_hex_digest_signing(self):
        metadata = self.metadata()
        missing = dict(self.signatures)
        del missing[WINDOWS_CLIENT]
        self.reject(metadata, "must name exactly", json.dumps(missing))
        duplicate = (
            json.dumps(self.signatures)[:-1]
            + f', "{WINDOWS_CLIENT}": "{self.signatures[WINDOWS_CLIENT]}"}}'
        )
        self.reject(metadata, "duplicate JSON field", duplicate)
        self.signatures[WINDOWS_CLIENT] = self.sign(
            hashlib.sha256(self.assets[WINDOWS_CLIENT]).hexdigest().encode()
        ).hex()
        self.reject(metadata, "invalid offline Ed25519 signature")

    def test_authentic_update_still_has_to_match_version_platform_and_layout(self):
        for changes in ({"version": "0.1.5.0"}, {"arch": "arm64"}):
            with self.subTest(changes=changes):
                self.make_update(WINDOWS_COMBINED, **changes)
                self.reject(self.metadata(), "version or platform does not match")
        self.make_update(WINDOWS_COMBINED, files=["win/asterbound.exe"])
        self.reject(self.metadata(), "does not match client/installer layout")


if __name__ == "__main__":
    unittest.main()
