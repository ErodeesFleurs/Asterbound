# Packaging and releasing Asterbound

[Project overview](../README.md) · [Build](building.md) · [Tests](testing.md) · [Player updates and recovery](../README.md#updates-and-recovery)

Use the repository root for these commands. A local build, a distribution and a
published update are separate outputs. Publication uses an existing successful
Build; it neither bumps versions nor rebuilds binaries.

## Packaging and version metadata

[version.json](../version.json) is the source of truth. A product release does
not require a protocol or asset version change.

| Field | Consumers and constraints |
| --- | --- |
| `version` | Product, installer and platform resources. Four decimal components in `0..65535`, no leading zeros except `0` itself. |
| `assetVersion` | Both bundled asset sources and packs. The engine requires the matching `asterbound_base` version. |
| `starboundVersion` | Base-game compatibility identifier, not the product or [wire version](modding.md#asterbound-compatibility-identity). |

For macOS each component must fit `0..99`. `a.b.c.d` becomes [short version](https://developer.apple.com/documentation/bundleresources/information-property-list/cfbundleshortversionstring)
`a.b.c` and [build version](https://developer.apple.com/documentation/bundleresources/information-property-list/cfbundleversion)
`(a*100+b).c.d` with a positive first component. `CFBundleGetInfoString` retains all four.

Edit versions in `version.json`. Synchronize both checked-in `_metadata` files
when changing `assetVersion`, then check without writing:

```sh
cmake -DASTERBOUND_SYNC_ASSET_VERSIONS=ON -P cmake/AsterboundVersion.cmake
cmake -P cmake/AsterboundVersion.cmake
```

The sync command preserves formatting and rejects ambiguous fields. Automatic
patching accepts letters, digits, `.`, `_`, `+` and `-`; check other formats
manually. Configuration, CI and assembly reject stale metadata. The legacy
marker has its own version. `STAR_SOURCE_IDENTIFIER` and `STAR_ARCHITECTURE`
override displayed revision and target, not compatibility identifiers.

### Assemble a distribution

Use the [Linux](../scripts/ci/linux/assemble.sh), [Windows](../scripts/ci/windows/assemble.bat)
or [macOS](../scripts/ci/macos/assemble.sh) assembly script with the environment
and working directory from the [Build workflow](../.github/workflows/build.yml).
Native output is in `dist/`. Include the matching boot configuration, bundled
packs, platform libraries and [third-party notices](OPENSOURCE.md). Never ship
commercial `packed.pak`, saves or local mods.

Linux ARM64 client tarballs omit the x86-64 Steam and Discord libraries.
The signed update ZIP retains both entries for older updaters. Current ARM64
updaters skip them and leave any previously installed copies untouched.

Keep Windows client and server PDBs with their matching executables. Test the
client ZIP, server ZIP and installer layouts separately. Steam-enabled macOS
tests need `libsteam_api.dylib` beside the executable. Validate each platform
on its native runner; Linux cross-builds do not establish native operation.

## Publishing signed client updates

### Establish trust once

The first installation needs an updater built with the trusted public key.
An old client cannot bootstrap trust from the release page. **Never put the
private key in Git, Actions, artifacts or the game.** On an offline signing
machine with OpenSSL and the [required Go toolchain](../scripts/updater/go.mod),
generate a key only for a new release channel and back it up securely:

```sh
umask 077
openssl genpkey -algorithm ED25519 -out /secure/release.pem
openssl pkey -in /secure/release.pem -pubout -out /secure/release-public.pem
go -C scripts/updater run ./cmd/release public-key /secure/release-public.pem
```

Set the repository Actions **variable** `ASTERBOUND_UPDATE_PUBLIC_KEY` to the
printed 64 hex digits. Local assembly uses the same environment variable.
Without it, normal distributions can build without the helper. Nix stays
package-managed. Rotation requires a transition payload signed by the old key;
clients that miss it need a trusted manual reinstall.

### Run a stable release

1. Commit the intended version and synchronized metadata on `main`. Wait for
   a successful all-platform **Build** on that exact commit. Use the numeric
   run ID from its Actions URL. If `main` moves, obtain a new full Build and
   signatures. Never sign unreviewed PR artifacts.
2. On a connected machine, set `RUN_ID` and `VERSION` (four components, no `v`).
   Download the four wrappers into a fresh directory:

   ```sh
   gh run download "$RUN_ID" --pattern 'Update-*' --dir update-artifacts
   ```

   Verify the source commit, artifact digests and payload versions before
   transferring the five inner ZIPs unchanged to the signer: Windows amd64
   client and combined installer, Linux amd64 and arm64, and macOS arm64.
3. Sign each ZIP offline. For example:

   ```sh
   go -C scripts/updater run ./cmd/release sign /secure/release.pem /absolute/path/to/Asterbound-update-linux-amd64.zip
   ```

   The adjacent `.zip.sig` is the raw Ed25519 signature of the ZIP's **binary**
   SHA-256 digest. Do not recompress the ZIP or sign a hexadecimal string.
4. Return only the five `.zip.sig` files to a fresh `signatures/` directory on
   the connected machine. Prepare the public input and dispatch [Publish release](../.github/workflows/release.yml):

   ```sh
   python3 -c 'import json,pathlib; print(json.dumps({f.stem: f.read_bytes().hex() for f in pathlib.Path("signatures").glob("*.zip.sig")}))' > signatures.json
   gh workflow run release.yml --ref main -f version="$VERSION" -f build_run_id="$RUN_ID" -F signatures=@signatures.json
   ```

   The Actions form accepts the same version, Build ID and JSON contents.
   No signing secret or personal access token is needed in the workflow.
5. Check the [Build provenance](../scripts/ci/check-release-build.py), [staging](../scripts/ci/stage-release.py)
   and [publication](../scripts/ci/publish-release.py) jobs. Confirm Latest is
   `v<VERSION>` at the intended commit, not a draft or prerelease. Verify the
   complete uploaded inventory, including distributions, installer, five update
   ZIPs and signatures, and `SHA256SUMS`.

The workflow verifies signatures and remote inventory before publishing. If
upload stops, use **Re-run failed jobs** on the same run to resume its matching
draft. Do not upload, delete or replace draft assets concurrently.
