#!/usr/bin/env sh
# Stage the three demos' resources into the HAP's rawfile/ directory.
#
# hvigor only packages files under harmony/entry/src/main/resources/rawfile/,
# so the subset of <repo>/assets used by the three demos (all shaders, the
# Sponza model, the ContextCapture OSGB tiles, the Gaussian splat model and the
# sunset skybox) must be copied there before building the HAP. Keep the include
# list in sync with android/app/build.gradle's stageDemoAssets task.
# rawfile/assets is generated and not tracked in git; run this script after
# updating assets/ and before `hvigorw ... assembleHap`.
#
# Works in Git Bash, Linux and macOS shells.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
SRC="$ROOT_DIR/assets"
DST="$SCRIPT_DIR/entry/src/main/resources/rawfile/assets"

if [ ! -d "$SRC/shaders" ] || [ ! -d "$SRC/models/Sponza" ] || \
   [ ! -d "$SRC/models/TileData" ] || [ ! -f "$SRC/models/3dgs_parrot.splat" ]; then
    echo "assets/ not found or incomplete under $ROOT_DIR" >&2
    exit 1
fi

mkdir -p "$DST/models" "$DST/skyboxes"

# Mirror (replace) the two directories so stale files never linger in the HAP.
rm -rf "$DST/shaders" "$DST/models/Sponza" "$DST/models/TileData"
cp -R "$SRC/shaders" "$DST/shaders"
cp -R "$SRC/models/Sponza" "$DST/models/Sponza"
cp -R "$SRC/models/TileData" "$DST/models/TileData"

cp -f "$SRC/models/3dgs_parrot.splat" "$DST/models/"
cp -f "$SRC/skyboxes/sunset.png" "$SRC/skyboxes/sunset.ibl.rseq" "$DST/skyboxes/"

echo "Synced HarmonyOS rawfile assets to $DST"
