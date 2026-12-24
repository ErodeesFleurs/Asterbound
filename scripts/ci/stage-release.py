"""Stage distribution files and offline-signed updates from a verified Build run."""

import argparse
import hashlib
import json
import os
import re
import stat
import subprocess
import tempfile
import zipfile
from pathlib import Path

# upload-artifact with archive: false uses the source basename, including its
# extension, as the API name. The /zip download route still returns raw bytes.
RAW_ARTIFACTS = (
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
UPDATE_TARGETS = {
    "Update-Windows-x64": (("windows", "amd64", False), ("windows", "amd64", True)),
    "Update-Linux-x86_64": (("linux", "amd64", False),),
    "Update-Linux-arm64": (("linux", "arm64", False),),
    "Update-macOS-arm64": (("darwin", "arm64", False),),
}


def update_name(system, arch, combined):
    return f"Asterbound-update-{system}-{arch}{'-combined' if combined else ''}.zip"


WRAPPERS = {
    "Asterbound-Windows-Installer": ("Asterbound-Windows-Installer.exe",),
    **{
        artifact: tuple(update_name(*target) for target in targets)
        for artifact, targets in UPDATE_TARGETS.items()
    },
}
UPDATE_FILES = {
    update_name(*target): target
    for targets in UPDATE_TARGETS.values()
    for target in targets
}
ARTIFACT_NAMES = {*RAW_ARTIFACTS, *WRAPPERS}
CLIENT_PATH = {
    "windows": "win/asterbound.exe",
    "linux": "linux/asterbound",
    "darwin": "osx/Asterbound.app/Contents/MacOS/asterbound",
}
SERVER_PATH = {
    "windows": "win/asterbound_server.exe",
    "linux": "linux/asterbound_server",
    "darwin": "osx/asterbound_server",
}
# Update limits in scripts/updater/internal/release/release.go.
MAX_UPDATE = 1 << 30
MAX_MANIFEST = 16 << 10


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("duplicate JSON field")
        result[key] = value
    return result


def signing_inputs():
    public_key = os.environ.get("ASTERBOUND_UPDATE_PUBLIC_KEY", "")
    if not re.fullmatch(r"[0-9A-Fa-f]{64}", public_key):
        raise ValueError("ASTERBOUND_UPDATE_PUBLIC_KEY must be 64 hex digits")
    signatures = json.loads(
        os.environ.get("RELEASE_SIGNATURES", ""), object_pairs_hook=unique_object
    )
    if not isinstance(signatures, dict) or signatures.keys() != UPDATE_FILES.keys():
        raise ValueError("RELEASE_SIGNATURES must name exactly the five update ZIPs")
    for name, signature in signatures.items():
        if not isinstance(signature, str) or not re.fullmatch(
            r"[0-9A-Fa-f]{128}", signature
        ):
            raise ValueError(f"RELEASE_SIGNATURES: expected 128 hex digits for {name}")
    # RFC 8410 Ed25519 SubjectPublicKeyInfo prefix: OID 1.3.101.112 and
    # a 32-byte BIT STRING with no unused bits.
    return bytes.fromhex("302a300506032b6570032100" + public_key), {
        name: bytes.fromhex(signature) for name, signature in signatures.items()
    }


def list_artifacts(repo, run_id):
    endpoint = f"repos/{repo}/actions/runs/{run_id}/artifacts?per_page=100"
    pages = json.loads(
        subprocess.check_output(
            [
                "gh",
                "api",
                "--hostname",
                "github.com",
                "--paginate",
                "--slurp",
                endpoint,
            ]
        )
    )
    selected = {}
    ids = set()
    for page in pages:
        for item in page["artifacts"]:
            name = item["name"]
            if name not in ARTIFACT_NAMES:
                continue
            if name in selected:
                raise ValueError(f"duplicate artifact in Build run {run_id}: {name}")
            artifact_id, size, digest = (
                item.get("id"),
                item.get("size_in_bytes"),
                item.get("digest"),
            )
            if (
                item.get("expired") is not False
                or type(artifact_id) is not int
                or artifact_id <= 0
                or artifact_id in ids
                or type(size) is not int
                or size <= 0
                or not isinstance(digest, str)
                or not re.fullmatch(r"sha256:[0-9a-f]{64}", digest)
            ):
                raise ValueError(
                    f"invalid metadata or expired artifact in Build run {run_id}: {name}"
                )
            ids.add(artifact_id)
            selected[name] = artifact_id, size, bytes.fromhex(digest[7:])
    missing = ARTIFACT_NAMES - selected.keys()
    if missing:
        raise ValueError(
            f"missing artifacts in Build run {run_id}: {', '.join(sorted(missing))}"
        )
    return selected


def copy_and_hash(source, target, size, name):
    digest = hashlib.sha256()
    with target.open("xb") as out:
        while chunk := source.read(min(1 << 20, size + 1)):
            size -= len(chunk)
            if size < 0:
                raise ValueError(f"more bytes than expected for {name}")
            digest.update(chunk)
            out.write(chunk)
    if size != 0:
        raise ValueError(f"fewer bytes than expected for {name}")
    return digest.digest()


def download(repo, token, name, metadata, target):
    artifact_id, size, expected = metadata
    # curl's normal --location never forwards Authorization to a different
    # origin. Disable curlrc and keep the bearer out of argv and both URLs.
    command = [
        "curl",
        "--disable",
        "--silent",
        "--show-error",
        "--fail",
        "--location",
        "--proto",
        "=https",
        "--proto-redir",
        "=https",
        "--connect-timeout",
        "30",
        "--config",
        "-",
        f"https://api.github.com/repos/{repo}/actions/artifacts/{artifact_id}/zip",
    ]
    with subprocess.Popen(
        command, stdin=subprocess.PIPE, stdout=subprocess.PIPE
    ) as request:
        try:
            assert request.stdin is not None and request.stdout is not None
            with request.stdin as config:
                config.write(
                    f'header = "Authorization: Bearer {token}"\n'.encode("ascii")
                )
            digest = copy_and_hash(request.stdout, target, size, name)
            if request.wait() != 0 or digest != expected:
                raise ValueError(
                    f"artifact download failed or API digest did not match: {name}"
                )
        finally:
            if request.poll() is None:
                request.kill()
    return digest


def is_regular(entry):
    return (
        entry.orig_filename == entry.filename
        and not entry.is_dir()
        and not entry.external_attr & 0x10
        and stat.S_IFMT(entry.external_attr >> 16) in (0, stat.S_IFREG)
        and not entry.flag_bits & 1
        and entry.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED)
        and entry.file_size > 0
    )


