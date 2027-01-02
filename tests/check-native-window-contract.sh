#!/bin/sh
set -eu
# 非表示のテストウィンドウ、専用pasteboardのみ。標準ファイルパネルは表示しない。
if [ "$(uname -s)" != Darwin ]; then echo "Native Cocoa window contract NOT RUN"; exit 77; fi
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${HAJIMU_INCLUDE:?Set the pinned Hajimu SDK include directory}"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
if [ "${WINDOW_SANITIZE:-0}" = 1 ]; then
    set -- -fsanitize=address,undefined -fno-omit-frame-pointer -gline-tables-only
else
    set --
fi
cd "$ROOT"
cc "$@" -O1 -fobjc-arc -DHJP_TEST_HIDDEN_NATIVE -DGL_SILENCE_DEPRECATION -Isrc \
 tests/test_native_window_contract.m -framework Cocoa -framework OpenGL -framework CoreText \
 -framework CoreGraphics -framework ImageIO -framework ApplicationServices -o "$TMP/native"
"$TMP/native"
cc "$@" -O1 -fobjc-arc -DHJP_TEST_HIDDEN_NATIVE -DHJP_TEST_NATIVE_QUEUE -DGL_SILENCE_DEPRECATION \
 -Isrc -I"$HAJIMU_INCLUDE" tests/test_window_delivery.c src/hjp_render.c src/hjp_vnode.c \
 src/hjp_frame.c src/hjp_hotreload.c src/hjp_devtools.c src/hjp_unicode.c src/hjp_platform_macos.m \
 -framework Cocoa -framework OpenGL -framework CoreText -framework CoreGraphics -framework ImageIO \
 -lpthread -o "$TMP/delivery"
"$TMP/delivery"

cc "$@" -O1 -fobjc-arc -DHJP_TEST_HIDDEN_NATIVE -DHJP_TEST_NATIVE_QUEUE -DGL_SILENCE_DEPRECATION \
 -Isrc -I"$HAJIMU_INCLUDE" tests/test_ax_structure.c src/hjp_render.c src/hjp_vnode.c \
 src/hjp_frame.c src/hjp_hotreload.c src/hjp_devtools.c src/hjp_unicode.c src/hjp_platform_macos.m \
 -framework Cocoa -framework OpenGL -framework CoreText -framework CoreGraphics -framework ImageIO \
 -lpthread -o "$TMP/ax-draw"
"$TMP/ax-draw"
