#!/bin/sh -e

case "${1:-$(uname -m)}" in
  x86_64) arch=x86_64 ;;
  arm64|aarch64) arch=arm64 ;;
  *) echo "Unsupported Linux distribution architecture" >&2; exit 1 ;;
esac

cmake -P cmake/AsterboundVersion.cmake

mkdir client_distribution
mkdir client_distribution/assets
mkdir client_distribution/assets/user

./dist/asset_packer -c scripts/packing.config assets/asterbound client_distribution/assets/asterbound.pak
./dist/asset_packer -c scripts/packing.config assets/asterbound-compat client_distribution/assets/asterbound-compat.pak
./dist/asset_packer -c scripts/packing.config assets/asterbound-legacy client_distribution/assets/asterbound-legacy.pak

mkdir client_distribution/mods
touch client_distribution/mods/mods_go_here

mkdir client_distribution/linux
cp \
  dist/OPENSOURCE.md \
  dist/asterbound \
  dist/btree_repacker \
  dist/asset_packer \
  dist/asset_unpacker \
  dist/dump_versioned_json \
  dist/make_versioned_json \
  scripts/ci/linux/sbinit.config \
  scripts/ci/linux/run-client.sh \
  scripts/steam_appid.txt \
  client_distribution/linux/

mkdir client_distribution/linux/.icon
cp \
  source/client/asterbound.png \
  client_distribution/linux/.icon/

mkdir server_distribution
mkdir server_distribution/assets

mkdir server_distribution/mods
touch server_distribution/mods/mods_go_here

./dist/asset_packer -c scripts/packing.config -s assets/asterbound server_distribution/assets/asterbound.pak
./dist/asset_packer -c scripts/packing.config -s assets/asterbound-compat server_distribution/assets/asterbound-compat.pak
./dist/asset_packer -c scripts/packing.config -s assets/asterbound-legacy server_distribution/assets/asterbound-legacy.pak

mkdir server_distribution/linux

cp \
  dist/OPENSOURCE.md \
  dist/asterbound_server \
  dist/btree_repacker \
  scripts/ci/linux/run-server.sh \
  scripts/ci/linux/sbinit.config \
  scripts/steam_appid.txt \
  server_distribution/linux/

# Published updaters require both paths in the signed ZIP even on ARM64.
if [ "$arch" = x86_64 ] || [ -n "${ASTERBOUND_UPDATE_PUBLIC_KEY:-}" ]; then
  cp lib/linux/libdiscord_game_sdk.so lib/linux/libsteam_api.so client_distribution/linux/
fi
python3 scripts/ci/package-updater.py client_distribution
if [ "$arch" = arm64 ] && [ -n "${ASTERBOUND_UPDATE_PUBLIC_KEY:-}" ]; then
  rm client_distribution/linux/libdiscord_game_sdk.so client_distribution/linux/libsteam_api.so
fi
bash scripts/ci/archive.sh client.tar.zst client_distribution
bash scripts/ci/archive.sh server.tar.zst server_distribution
