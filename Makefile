# =============================================================================
# hajimu_gui — はじむ用 GUI パッケージ
# クロスプラットフォーム Makefile (macOS / Linux / Windows MinGW)
# =============================================================================

PLUGIN_NAME = hajimu_gui
SRC_C = src/hajimu_gui.c src/hjp_render.c \
        src/hjp_vnode.c src/hjp_frame.c src/hjp_hotreload.c src/hjp_devtools.c \
        src/hjp_unicode.c
OUT   = $(PLUGIN_NAME).hjp
# CC ?= gcc だと GNU make 組み込みデフォルト(cc)が優先されるため = で上書き
# コマンドラインから make CC=clang のように引き続きオーバーライド可能
CC   = gcc

# OS 判定 ($(OS) は Windows CMD/PowerShell で "Windows_NT" になる)
ifeq ($(OS),Windows_NT)
    DETECTED_OS := Windows
    INSTALL_DIR := $(USERPROFILE)/.hajimu/plugins
else
    DETECTED_OS := $(shell uname -s 2>/dev/null || echo Unknown)
    INSTALL_DIR := $(HOME)/.hajimu/plugins
endif

# はじむインクルードパス自動検出
ifeq ($(OS),Windows_NT)
    ifndef HAJIMU_INCLUDE
        HAJIMU_INCLUDE := $(or \
            $(if $(wildcard ../../jp/include/hajimu.h),../../jp/include),\
            $(if $(wildcard ../jp/include/hajimu.h),../jp/include),\
            ./include)
    endif
else
    ifndef HAJIMU_INCLUDE
        HAJIMU_INCLUDE := $(shell \
            if [ -d "../../jp/include" ]; then echo "../../jp/include"; \
            elif [ -d "../jp/include" ]; then echo "../jp/include"; \
            elif [ -d "/usr/local/include/hajimu" ]; then echo "/usr/local/include/hajimu"; \
            else echo "include"; fi)
    endif
endif

# プラットフォーム別フラグ
ifeq ($(OS),Windows_NT)
    SRC_PLATFORM = src/hjp_platform_win32.c
    CFLAGS  = -Wall -Wextra -O2 -I$(HAJIMU_INCLUDE) -Isrc
    CFLAGS += -D_WIN32_WINNT=0x0601 -DWIN32_LEAN_AND_MEAN
    CFLAGS += -shared
    LDFLAGS = -lopengl32 -lgdi32 -luser32 -lshell32 -lkernel32 -limm32 -lpthread -static-libgcc
else ifeq ($(DETECTED_OS),Darwin)
    SRC_PLATFORM = src/hjp_platform_macos.m src/hjp_media_macos.m
    CFLAGS  = -Wall -Wextra -O2 -I$(HAJIMU_INCLUDE) -Isrc -fPIC -DGL_SILENCE_DEPRECATION -fobjc-arc
    CFLAGS += -shared -dynamiclib
    CFLAGS += -DHJP_MAC_MEDIA
    LDFLAGS = -framework OpenGL -framework Cocoa -framework CoreText -framework CoreGraphics -framework ImageIO -framework AVFoundation -framework QuartzCore -framework CoreMedia -lpthread
else
    SRC_PLATFORM = src/hjp_platform_linux.c
    CFLAGS  = -Wall -Wextra -O2 -I$(HAJIMU_INCLUDE) -Isrc -fPIC
    CFLAGS += -shared
    CFLAGS += $(shell pkg-config --cflags x11 freetype2 2>/dev/null)
    LDFLAGS = -lGL $(shell pkg-config --libs x11 freetype2 2>/dev/null) -ldl -lpthread -lm
endif

FONT_DIR  = fonts
FONT_FILE = NotoSansCJKjp-Regular.otf

.PHONY: all clean install uninstall help audit-check

all: $(OUT)
	@echo "  ビルド完了: $(OUT)"

audit-check:
	node tests/audit-api-stubs.mjs --check