def exact_entries(archive, names, label):
    entries = archive.infolist()
    if (
        len(entries) != len(names)
        or {entry.filename for entry in entries} != set(names)
        or not all(is_regular(entry) for entry in entries)
    ):
        raise ValueError(f"unexpected, duplicate or non-regular ZIP members in {label}")


def check_update_manifest(path, version, target):
    system, arch, combined = target
    with zipfile.ZipFile(path) as archive:
        entry = archive.getinfo("update.json")
        if not is_regular(entry) or entry.file_size > MAX_MANIFEST:
            raise ValueError(f"invalid update.json in {path.name}")
        manifest = json.loads(archive.read(entry), object_pairs_hook=unique_object)
        if (
            not isinstance(manifest, dict)
            or manifest.keys() != {"version", "os", "arch", "files"}
            or (manifest["version"], manifest["os"], manifest["arch"])
            != (version, system, arch)
        ):
            raise ValueError(
                f"update manifest version or platform does not match: {path.name}"
            )
        files = manifest["files"]
        if not isinstance(files, list) or not all(
            isinstance(name, str)
            and "\\" not in name
            and not {"", ".", ".."}.intersection(name.split("/"))
            for name in files
        ):
            raise ValueError(f"invalid manifest file list: {path.name}")
        paths = set(files)
        # The format has no combined flag; Windows installer payloads carry
        # the server executable, unlike the Windows standalone client payload.
        if (
            len(paths) != len(files)
            or "update.json" in paths
            or CLIENT_PATH[system] not in paths
            or (SERVER_PATH[system] in paths) != (combined or system == "darwin")
        ):
            raise ValueError(
                f"update manifest file list does not match client/installer layout: {path.name}"
            )
        exact_entries(archive, paths | {"update.json"}, path.name)


