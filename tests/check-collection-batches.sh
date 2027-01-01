#!/bin/sh
set -eu
# macOS向けの実C test。GUIウィンドウは非表示、クリップボードは合成値。
if [ "$(uname -s)" != Darwin ]; then
    echo "Native Cocoa/OpenGL collection test NOT RUN on this OS"
    exit 77
fi
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${HAJIMU_INCLUDE:?Specify official Hajimu include directory}"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
if [ "${COLLECTION_SANITIZE:-0}" = 1 ]; then
    set -- -fsanitize=address,undefined -fno-omit-frame-pointer -gline-tables-only
else
    set --
fi
cd "$ROOT"
cc "$@" -O1 -fobjc-arc -DGL_SILENCE_DEPRECATION -I"$ROOT/src" -I"$HAJIMU_INCLUDE" \
    tests/test_collection_batches.c src/hjp_render.c src/hjp_vnode.c src/hjp_frame.c \
    src/hjp_hotreload.c src/hjp_devtools.c src/hjp_unicode.c src/hjp_platform_macos.m \
    -framework Cocoa -framework OpenGL -framework CoreText -framework CoreGraphics \
    -framework ImageIO -lpthread -o "$TMP/collection-tests"
COLLECTION_DRAW="${COLLECTION_DRAW:-1}" "$TMP/collection-tests"