$(OUT): $(SRC_C) $(SRC_PLATFORM) $(wildcard src/*.h vendor/utf8proc/*.h vendor/utf8proc/*.c) Makefile $(HAJIMU_INCLUDE)/hajimu_plugin.h $(HAJIMU_INCLUDE)/hajimu_abi.h
	$(CC) $(CFLAGS) -o $@ $(SRC_C) $(SRC_PLATFORM) $(LDFLAGS)

clean:
ifeq ($(OS),Windows_NT)
	-del /F /Q $(OUT) 2>NUL
else
	rm -f $(OUT)
endif
	@echo "  クリーン完了"

install: $(OUT)
ifeq ($(OS),Windows_NT)
	if not exist "$(INSTALL_DIR)\$(PLUGIN_NAME)" mkdir "$(INSTALL_DIR)\$(PLUGIN_NAME)"
	if not exist "$(INSTALL_DIR)\$(PLUGIN_NAME)\fonts" mkdir "$(INSTALL_DIR)\$(PLUGIN_NAME)\fonts"
	copy /Y $(OUT) "$(INSTALL_DIR)\$(PLUGIN_NAME)"
	copy /Y hajimu.json "$(INSTALL_DIR)\$(PLUGIN_NAME)"
	copy /Y $(FONT_DIR)\$(FONT_FILE) "$(INSTALL_DIR)\$(PLUGIN_NAME)\fonts"
	copy /Y vendor\utf8proc\LICENSE.md "$(INSTALL_DIR)\$(PLUGIN_NAME)\UTF8PROC-LICENSE.md"
	copy /Y THIRD_PARTY_LICENSES.md "$(INSTALL_DIR)\$(PLUGIN_NAME)"
else
	@mkdir -p $(INSTALL_DIR)/$(PLUGIN_NAME)/fonts
	cp $(OUT) $(INSTALL_DIR)/$(PLUGIN_NAME)/
	cp hajimu.json $(INSTALL_DIR)/$(PLUGIN_NAME)/
	cp $(FONT_DIR)/$(FONT_FILE) $(INSTALL_DIR)/$(PLUGIN_NAME)/fonts/
	cp vendor/utf8proc/LICENSE.md $(INSTALL_DIR)/$(PLUGIN_NAME)/UTF8PROC-LICENSE.md
	cp THIRD_PARTY_LICENSES.md $(INSTALL_DIR)/$(PLUGIN_NAME)/
endif
	@echo "  インストール完了: $(INSTALL_DIR)/$(PLUGIN_NAME)/"

uninstall:
ifeq ($(OS),Windows_NT)
	-rmdir /S /Q "$(INSTALL_DIR)\$(PLUGIN_NAME)" 2>NUL
else
	rm -rf $(INSTALL_DIR)/$(PLUGIN_NAME)
endif
	@echo "  アンインストール完了"

help:
	@echo "  hajimu_gui — はじむ用 GUI パッケージ"
	@echo "  macOS:   (Cocoa/OpenGL は内蔵)"
	@echo "  Linux:   sudo apt install libx11-dev libfreetype6-dev libgl1-mesa-dev"
	@echo "  Windows: MSYS2 MinGW64 ターミナルで実行してください"
	@echo "    pacman -S mingw-w64-x86_64-gcc"
	@echo ""

# ── クロスプラットフォームビルド (macOS ホストでビルドして配布) ──
# Linux: XQuartz X11/GL ヘッダー + Homebrew freetype2 でクロスビルド可能
DIST       = dist
HAJIMU_INC = $(abspath $(firstword $(wildcard ../../jp/include ../jp/include ./include)))
WIN_CC     ?= x86_64-w64-mingw32-gcc
SRC_ALL    = src/hajimu_gui.c src/hjp_render.c src/hjp_vnode.c src/hjp_frame.c \
             src/hjp_hotreload.c src/hjp_devtools.c src/hjp_unicode.c
NCPU       := $(shell sysctl -n hw.ncpu 2>/dev/null || echo 4)

LINUX_CC   ?= x86_64-linux-musl-gcc
FREETYPE_INC = /opt/homebrew/opt/freetype/include/freetype2

.PHONY: build-all build-macos build-linux build-windows

build-all: build-macos build-linux build-windows
	@echo "  全プラットフォームビルド完了: $(DIST)/"

build-macos:
	@mkdir -p $(DIST)
	gcc -shared -dynamiclib -fPIC -O2 -DGL_SILENCE_DEPRECATION -fobjc-arc \
	  -I$(HAJIMU_INC) -Isrc \
	  $(SRC_ALL) src/hjp_platform_macos.m src/hjp_media_macos.m -DHJP_MAC_MEDIA \
	  -framework AVFoundation -framework QuartzCore -framework CoreMedia \
	  -framework OpenGL -framework Cocoa -framework CoreText \
	  -framework CoreGraphics -framework ImageIO -lpthread \
	  -o $(DIST)/$(PLUGIN_NAME)-macos.hjp
	cp vendor/utf8proc/LICENSE.md $(DIST)/$(PLUGIN_NAME)-macos.utf8proc-license.txt
	@echo "  macOS: $(DIST)/$(PLUGIN_NAME)-macos.hjp"
build-linux:
	@mkdir -p $(DIST)
	$(LINUX_CC) -shared -fPIC -O2 \
	  -I$(HAJIMU_INC) -Isrc \
	  -I/opt/X11/include \
	  -I$(FREETYPE_INC) \
	  $(SRC_ALL) src/hjp_platform_linux.c \
	  -Wl,--allow-shlib-undefined \
	  -o $(DIST)/$(PLUGIN_NAME)-linux-x64.hjp
	cp vendor/utf8proc/LICENSE.md $(DIST)/$(PLUGIN_NAME)-linux-x64.utf8proc-license.txt
	@echo "  Linux: $(DIST)/$(PLUGIN_NAME)-linux-x64.hjp"
build-windows:
	@mkdir -p $(DIST)
	$(WIN_CC) -shared -O2 \
	  -I$(HAJIMU_INC) -Isrc \
	  -D_WIN32_WINNT=0x0601 -DWIN32_LEAN_AND_MEAN \
	  $(SRC_ALL) src/hjp_platform_win32.c \
	  -lopengl32 -lgdi32 -luser32 -lshell32 -lkernel32 -limm32 -lpthread -static-libgcc \
	  -o $(DIST)/$(PLUGIN_NAME)-windows-x64.hjp
	cp vendor/utf8proc/LICENSE.md $(DIST)/$(PLUGIN_NAME)-windows-x64.utf8proc-license.txt
	@echo "  Windows: $(DIST)/$(PLUGIN_NAME)-windows-x64.hjp"
