#!/usr/bin/env sh
# Stage the PBR demo resources into the HAP's rawfile/ directory.
#
# hvigor only packages files under harmony/entry/src/main/resources/rawfile/,
# so the subset of <repo>/assets used by OsgVerseRenderer.cpp (all shaders, the
# Sponza model and the sunset skybox) must be copied there before building the
# HAP. rawfile/assets is generated and not tracked in git; run this script
# after updating assets/ and before `hvigorw ... assembleHap`.
#
# Works in Git Bash, Linux and macOS shells.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
SRC="$ROOT_DIR/assets"
DST="$SCRIPT_DIR/entry/src/main/resources/rawfile/assets"

if [ ! -d "$SRC/shaders" ] || [ ! -d "$SRC/models/Sponza" ]; then
    echo "assets/ not found under $ROOT_DIR" >&2
    exit 1
fi

mkdir -p "$DST/models" "$DST/skyboxes"

# Mirror (replace) the two directories so stale files never linger in the HAP.
rm -rf "$DST/shaders" "$DST/models/Sponza"
cp -R "$SRC/shaders" "$DST/shaders"
cp -R "$SRC/models/Sponza" "$DST/models/Sponza"

cp -f "$SRC/skyboxes/sunset.png" "$SRC/skyboxes/sunset.ibl.rseq" "$DST/skyboxes/"

echo "Synced HarmonyOS rawfile assets to $DST"