def verify_signature(name, signature_path, digest, key_path, digest_path):
    digest_path.write_bytes(digest)
    result = subprocess.run(
        [
            "openssl",
            "pkeyutl",
            "-verify",
            "-pubin",
            "-keyform",
            "DER",
            "-inkey",
            str(key_path),
            "-rawin",
            "-in",
            str(digest_path),
            "-sigfile",
            str(signature_path),
        ],
        check=False,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if result.returncode != 0:
        raise ValueError(f"invalid offline Ed25519 signature: {name}")


def stage(repo, token, run_id, version, output):
    key, signatures = signing_inputs()
    if output.is_symlink() or (
        output.exists() and (not output.is_dir() or any(output.iterdir()))
    ):
        raise ValueError("OUTPUT_DIR must be absent or an empty directory")
    artifacts = list_artifacts(repo, run_id)
    output.parent.mkdir(parents=True, exist_ok=True)
    # Stage on the same filesystem for an atomic final rename. Keep one
    # wrapper at a time and process wrappers before retaining raw artifacts.
    with tempfile.TemporaryDirectory(
        prefix=".stage-release-", dir=output.parent
    ) as tmp:
        work = Path(tmp)
        staged = work / "assets"
        staged.mkdir()
        wrapper = work / "artifact.zip"
        key_path = work / "public.der"
        digest_path = work / "digest"
        key_path.write_bytes(key)
        hashes = {}
        for artifact, names in WRAPPERS.items():
            print(f"Staging {artifact}", flush=True)
            download(repo, token, artifact, artifacts[artifact], wrapper)
            with zipfile.ZipFile(wrapper) as archive:
                exact_entries(archive, names, artifact)
                for name in names:
                    entry = archive.getinfo(name)
                    if name in UPDATE_FILES and entry.file_size > MAX_UPDATE:
                        raise ValueError(
                            f"update ZIP exceeds the updater's size limit: {name}"
                        )
                    with archive.open(entry) as source:
                        hashes[name] = copy_and_hash(
                            source, staged / name, entry.file_size, name
                        )
            wrapper.unlink()
            for name in names:
                if name in UPDATE_FILES:
                    sig_name = name + ".sig"
                    signature_path = staged / sig_name
                    signature_path.write_bytes(signatures[name])
                    verify_signature(
                        name, signature_path, hashes[name], key_path, digest_path
                    )
                    check_update_manifest(staged / name, version, UPDATE_FILES[name])
                    hashes[sig_name] = hashlib.sha256(signatures[name]).digest()
        for name in RAW_ARTIFACTS:
            print(f"Staging {name}", flush=True)
            hashes[name] = download(repo, token, name, artifacts[name], staged / name)
        (staged / "SHA256SUMS").write_text(
            "".join(f"{hashes[name].hex()}  {name}\n" for name in sorted(hashes)),
            encoding="ascii",
        )
        staged.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_id")
    parser.add_argument("version")
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()
    repo = os.environ.get("GITHUB_REPOSITORY", "")
    token = os.environ.get("GH_TOKEN", "")
    # RFC 6750 bearer credentials can include periods and base64 padding.
    if not re.fullmatch(r"[A-Za-z0-9_-]+/[A-Za-z0-9_.-]+", repo) or not re.fullmatch(
        r"[A-Za-z0-9._~+/-]+=*", token
    ):
        parser.error("valid GITHUB_REPOSITORY and GH_TOKEN are required")
    if not re.fullmatch(r"[1-9][0-9]*", args.run_id):
        parser.error("RUN_ID must be a positive decimal number")
    component = r"(?:0|[1-9][0-9]{0,4})"
    if not re.fullmatch(rf"{component}(?:\.{component}){{3}}", args.version) or any(
        int(part) > 65535 for part in args.version.split(".")
    ):
        parser.error("VERSION must have four canonical decimal uint16 components")
    try:
        stage(repo, token, args.run_id, args.version, args.output_dir)
    except (
        KeyError,
        OSError,
        ValueError,
        zipfile.BadZipFile,
        subprocess.CalledProcessError,
    ) as error:
        parser.exit(1, f"Release staging failed: {error}\n")


if __name__ == "__main__":
    main()
