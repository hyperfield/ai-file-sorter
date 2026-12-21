# Detect platform
UNAME := $(shell uname | cut -d'-' -f1)
UNAME_M := $(shell uname -m)

BIN_DIR := ./bin
OBJ_ROOT := ./obj
OBJ_DIR := $(OBJ_ROOT)
SRC_DIR := ./lib
PLUGIN_SRC_DIR := ./plugins
LOCAL_BUILD_ENV ?= build.local.env
ifneq ($(wildcard $(LOCAL_BUILD_ENV)),)
include $(LOCAL_BUILD_ENV)
endif
APP_NAME ?= AI File Sorter
AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL ?= https://filesorter.app/download/plugins/storage/catalog.json
AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_CATALOG_URL ?= https://filesorter.app/api/plugins/folder-structures/catalog/
AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS ?=
AI_FILE_SORTER_STORAGE_PLUGIN_PUBLIC_KEYS ?=
AI_FILE_SORTER_PLUGIN_ENTITLEMENT_PUBLIC_KEYS ?=
MACOS_ADHOC_CODESIGN_SCRIPT := ./scripts/adhoc_codesign_macos.sh
MACOS_CANONICAL_APP_NAME := AIFileSorter
MACOS_CANONICAL_APP_BUNDLE := ./$(MACOS_CANONICAL_APP_NAME).app
MACOS_LEGACY_APP_BUNDLES := ./AIFileSorter-M1.app ./AIFileSorter-M2-M3.app ./AIFileSorter-M2-M5.app ./AIFileSorter-Intel.app
MACOS_RELEASE_VERIFY_SCRIPT := ./scripts/verify_macos_release.sh
MACOS_DIST_DIR ?= $(if $(AI_FILE_SORTER_DIST_DIR),$(AI_FILE_SORTER_DIST_DIR),$(HOME)/projects/dist/ai-file-sorter)
MACOS_FULL_BUNDLE_DIR := $(MACOS_DIST_DIR)/macos-bundles/full

# Goals that should not require toolchain/dependency discovery.
NON_BUILD_GOALS := clean
NEEDS_BUILD_DEPS := 1
ifneq ($(strip $(MAKECMDGOALS)),)
ifeq ($(strip $(filter-out $(NON_BUILD_GOALS),$(MAKECMDGOALS))),)
NEEDS_BUILD_DEPS := 0
endif
endif

# Optional: build llama.cpp with multi-variant CPU backends on macOS.
# Usage: make LLAMA_MULTI_VARIANT=1
LLAMA_MULTI_VARIANT ?= 0
LIGHT ?= 0
ifeq ($(UNAME),Darwin)
LIGHT_BACKEND_SOURCE_DIR ?= $(MACOS_DIST_DIR)/macos-backend-runtime/$(if $(MACOS_ARCH),$(MACOS_ARCH),$(UNAME_M))
else
LIGHT_BACKEND_SOURCE_DIR ?= ./lib/precompiled
endif
ifneq ($(filter $(LIGHT),0 1),$(LIGHT))
$(error LIGHT must be 0 or 1)
endif
ifeq ($(LIGHT),1)
ifeq ($(filter Linux Darwin,$(UNAME)),)
$(error LIGHT=1 requires Linux or macOS; use the Windows build script's -Light switch on Windows)
endif
BIN_DIR := ./bin/light
OBJ_DIR := $(OBJ_ROOT)/light
CXXFLAGS += -DAI_FILE_SORTER_LIGHT -DAI_FILE_SORTER_LIGHT_USER_BACKENDS
CXXFLAGS += -DAI_FILE_SORTER_UPDATE_MODE_NOTIFY_ONLY
endif
GGML_PRECOMPILED_SUBDIR ?= precompiled

ifeq ($(UNAME), Linux)
    PLATFORM := Linux
    CXXFLAGS += -DLINUX
    CXXFLAGS += -DAI_FILE_SORTER_HAS_MTMD
    TARGET := $(BIN_DIR)/aifilesorter-bin
    INSTALL_DIR := /usr/local/bin
    INSTALL_LIB_DIR := /usr/local/lib/aifilesorter
	LD_CONF_FILE := /etc/ld.so.conf.d/aifilesorter.conf

    # --- Qt6 setup ---
    PKG_CONFIG := $(shell command -v pkg-config 2>/dev/null)
    QT_PACKAGES := Qt6Widgets Qt6Gui Qt6Core Qt6Network
    QT_CXXFLAGS :=
    QT_LDFLAGS :=
ifneq ($(strip $(PKG_CONFIG)),)
    QT_CXXFLAGS := $(shell $(PKG_CONFIG) --cflags $(QT_PACKAGES) 2>/dev/null)
    QT_LDFLAGS := $(shell $(PKG_CONFIG) --libs $(QT_PACKAGES) 2>/dev/null)
endif
ifeq ($(strip $(QT_CXXFLAGS)),)
    QT_INCLUDE_BASE ?= /usr/include/x86_64-linux-gnu/qt6
    QT_LIB_BASE     ?= /usr/lib/x86_64-linux-gnu
    CXXFLAGS += -I$(QT_INCLUDE_BASE) -I$(QT_INCLUDE_BASE)/QtCore -I$(QT_INCLUDE_BASE)/QtGui -I$(QT_INCLUDE_BASE)/QtWidgets -I$(QT_INCLUDE_BASE)/QtNetwork
    LDFLAGS  += -L$(QT_LIB_BASE) -lQt6Widgets -lQt6Gui -lQt6Core -lQt6Network
else
    CXXFLAGS += $(QT_CXXFLAGS)
    LDFLAGS  += $(QT_LDFLAGS)
endif

    # --- Other dependencies ---
	LDFLAGS += -lcurl -ljsoncpp -lsqlite3 -lcrypto -lfmt -lspdlog -lssl -lllama-common -lllama -lggml -lggml-base -lmtmd -lX11 -pthread
ifeq ($(LIGHT),1)
    LDFLAGS := $(filter-out -lllama-common -lllama -lggml -lggml-base -lmtmd,$(LDFLAGS)) -ldl
endif
	LDFLAGS += -Wl,-rpath,'$$ORIGIN/../lib/precompiled/cpu/bin' -Wl,-rpath,'$$ORIGIN/../lib/precompiled'
	LDFLAGS += -Wl,-rpath-link=./lib/precompiled/cpu/bin -Wl,-rpath-link=./lib/precompiled

else ifeq ($(UNAME), Darwin)
    MACOS_ARCH ?= $(UNAME_M)
ifeq ($(LIGHT),1)
    BIN_DIR := ./bin/light/$(MACOS_ARCH)
endif
    DEFAULT_BREW_PREFIX := $(shell if [ "$(MACOS_ARCH)" = "arm64" ]; then echo /opt/homebrew; else echo /usr/local; fi)
ifeq ($(origin BREW_PREFIX),undefined)
    ifeq ($(MACOS_ARCH),x86_64)
        BREW_PREFIX := /usr/local
    else
        BREW_PREFIX := $(shell if command -v brew >/dev/null 2>&1; then brew --prefix; else echo $(DEFAULT_BREW_PREFIX); fi)
    endif
endif
    QT_PREFIX := $(BREW_PREFIX)/opt/qt
    QTBASE_PREFIX := $(BREW_PREFIX)/opt/qtbase
    CURL_PREFIX := $(BREW_PREFIX)/opt/curl
    LIBFFI_PREFIX := $(BREW_PREFIX)/opt/libffi
    EXPAT_PREFIX := $(BREW_PREFIX)/opt/expat
    SDKROOT := $(shell xcrun --sdk macosx --show-sdk-path 2>/dev/null)
    MACOSX_DEPLOYMENT_TARGET ?= 26.0
    HOMEBREW_OS_PKG_CONFIG_DIRS := $(shell if [ -d "$(BREW_PREFIX)/Library/Homebrew/os/mac/pkgconfig" ]; then find "$(BREW_PREFIX)/Library/Homebrew/os/mac/pkgconfig" -mindepth 1 -maxdepth 1 -type d | tr '\n' ':' | sed 's/:$$//'; fi)
    # Homebrew exposes system pkg-config metadata like libcurl.pc here; libmediainfo depends on it.
    MACOS_PKG_CONFIG_DIRS := $(BREW_PREFIX)/lib/pkgconfig:$(BREW_PREFIX)/share/pkgconfig:$(LIBFFI_PREFIX)/lib/pkgconfig:$(EXPAT_PREFIX)/lib/pkgconfig:$(QT_PREFIX)/lib/pkgconfig$(if $(strip $(HOMEBREW_OS_PKG_CONFIG_DIRS)),:$(HOMEBREW_OS_PKG_CONFIG_DIRS))

    export MACOSX_DEPLOYMENT_TARGET
    PATH := $(QTBASE_PREFIX)/share/qt/libexec:$(QT_PREFIX)/bin:$(CURL_PREFIX)/bin:$(PATH)
    export PATH

ifeq ($(MACOS_ARCH),x86_64)
    export PKG_CONFIG_PATH := $(MACOS_PKG_CONFIG_DIRS)
    export PKG_CONFIG_LIBDIR := $(MACOS_PKG_CONFIG_DIRS)
    CPPFLAGS := $(filter-out -I/opt/homebrew/%,$(CPPFLAGS))
    LDFLAGS := $(filter-out -L/opt/homebrew/% -F/opt/homebrew/%,$(LDFLAGS))
else
    export PKG_CONFIG_PATH := $(MACOS_PKG_CONFIG_DIRS):$(PKG_CONFIG_PATH)
    export PKG_CONFIG_LIBDIR := $(MACOS_PKG_CONFIG_DIRS)
endif

    export LDFLAGS += -L$(LIBFFI_PREFIX)/lib
    export CPPFLAGS += -I$(LIBFFI_PREFIX)/include
    PLATFORM := MacOS
    CXXFLAGS += -DMACOS -DAI_FILE_SORTER_HAS_MTMD -Wno-deprecated -Iinclude/llama -mmacosx-version-min=$(MACOSX_DEPLOYMENT_TARGET)
ifeq ($(LIGHT),1)
    CXXFLAGS := $(filter-out -Iinclude/llama,$(CXXFLAGS))
endif
    ifneq ($(MACOS_ARCH),x86_64)
    CXXFLAGS += -DENABLE_METAL -DGGML_USE_METAL
    endif
    ifneq ($(strip $(MACOS_ARCH)),)
    CXXFLAGS := $(filter-out -arch arm64 -arch x86_64,$(CXXFLAGS))
    LDFLAGS := $(filter-out -arch arm64 -arch x86_64,$(LDFLAGS))
    CXXFLAGS += -arch $(MACOS_ARCH)
    LDFLAGS += -arch $(MACOS_ARCH)
    endif
    ifneq ($(strip $(SDKROOT)),)
    export SDKROOT
    CXXFLAGS += -isysroot $(SDKROOT) -stdlib=libc++ -I$(SDKROOT)/usr/include/c++/v1
    LDFLAGS += -isysroot $(SDKROOT)
    endif
    ifeq ($(MACOS_ARCH),arm64)
    # Qt 6 headers on newer Apple SDKs require arm_acle.h for __yield().
    CXXFLAGS += -include arm_acle.h
    endif
    LDFLAGS += -mmacosx-version-min=$(MACOSX_DEPLOYMENT_TARGET)
    TARGET := $(BIN_DIR)/aifilesorter
    INSTALL_DIR := /usr/local/bin
	INSTALL_LIB_DIR := /usr/local/lib/aifilesorter

    SPDLOG_PATH := $(BREW_PREFIX)/include
    CXXFLAGS += -I$(SPDLOG_PATH)

ifeq ($(origin PKG_CONFIG),undefined)
    ifeq ($(MACOS_ARCH),x86_64)
        ifneq ($(wildcard /usr/local/bin/pkg-config),)
            PKG_CONFIG := /usr/local/bin/pkg-config
        else
            PKG_CONFIG := $(shell command -v pkg-config 2>/dev/null)
        endif
    else
        PKG_CONFIG := $(shell command -v pkg-config 2>/dev/null)
    endif
endif
ifeq ($(strip $(PKG_CONFIG)),)
ifeq ($(NEEDS_BUILD_DEPS),1)
$(error pkg-config is required to locate Qt6 frameworks on macOS. Please install it (e.g. brew install pkg-config))
endif
endif

    QT_PACKAGES := Qt6Widgets Qt6Gui Qt6Core Qt6Network
    QT_CXXFLAGS := $(shell PKG_CONFIG_PATH="$(PKG_CONFIG_PATH)" $(PKG_CONFIG) --cflags $(QT_PACKAGES))
    QT_LDFLAGS := $(shell PKG_CONFIG_PATH="$(PKG_CONFIG_PATH)" $(PKG_CONFIG) --libs $(QT_PACKAGES))
ifeq ($(strip $(QT_CXXFLAGS)),)
ifeq ($(NEEDS_BUILD_DEPS),1)
$(error Could not retrieve Qt6 flags via pkg-config. Ensure Qt6 is installed (brew install qt) and PKG_CONFIG_PATH includes its pkgconfig directory.)
endif
endif
ifeq ($(MACOS_ARCH),x86_64)
ifneq ($(findstring /opt/homebrew,$(QT_CXXFLAGS) $(QT_LDFLAGS)),)
ifeq ($(NEEDS_BUILD_DEPS),1)
$(error x86_64 build resolved Qt flags from /opt/homebrew. Install x86_64 Qt under /usr/local (Intel Homebrew) or set BREW_PREFIX/PKG_CONFIG accordingly.)
endif
endif
endif
    CXXFLAGS += $(QT_CXXFLAGS)
    LDFLAGS += $(QT_LDFLAGS)

    LDFLAGS += -lcurl -ljsoncpp -lsqlite3 -lcrypto -lfmt -lspdlog -lssl -lllama-common -lllama -lggml -lggml-base -lmtmd -lintl -pthread
ifeq ($(LIGHT),1)
    LDFLAGS := $(filter-out -lllama-common -lllama -lggml -lggml-base -lmtmd,$(LDFLAGS))
endif
	LDFLAGS += -framework Metal -framework Foundation -framework CoreGraphics
    LDFLAGS += -Wl,-rpath,@loader_path/lib -Wl,-rpath,@loader_path/../lib/$(GGML_PRECOMPILED_SUBDIR)
    BIN_SUBDIR := $(patsubst ./bin/%,%,$(BIN_DIR))
    ifneq ($(BIN_SUBDIR),$(BIN_DIR))
    ifneq ($(strip $(BIN_SUBDIR)),)
    LDFLAGS += -Wl,-rpath,@loader_path/../../lib -Wl,-rpath,@loader_path/../../lib/$(GGML_PRECOMPILED_SUBDIR)
    endif
    endif


endif

ifeq ($(UNAME), Darwin)
ifneq ($(strip $(MACOS_ARCH)),)
BIN_SUBDIR := $(patsubst ./bin/%,%,$(BIN_DIR))
OBJ_VARIANT := $(GGML_PRECOMPILED_SUBDIR)
ifneq ($(BIN_SUBDIR),$(BIN_DIR))
ifneq ($(strip $(BIN_SUBDIR)),)
OBJ_VARIANT := $(BIN_SUBDIR)
endif
endif
OBJ_DIR := $(OBJ_ROOT)/$(MACOS_ARCH)/$(OBJ_VARIANT)
endif
endif

# MediaInfo policy:
# - Must come from package managers (apt/dnf/pacman/brew/vcpkg)
# - Vendored submodules / checked-in binaries are rejected
MEDIAINFO_REQUIRE ?= 1
MEDIAINFO_ALLOW_VENDORED ?= 0
MEDIAINFO_PKG ?= libmediainfo
MEDIAINFO_CFLAGS :=
MEDIAINFO_LDFLAGS :=

ifeq ($(NEEDS_BUILD_DEPS),1)
MEDIAINFO_BLOCKED_PATHS := ../external/MediaInfoLib ../external/libmediainfo ./lib/mediainfo ./include/MediaInfo
ifneq ($(MEDIAINFO_ALLOW_VENDORED),1)
ifneq ($(strip $(foreach p,$(MEDIAINFO_BLOCKED_PATHS),$(wildcard $(p)))),)
$(error Vendored MediaInfo content detected ($(MEDIAINFO_BLOCKED_PATHS)). Use package-managed libmediainfo only.)
endif
endif

ifeq ($(strip $(PKG_CONFIG)),)
ifeq ($(MEDIAINFO_REQUIRE),1)
$(error pkg-config is required to resolve package-managed libmediainfo. Install pkg-config and libmediainfo (apt/dnf/pacman/brew/vcpkg).)
endif
else
MEDIAINFO_CFLAGS := $(shell PKG_CONFIG_PATH="$(PKG_CONFIG_PATH)" $(PKG_CONFIG) --cflags $(MEDIAINFO_PKG) 2>/dev/null)
MEDIAINFO_LDFLAGS := $(shell PKG_CONFIG_PATH="$(PKG_CONFIG_PATH)" $(PKG_CONFIG) --libs $(MEDIAINFO_PKG) 2>/dev/null)
endif

ifeq ($(MEDIAINFO_REQUIRE),1)
ifeq ($(strip $(MEDIAINFO_LDFLAGS)),)
$(error libmediainfo not found via pkg-config. Install it through apt/dnf/pacman/brew/vcpkg. Vendored copies are not supported.)
endif
endif
endif

ifneq ($(strip $(MEDIAINFO_LDFLAGS)),)
CXXFLAGS += -DAI_FILE_SORTER_USE_MEDIAINFOLIB $(MEDIAINFO_CFLAGS)
LDFLAGS += $(MEDIAINFO_LDFLAGS)
endif

TIFF_CFLAGS := $(shell $(PKG_CONFIG) --cflags libtiff-4 2>/dev/null)
TIFF_LINK_FLAGS := $(shell $(PKG_CONFIG) --libs libtiff-4 2>/dev/null)
CXXFLAGS += $(TIFF_CFLAGS)
LDFLAGS += $(if $(strip $(TIFF_LINK_FLAGS)),$(TIFF_LINK_FLAGS),-ltiff)

ifeq ($(NEEDS_BUILD_DEPS),1)
OCR_PKG_ENV := PKG_CONFIG_PATH="$(PKG_CONFIG_PATH)" $(if $(strip $(PKG_CONFIG_LIBDIR)),PKG_CONFIG_LIBDIR="$(PKG_CONFIG_LIBDIR)")
ifeq ($(shell $(OCR_PKG_ENV) $(PKG_CONFIG) --atleast-version=5 tesseract 2>/dev/null && echo yes),)
$(error Tesseract 5 development files are required for PDF OCR. Install libtesseract-dev, tesseract-devel or Homebrew tesseract.)
endif
OCR_CFLAGS := $(shell $(OCR_PKG_ENV) $(PKG_CONFIG) --cflags tesseract)
OCR_LDFLAGS := $(shell $(OCR_PKG_ENV) $(PKG_CONFIG) --libs tesseract)
CXXFLAGS += $(OCR_CFLAGS)
LDFLAGS += $(OCR_LDFLAGS)
endif

WRAPPED_BINARY := $(notdir $(TARGET))

# Compiler and flags
ifeq ($(UNAME), Darwin)
CXX := clang++
else
CXX := g++
endif
CXXFLAGS += -std=c++20 -Wall -O2 -fPIC '-DAI_FILE_SORTER_APP_NAME="$(APP_NAME)"' '-DAI_FILE_SORTER_GGML_SUBDIR="$(GGML_PRECOMPILED_SUBDIR)"' '-DAIFS_STORAGE_PLUGIN_CATALOG_URL="$(AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL)"' '-DAIFS_FOLDER_STRUCTURE_PLUGIN_CATALOG_URL="$(AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_CATALOG_URL)"' '-DAIFS_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS="$(AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS)"' '-DAIFS_STORAGE_PLUGIN_PUBLIC_KEYS="$(AI_FILE_SORTER_STORAGE_PLUGIN_PUBLIC_KEYS)"' '-DAIFS_PLUGIN_ENTITLEMENT_PUBLIC_KEYS="$(AI_FILE_SORTER_PLUGIN_ENTITLEMENT_PUBLIC_KEYS)"'
CXX_VERSION_INFO := $(shell $(CXX) --version 2>/dev/null)
# Suppress GCC-only diagnostics; clang (macOS) does not support some of them
ifneq (,$(findstring clang,$(CXX_VERSION_INFO)))
CXXFLAGS += -Wno-array-bounds
else
CXXFLAGS += -Wno-array-bounds -Wno-stringop-overflow -Wno-stringop-overread
endif
INCLUDE_DIRS = -I./include -I./include/external/llama.cpp/include -I./include/external/llama.cpp/ggml/include -I./include/external/llama.cpp/tools/mtmd
INCLUDE_DIRS += -I./include/external/llama.cpp/common -I./include/external/llama.cpp/vendor
LIB_DIRS =
ifeq ($(UNAME), Linux)
LIB_DIRS += -L./lib/precompiled/cpu/bin -L./lib/precompiled
else
LIB_DIRS += -L./lib/$(GGML_PRECOMPILED_SUBDIR)
endif
ifeq ($(UNAME), Darwin)
LIB_DIRS += -L$(BREW_PREFIX)/lib
endif

# --- Vendored document analysis dependencies ---
DOC_DEPS_DIR := ../external
LIBZIP_DIR := $(DOC_DEPS_DIR)/libzip
PUGIXML_DIR := $(DOC_DEPS_DIR)/pugixml
PDFIUM_DIR := $(DOC_DEPS_DIR)/pdfium

LIBZIP_CMAKE := $(LIBZIP_DIR)/CMakeLists.txt
LIBZIP_BUILD_DIR := $(LIBZIP_DIR)/build
LIBZIP_LIB := $(LIBZIP_BUILD_DIR)/lib/libzip.a
LIBZIP_CONF := $(LIBZIP_BUILD_DIR)/zipconf.h
LIBZIP_CMAKE_ARGS :=
ifeq ($(UNAME), Darwin)
ifneq ($(strip $(MACOS_ARCH)),)
LIBZIP_BUILD_DIR := $(LIBZIP_DIR)/build-$(MACOS_ARCH)
LIBZIP_LIB := $(LIBZIP_BUILD_DIR)/lib/libzip.a
LIBZIP_CMAKE_ARGS += -DCMAKE_OSX_ARCHITECTURES=$(MACOS_ARCH)
endif
endif

PUGIXML_HDR := $(PUGIXML_DIR)/src/pugixml.hpp

PDFIUM_PLATFORM_DIR :=
PDFIUM_INC :=
PDFIUM_LIB :=
PDFIUM_STAGED_LIB :=
PDFIUM_STAGED_STAMP :=
ifeq ($(UNAME), Linux)
PDFIUM_PLATFORM_DIR := $(PDFIUM_DIR)/linux-x64
PDFIUM_INC := $(PDFIUM_PLATFORM_DIR)/include
PDFIUM_LIB := $(PDFIUM_PLATFORM_DIR)/lib/libpdfium.so
PDFIUM_STAGED_LIB := ./lib/$(GGML_PRECOMPILED_SUBDIR)/libpdfium.so
PDFIUM_STAGED_STAMP := $(PDFIUM_STAGED_LIB).ready
endif
ifeq ($(UNAME), Darwin)
PDFIUM_PLATFORM_DIR := $(PDFIUM_DIR)/macos-arm64
ifeq ($(MACOS_ARCH),x86_64)
PDFIUM_PLATFORM_DIR := $(PDFIUM_DIR)/macos-x64
endif
PDFIUM_INC := $(PDFIUM_PLATFORM_DIR)/include
PDFIUM_LIB := $(PDFIUM_PLATFORM_DIR)/lib/libpdfium.dylib
PDFIUM_STAGED_LIB := ./lib/$(GGML_PRECOMPILED_SUBDIR)/libpdfium.dylib
PDFIUM_STAGED_STAMP := $(PDFIUM_STAGED_LIB).ready
endif

DOC_LIBS :=
DOC_DEPS_HEADERS :=
DOC_RUNTIME_DEPS :=
ifneq ($(wildcard $(PUGIXML_HDR)),)
CXXFLAGS += -DPUGIXML_NO_EXCEPTIONS
CXXFLAGS += -DAI_FILE_SORTER_USE_PUGIXML
INCLUDE_DIRS += -I$(PUGIXML_DIR)/src
endif
ifneq ($(wildcard $(LIBZIP_CMAKE)),)
CXXFLAGS += -DAI_FILE_SORTER_USE_LIBZIP
INCLUDE_DIRS += -I$(LIBZIP_DIR)/lib -I$(LIBZIP_BUILD_DIR)
LDFLAGS += -lz
DOC_LIBS += $(LIBZIP_LIB)
DOC_DEPS_HEADERS += $(LIBZIP_CONF)
endif
ifneq ($(wildcard $(PDFIUM_LIB)),)
CXXFLAGS += -DAI_FILE_SORTER_USE_PDFIUM
INCLUDE_DIRS += -I$(PDFIUM_INC)
DOC_LIBS += $(PDFIUM_STAGED_LIB)
DOC_RUNTIME_DEPS += $(PDFIUM_STAGED_STAMP)
endif

# Enable mtmd progress callback only when the linked libmtmd provides it.
MTMD_PROGRESS_CALLBACK ?= auto
ifeq ($(LIGHT),1)
ifeq ($(MTMD_PROGRESS_CALLBACK),auto)
MTMD_PROGRESS_CALLBACK := $(if $(shell sed -n '/MTMD_API.*mtmd_helper_set_progress_callback/p' include/external/llama.cpp/tools/mtmd/mtmd-helper.h 2>/dev/null),1,0)
endif
endif
MTMD_LIB_CANDIDATES :=
ifeq ($(UNAME), Linux)
MTMD_LIB_CANDIDATES := ./lib/precompiled/cpu/bin/libmtmd.so ./lib/precompiled/libmtmd.so
endif
ifeq ($(UNAME), Darwin)
MTMD_LIB_CANDIDATES := ./lib/$(GGML_PRECOMPILED_SUBDIR)/libmtmd.dylib $(BREW_PREFIX)/lib/libmtmd.dylib
endif
ifeq ($(MTMD_PROGRESS_CALLBACK),auto)
MTMD_PROGRESS_CALLBACK := $(shell \
	if command -v nm >/dev/null 2>&1; then \
		for lib in $(MTMD_LIB_CANDIDATES); do \
			if [ -e "$$lib" ] && nm -D --defined-only "$$lib" 2>/dev/null | grep -q "mtmd_helper_set_progress_callback"; then \
				echo 1; exit 0; \
			fi; \
			if [ -e "$$lib" ] && nm -g "$$lib" 2>/dev/null | grep -q "[Tt] _mtmd_helper_set_progress_callback"; then \
				echo 1; exit 0; \
			fi; \
		done; \
	elif command -v objdump >/dev/null 2>&1; then \
		for lib in $(MTMD_LIB_CANDIDATES); do \
			if [ -e "$$lib" ] && objdump -T "$$lib" 2>/dev/null | grep -q "mtmd_helper_set_progress_callback"; then \
				echo 1; exit 0; \
			fi; \
		done; \
	fi; \
	echo 0)
endif
ifeq ($(MTMD_PROGRESS_CALLBACK),1)
CXXFLAGS += -DAI_FILE_SORTER_MTMD_PROGRESS_CALLBACK
else
CXXFLAGS += -UAI_FILE_SORTER_MTMD_PROGRESS_CALLBACK
endif

# Enable mtmd log callback only when the linked libmtmd provides it.
MTMD_LOG_CALLBACK ?= auto
ifeq ($(LIGHT),1)
ifeq ($(MTMD_LOG_CALLBACK),auto)
MTMD_LOG_CALLBACK := $(if $(shell sed -n '/MTMD_API.*mtmd_helper_log_set/p' include/external/llama.cpp/tools/mtmd/mtmd-helper.h 2>/dev/null),1,0)
endif
endif
ifeq ($(MTMD_LOG_CALLBACK),auto)
MTMD_LOG_CALLBACK := $(shell \
	if command -v nm >/dev/null 2>&1; then \
		for lib in $(MTMD_LIB_CANDIDATES); do \
			if [ -e "$$lib" ] && nm -D --defined-only "$$lib" 2>/dev/null | grep -q "mtmd_helper_log_set"; then \
				echo 1; exit 0; \
			fi; \
			if [ -e "$$lib" ] && nm -g "$$lib" 2>/dev/null | grep -q "[Tt] _mtmd_helper_log_set"; then \
				echo 1; exit 0; \
			fi; \
		done; \
	elif command -v objdump >/dev/null 2>&1; then \
		for lib in $(MTMD_LIB_CANDIDATES); do \
			if [ -e "$$lib" ] && objdump -T "$$lib" 2>/dev/null | grep -q "mtmd_helper_log_set"; then \
				echo 1; exit 0; \
			fi; \
		done; \
	fi; \
	echo 0)
endif
ifeq ($(MTMD_LOG_CALLBACK),1)
CXXFLAGS += -DAI_FILE_SORTER_MTMD_LOG_CALLBACK
else
CXXFLAGS += -UAI_FILE_SORTER_MTMD_LOG_CALLBACK
endif

QRC_FILE := resources/app.qrc
QRC_CPP := $(OBJ_DIR)/qrc_app.cpp
QRC_OBJ := $(OBJ_DIR)/qrc_app.o
QRC_DIR := $(dir $(QRC_FILE))
QRC_RESOURCES := $(shell sed -n -E 's|.*<file>([^<]*)</file>.*|\1|p' $(QRC_FILE))
QRC_RESOURCES := $(addprefix $(QRC_DIR),$(QRC_RESOURCES))
MAKEFILE_SELF := $(lastword $(MAKEFILE_LIST))
TS_DIR := resources/i18n
TS_FILES := \
	$(TS_DIR)/aifilesorter_fr.ts \
	$(TS_DIR)/aifilesorter_de.ts \
	$(TS_DIR)/aifilesorter_hi.ts \
	$(TS_DIR)/aifilesorter_it.ts \
	$(TS_DIR)/aifilesorter_es.ts \
	$(TS_DIR)/aifilesorter_nl.ts \
	$(TS_DIR)/aifilesorter_zh_cn.ts \
	$(TS_DIR)/aifilesorter_sv.ts \
	$(TS_DIR)/aifilesorter_is.ts \
	$(TS_DIR)/aifilesorter_nb.ts \
	$(TS_DIR)/aifilesorter_fi.ts \
	$(TS_DIR)/aifilesorter_da.ts \
	$(TS_DIR)/aifilesorter_tr.ts \
	$(TS_DIR)/aifilesorter_ko.ts \
	$(TS_DIR)/aifilesorter_pt_pt.ts \
	$(TS_DIR)/aifilesorter_pl.ts \
	$(TS_DIR)/aifilesorter_ru.ts \
	$(TS_DIR)/aifilesorter_uk.ts
QM_DIR := $(OBJ_DIR)/i18n
QM_FILES := $(patsubst $(TS_DIR)/%.ts,$(QM_DIR)/%.qm,$(TS_FILES))
QT_TS_FILES := $(wildcard $(TS_DIR)/qt/qtbase_*.ts)
QM_FILES += $(patsubst $(TS_DIR)/qt/%.ts,$(QM_DIR)/%.qm,$(QT_TS_FILES))
TRANSLATIONS_QRC := $(OBJ_DIR)/translations.qrc
TRANSLATIONS_QRC_CPP := $(OBJ_DIR)/qrc_translations.cpp
TRANSLATIONS_QRC_OBJ := $(OBJ_DIR)/qrc_translations.o
QMAKE6 := $(shell \
	if command -v qmake6 >/dev/null 2>&1; then \
		command -v qmake6; \
	elif [ -x /usr/lib64/qt6/bin/qmake6 ]; then \
		printf '%s\n' /usr/lib64/qt6/bin/qmake6; \
	elif [ -x /usr/lib/qt6/bin/qmake6 ]; then \
		printf '%s\n' /usr/lib/qt6/bin/qmake6; \
	fi)
QTPATHS6 := $(shell \
	if command -v qtpaths6 >/dev/null 2>&1; then \
		command -v qtpaths6; \
	elif [ -x /usr/lib64/qt6/bin/qtpaths6 ]; then \
		printf '%s\n' /usr/lib64/qt6/bin/qtpaths6; \
	elif [ -x /usr/lib/qt6/bin/qtpaths6 ]; then \
		printf '%s\n' /usr/lib/qt6/bin/qtpaths6; \
	fi)

ifndef RCC
RCC := $(shell command -v qt6-rcc 2>/dev/null)
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /usr/lib64/qt6/libexec/rcc)
endif
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /usr/lib/qt6/libexec/rcc)
endif
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /usr/lib/qt6/rcc)
endif
ifeq ($(strip $(RCC)),)
RCC := $(shell command -v rcc 2>/dev/null)
endif
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /opt/homebrew/opt/qt/bin/qt6-rcc)
endif
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /usr/lib64/qt6/libexec/rcc)
endif
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /usr/lib/qt6/libexec/rcc)
endif
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /opt/homebrew/opt/qtbase/share/qt/libexec/rcc)
endif
ifeq ($(strip $(RCC)),)
RCC := $(wildcard /usr/local/opt/qtbase/share/qt/libexec/rcc)
endif
endif
ifeq ($(strip $(RCC)),)
ifeq ($(NEEDS_BUILD_DEPS),1)
$(error Could not find Qt resource compiler (qt6-rcc or rcc))
endif
endif

ifndef LRELEASE
LRELEASE := $(shell \
	for candidate in lrelease6 lrelease-qt6; do \
		if command -v "$$candidate" >/dev/null 2>&1; then \
			command -v "$$candidate"; \
			exit 0; \
		fi; \
	done; \
	if [ -n "$(QTPATHS6)" ]; then \
		for qt_host_dir in "$$($(QTPATHS6) --query QT_HOST_LIBEXECS 2>/dev/null)" "$$($(QTPATHS6) --query QT_HOST_BINS 2>/dev/null)"; do \
			if [ -n "$$qt_host_dir" ] && [ -x "$$qt_host_dir/lrelease" ]; then \
				printf '%s\n' "$$qt_host_dir/lrelease"; \
				exit 0; \
			fi; \
		done; \
	fi; \
	if [ -n "$(QMAKE6)" ]; then \
		for qt_host_dir in "$$($(QMAKE6) -query QT_HOST_LIBEXECS 2>/dev/null)" "$$($(QMAKE6) -query QT_HOST_BINS 2>/dev/null)" "$$($(QMAKE6) -query QT_INSTALL_BINS 2>/dev/null)"; do \
			if [ -n "$$qt_host_dir" ] && [ -x "$$qt_host_dir/lrelease" ]; then \
				printf '%s\n' "$$qt_host_dir/lrelease"; \
				exit 0; \
	fi; \
	done; \
	fi; \
	for candidate in \
		/usr/lib64/qt6/libexec/lrelease \
		/usr/lib64/qt6/bin/lrelease \
		/usr/lib/qt6/libexec/lrelease \
		/usr/lib/qt6/bin/lrelease \
		/opt/homebrew/bin/lrelease \
		/opt/homebrew/opt/qt/share/qt/libexec/lrelease \
		/opt/homebrew/opt/qtbase/share/qt/libexec/lrelease \
		/usr/local/opt/qtbase/share/qt/libexec/lrelease; do \
		if [ -x "$$candidate" ]; then \
			printf '%s\n' "$$candidate"; \
			exit 0; \
		fi; \
	done; \
	if command -v lrelease >/dev/null 2>&1; then \
		candidate="$$(command -v lrelease)"; \
		if "$$candidate" -version 2>&1 | grep -Eq 'Qt[^0-9]*6|version 6'; then \
			printf '%s\n' "$$candidate"; \
		fi; \
	fi)
endif
ifeq ($(strip $(LRELEASE)),)
ifeq ($(NEEDS_BUILD_DEPS),1)
$(error Could not find a Qt 6 translation compiler (install qt6-l10n-tools / qt6-tools-dev-tools, or set LRELEASE=/path/to/qt6/lrelease))
endif
endif

# Source files
SRCS = main.cpp $(wildcard $(SRC_DIR)/*.cpp)
SRCS := $(filter-out $(SRC_DIR)/MainAppTestAccess.cpp,$(SRCS))
OBJS = $(patsubst %.cpp, $(OBJ_DIR)/%.o, $(notdir $(SRCS)))
ifeq ($(UNAME),Darwin)
OBJS += $(OBJ_DIR)/OneDriveMacMutations.o $(OBJ_DIR)/MacMetalProbe.o
else
SRCS := $(filter-out $(SRC_DIR)/OneDriveMac%.cpp,$(SRCS))
endif
DEPS = $(OBJS:.o=.d) $(QRC_OBJ:.o=.d) $(TRANSLATIONS_QRC_OBJ:.o=.d)
BUILD_CONFIG_STAMP := $(OBJ_DIR)/.build-config

# Qt's inline container implementations must not be mixed across SDK versions.
# Header/package upgrades can preserve old mtimes, so dependencies alone do not
# invalidate every object. Resolve these identities again on each build.
ifeq ($(NEEDS_BUILD_DEPS),1)
CXX_BUILD_VERSION := $(CXX_VERSION_INFO)
ifneq ($(strip $(PKG_CONFIG)),)
QT_BUILD_PKG_ENV := PKG_CONFIG_PATH="$(PKG_CONFIG_PATH)" $(if $(strip $(PKG_CONFIG_LIBDIR)),PKG_CONFIG_LIBDIR="$(PKG_CONFIG_LIBDIR)")
QT_BUILD_VERSION := $(shell $(QT_BUILD_PKG_ENV) $(PKG_CONFIG) --modversion Qt6Core 2>/dev/null)
QT_BUILD_LIBRARY_ROOT := $(realpath $(shell $(QT_BUILD_PKG_ENV) $(PKG_CONFIG) --variable=libdir Qt6Core 2>/dev/null))
QT_BUILD_CORE_LIBRARY := $(realpath $(QT_BUILD_LIBRARY_ROOT)/QtCore.framework/QtCore $(QT_BUILD_LIBRARY_ROOT)/libQt6Core.so $(QT_BUILD_LIBRARY_ROOT)/libQt6Core.dylib)
endif
endif

PRECOMPILED_LLAMA :=
ifeq ($(UNAME), Darwin)
ifneq ($(LLAMA_MULTI_VARIANT),0)
ifneq ($(LIGHT),1)
PRECOMPILED_LLAMA := precompiled_llama
endif
endif
endif

.PHONY: all clean install uninstall doc_runtime_libs precompiled_llama FORCE_BUILD_CONFIG MACOS_LLAMA_M1 MACOS_LLAMA_M2 MACOS_LLAMA_INTEL MACOS_RELEASE_M1 MACOS_RELEASE_M2 MACOS_RELEASE_INTEL MACOS_RELEASE_ALL

# Main rules
all: $(PRECOMPILED_LLAMA) doc_runtime_libs $(TARGET)

.PHONY: light stage_light_backends
light:
	$(MAKE) LIGHT=1 all

ifeq ($(LIGHT),1)
stage_light_backends:
ifeq ($(UNAME),Darwin)
	python3 scripts/macos_backend_packs.py --stage --source "$(LIGHT_BACKEND_SOURCE_DIR)" --light-directory "$(BIN_DIR)" --arch "$(MACOS_ARCH)"
else
	python3 scripts/linux_backend_packs.py --stage --source $(LIGHT_BACKEND_SOURCE_DIR) --light-directory $(BIN_DIR)
endif
all: stage_light_backends
install: stage_light_backends
endif

$(OBJ_DIR)/curl-tls-probe: scripts/curl_tls_probe.cpp $(OBJ_DIR)/CurlTls.o include/CurlTls.hpp $(BUILD_CONFIG_STAMP)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Iinclude -o $@ scripts/curl_tls_probe.cpp $(OBJ_DIR)/CurlTls.o $(LIB_DIRS) $(filter -L%,$(LDFLAGS)) -lcurl

.PHONY: test_tls
test_tls: $(OBJ_DIR)/curl-tls-probe
	python3 ../tests/integration/test_curl_tls.py --probe "$<" -v

ifeq ($(UNAME), Darwin)
.PHONY: check_native_tls
check_native_tls: $(OBJ_DIR)/curl-tls-probe
	$<

$(TARGET): | check_native_tls
endif

define MACOS_RELEASE_TEMPLATE
$1:
ifeq ($(UNAME), Darwin)
ifeq ($(LIGHT),1)
	$(MAKE) MACOS_RELEASE_LIGHT MACOS_ARCH=$(if $(filter intel,$5),x86_64,arm64)
else
	@echo "Preparing macOS release target $1..."
	rm -rf $6 $3 $(MACOS_CANONICAL_APP_BUNDLE) $(MACOS_LEGACY_APP_BUNDLES) $4
	$(MAKE) $2
	AI_FILE_SORTER_DIST_DIR="$(MACOS_DIST_DIR)" bash ./scripts/create_macos_bundle.sh --$5
	AI_FILE_SORTER_DIST_DIR="$(MACOS_DIST_DIR)" REBUILD_BUNDLE_BEFORE_PACKAGE=0 bash ./scripts/create_dmg.sh --$5
	bash $(MACOS_RELEASE_VERIFY_SCRIPT) --bundle "$(MACOS_FULL_BUNDLE_DIR)/AIFileSorter.app" --dmg "$(MACOS_DIST_DIR)/macos-dmg/full/$(notdir $4)" --app-display-name "$7"
endif
else
	@echo "$1 is only supported on macOS."
endif
endef

$(eval $(call MACOS_RELEASE_TEMPLATE,MACOS_RELEASE_M1,MACOS_LLAMA_M1,./bin/m1,./dist/AIFileSorter-M1.dmg,m1,./obj/arm64/m1,AI File Sorter for Mac M1))
$(eval $(call MACOS_RELEASE_TEMPLATE,MACOS_RELEASE_M2,MACOS_LLAMA_M2,./bin/m2,./dist/AIFileSorter-M2-M5.dmg,m2,./obj/arm64/m2,AI File Sorter for Mac M2-M5))
$(eval $(call MACOS_RELEASE_TEMPLATE,MACOS_RELEASE_INTEL,MACOS_LLAMA_INTEL,./bin/intel,./dist/AIFileSorter-Intel.dmg,intel,./obj/x86_64/intel,AI File Sorter for Mac Intel))

MACOS_RELEASE_ALL: MACOS_RELEASE_M1 MACOS_RELEASE_M2
	@printf "\nFinished building AI File Sorter for %s\n" "$(PLATFORM)"

.PHONY: MACOS_RELEASE_LIGHT
MACOS_RELEASE_LIGHT:
ifeq ($(UNAME),Darwin)
	$(MAKE) LIGHT=1 all
	AI_FILE_SORTER_DIST_DIR="$(MACOS_DIST_DIR)" BUNDLE_ARCH="$(MACOS_ARCH)" EXECUTABLE_SRC="$(CURDIR)/bin/light/$(MACOS_ARCH)/aifilesorter" bash ./scripts/create_dmg.sh --light --default
else
	@echo "MACOS_RELEASE_LIGHT is only supported on macOS."
endif

$(TARGET): $(OBJS) $(QRC_OBJ) $(TRANSLATIONS_QRC_OBJ) $(DOC_LIBS) | doc_runtime_libs $(DOC_RUNTIME_DEPS)
	mkdir -p $(BIN_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LIB_DIRS) $(LDFLAGS)
ifeq ($(PLATFORM), Linux)
	@$(MAKE) create_run_wrapper
endif

# Always compare the signature; preserve its mtime when nothing has changed so
# an ordinary incremental build does not recompile or relink the application.
FORCE_BUILD_CONFIG:

$(BUILD_CONFIG_STAMP): Makefile FORCE_BUILD_CONFIG
	mkdir -p $(OBJ_DIR)
	@tmp="$(BUILD_CONFIG_STAMP).tmp.$$$$"; \
	printf '%s\n' \
		'CXX=$(CXX)' \
		'CXX_VERSION=$(CXX_BUILD_VERSION)' \
		'CXXFLAGS=$(CXXFLAGS)' \
		'INCLUDE_DIRS=$(INCLUDE_DIRS)' \
		'LDFLAGS=$(LDFLAGS)' \
		'LIB_DIRS=$(LIB_DIRS)' \
		'QT_VERSION=$(QT_BUILD_VERSION)' \
		'QT_LIBRARY_ROOT=$(QT_BUILD_LIBRARY_ROOT)' \
		'QT_CORE_LIBRARY=$(QT_BUILD_CORE_LIBRARY)' \
		'APP_NAME=$(APP_NAME)' \
		'GGML_PRECOMPILED_SUBDIR=$(GGML_PRECOMPILED_SUBDIR)' \
		'MACOS_ARCH=$(MACOS_ARCH)' \
		'BIN_DIR=$(BIN_DIR)' \
		> "$$tmp"; \
	if [ ! -f "$@" ] || ! cmp -s "$$tmp" "$@"; then \
		mv "$$tmp" "$@"; \
	else \
		rm -f "$$tmp"; \
	fi

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp $(DOC_DEPS_HEADERS) $(BUILD_CONFIG_STAMP)
	mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) $(INCLUDE_DIRS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

ifeq ($(UNAME),Darwin)
$(OBJ_DIR)/%.o: $(SRC_DIR)/%.mm $(DOC_DEPS_HEADERS) $(BUILD_CONFIG_STAMP)
	mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) $(INCLUDE_DIRS) -fobjc-arc -MMD -MP -MF $(@:.o=.d) -c $< -o $@
endif

$(LIBZIP_CONF): $(LIBZIP_LIB)

$(LIBZIP_LIB):
	@echo "Building libzip (vendored)..."
	mkdir -p $(LIBZIP_BUILD_DIR)
	LDFLAGS= cmake -S $(LIBZIP_DIR) -B $(LIBZIP_BUILD_DIR) \
		$(LIBZIP_CMAKE_ARGS) \
		-DCMAKE_EXE_LINKER_FLAGS= \
		-DCMAKE_SHARED_LINKER_FLAGS= \
		-DCMAKE_MODULE_LINKER_FLAGS= \
		-DBUILD_SHARED_LIBS=OFF \
		-DENABLE_BZIP2=OFF \
		-DENABLE_LZMA=OFF \
		-DENABLE_ZSTD=OFF \
		-DENABLE_OPENSSL=OFF \
		-DENABLE_GNUTLS=OFF \
		-DENABLE_MBEDTLS=OFF \
		-DENABLE_COMMONCRYPTO=OFF \
		-DENABLE_WINDOWS_CRYPTO=OFF
	LDFLAGS= cmake --build $(LIBZIP_BUILD_DIR)

doc_runtime_libs:

ifneq ($(wildcard $(PDFIUM_LIB)),)
$(PDFIUM_STAGED_LIB): $(PDFIUM_LIB)
	@echo "Staging PDFium runtime library..."
	mkdir -p $(dir $(PDFIUM_STAGED_LIB))
	cp $(PDFIUM_LIB) $(PDFIUM_STAGED_LIB)
ifeq ($(UNAME), Darwin)
		chmod u+w $(PDFIUM_STAGED_LIB) 2>/dev/null || true
		install_name_tool -id @rpath/libpdfium.dylib $(PDFIUM_STAGED_LIB)
ifeq ($(MACOS_ARCH),x86_64)
		bash $(MACOS_ADHOC_CODESIGN_SCRIPT) "$(PDFIUM_STAGED_LIB)"
endif
endif

$(PDFIUM_STAGED_STAMP): $(PDFIUM_STAGED_LIB)
	touch $@

doc_runtime_libs: $(PDFIUM_STAGED_STAMP)
endif

precompiled_llama:
ifeq ($(UNAME), Darwin)
	@echo "Checking llama.cpp precompiled libraries (multi-variant=$(LLAMA_MULTI_VARIANT))..."
	@if [ -f "./lib/$(GGML_PRECOMPILED_SUBDIR)/libllama.dylib" ]; then \
		echo "Using existing precompiled libs in ./lib/$(GGML_PRECOMPILED_SUBDIR)"; \
	else \
		echo "Building llama.cpp precompiled libraries (multi-variant=$(LLAMA_MULTI_VARIANT))..."; \
		LLAMA_MACOS_MULTI_VARIANT=$(LLAMA_MULTI_VARIANT) LLAMA_PRECOMPILED_DIR=./lib/$(GGML_PRECOMPILED_SUBDIR) ./scripts/build_llama_macos.sh; \
	fi
else
	@echo "precompiled_llama is only supported on macOS."
endif

MACOS_LLAMA_M1:
ifeq ($(UNAME), Darwin)
	@echo "Checking llama.cpp for M1-safe multi-variant CPU backends..."
	@if [ -f "./lib/precompiled-m1/libllama.dylib" ]; then \
		echo "Using existing precompiled libs in ./lib/precompiled-m1"; \
	else \
		echo "Building llama.cpp for M1-safe multi-variant CPU backends..."; \
		LLAMA_MACOS_MULTI_VARIANT=1 LLAMA_PRECOMPILED_DIR=./lib/precompiled-m1 ./scripts/build_llama_macos.sh; \
	fi
	$(MAKE) LLAMA_MULTI_VARIANT=0 GGML_PRECOMPILED_SUBDIR=precompiled-m1 APP_NAME="AI File Sorter for Mac M1" BIN_DIR=./bin/m1 all
else
	@echo "MACOS_LLAMA_M1 is only supported on macOS."
endif

MACOS_LLAMA_M2:
ifeq ($(UNAME), Darwin)
	@echo "Checking llama.cpp for native (fast) Apple Silicon backends..."
	@if [ -f "./lib/precompiled-m2/libllama.dylib" ]; then \
		echo "Using existing precompiled libs in ./lib/precompiled-m2"; \
	else \
		echo "Building llama.cpp for native (fast) Apple Silicon backends..."; \
		LLAMA_MACOS_MULTI_VARIANT=0 LLAMA_PRECOMPILED_DIR=./lib/precompiled-m2 ./scripts/build_llama_macos.sh; \
	fi
	$(MAKE) LLAMA_MULTI_VARIANT=0 GGML_PRECOMPILED_SUBDIR=precompiled-m2 APP_NAME="AI File Sorter for Mac M2-M5" BIN_DIR=./bin/m2 all
else
	@echo "MACOS_LLAMA_M2 is only supported on macOS."
endif

MACOS_LLAMA_INTEL:
ifeq ($(UNAME), Darwin)
	@echo "Checking llama.cpp for Intel (x86_64) macOS backends..."
	@if [ -f "./lib/precompiled-intel/libllama.dylib" ]; then \
		echo "Using existing precompiled libs in ./lib/precompiled-intel"; \
	else \
		echo "Building llama.cpp for Intel (x86_64) macOS backends..."; \
		LLAMA_MACOS_ARCH=x86_64 LLAMA_MACOS_ENABLE_METAL=0 LLAMA_MACOS_MULTI_VARIANT=0 LLAMA_PRECOMPILED_DIR=./lib/precompiled-intel ./scripts/build_llama_macos.sh; \
	fi
	$(MAKE) LLAMA_MULTI_VARIANT=0 GGML_PRECOMPILED_SUBDIR=precompiled-intel APP_NAME="AI File Sorter for Mac Intel" BIN_DIR=./bin/intel MACOS_ARCH=x86_64 all
else
	@echo "MACOS_LLAMA_INTEL is only supported on macOS."
endif

$(OBJ_DIR)/main.o: main.cpp $(DOC_DEPS_HEADERS) $(BUILD_CONFIG_STAMP)
	mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) $(INCLUDE_DIRS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

$(QRC_CPP): $(QRC_FILE) $(QRC_RESOURCES) $(MAKEFILE_SELF)
	mkdir -p $(OBJ_DIR)
	$(RCC) -name app -o $@ $<

$(QRC_OBJ): $(QRC_CPP) $(DOC_DEPS_HEADERS) $(BUILD_CONFIG_STAMP)
	$(CXX) $(CXXFLAGS) $(INCLUDE_DIRS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

$(QM_DIR)/qtbase_%.qm: $(TS_DIR)/qt/qtbase_%.ts
	mkdir -p $(dir $@)
	$(LRELEASE) $< -qm $@

$(QM_DIR)/%.qm: $(TS_DIR)/%.ts
	mkdir -p $(dir $@)
	$(LRELEASE) $< -qm $@

QT_TRANSLATION_LICENSES := $(TS_DIR)/qt/GPL-3.0-only.txt $(TS_DIR)/qt/Qt-GPL-exception-1.0.txt $(TS_DIR)/qt/licenseRule.json $(TS_DIR)/qt/README.md

$(TRANSLATIONS_QRC): $(QM_FILES) $(QT_TRANSLATION_LICENSES) $(MAKEFILE_SELF)
	mkdir -p $(OBJ_DIR)
	@tmp="$@.tmp"; \
	printf '%s\n' '<!DOCTYPE RCC><RCC version="1.0">' '  <qresource prefix="/i18n">' > "$$tmp"; \
	for qm in $(QM_FILES); do \
		printf '    <file alias="%s">i18n/%s</file>\n' "$$(basename "$$qm")" "$$(basename "$$qm")" >> "$$tmp"; \
	done; \
	printf '%s\n' '  </qresource>' '  <qresource prefix="/licenses/qttranslations">' >> "$$tmp"; \
	for license in $(QT_TRANSLATION_LICENSES); do \
		printf '    <file alias="%s">%s</file>\n' "$$(basename "$$license")" "$(CURDIR)/$$license" >> "$$tmp"; \
	done; \
	printf '%s\n' '  </qresource>' '</RCC>' >> "$$tmp"; \
	mv "$$tmp" "$@"

$(TRANSLATIONS_QRC_CPP): $(TRANSLATIONS_QRC) $(QM_FILES) $(MAKEFILE_SELF)
	mkdir -p $(OBJ_DIR)
	$(RCC) -name translations -o $@ $<

$(TRANSLATIONS_QRC_OBJ): $(TRANSLATIONS_QRC_CPP) $(DOC_DEPS_HEADERS) $(BUILD_CONFIG_STAMP)
	$(CXX) $(CXXFLAGS) $(INCLUDE_DIRS) -MMD -MP -MF $(@:.o=.d) -c $< -o $@

clean:
	rm -rf $(OBJ_ROOT) $(BIN_DIR)

create_run_wrapper:
	@mkdir -p $(BIN_DIR)
	@python3 scripts/gen_run_wrapper.py \
		--mode dev \
		--binary '$(WRAPPED_BINARY)' \
		$(if $(filter 1,$(LIGHT)),--light) \
		--output '$(BIN_DIR)/run_aifilesorter.sh'
	@chmod 755 $(BIN_DIR)/run_aifilesorter.sh

install: $(TARGET)
ifeq ($(PLATFORM), Linux)
	@echo "Installing runtime payload into $(INSTALL_LIB_DIR)..."
	mkdir -p $(INSTALL_LIB_DIR)/bin
	mkdir -p $(INSTALL_LIB_DIR)/lib
	cp $(TARGET) $(INSTALL_LIB_DIR)/bin/$(WRAPPED_BINARY)
ifeq ($(LIGHT),1)
	cp $(BIN_DIR)/BackendPacks.json $(BIN_DIR)/install_local_backends.py $(INSTALL_LIB_DIR)/bin/
	mkdir -p $(INSTALL_LIB_DIR)/lib/$(GGML_PRECOMPILED_SUBDIR)
else
	rm -rf $(INSTALL_LIB_DIR)/lib/$(GGML_PRECOMPILED_SUBDIR)
	cp -a lib/$(GGML_PRECOMPILED_SUBDIR) $(INSTALL_LIB_DIR)/lib/
endif
	if [ -f ../external/pdfium/linux-x64/lib/libpdfium.so ]; then \
		cp ../external/pdfium/linux-x64/lib/libpdfium.so $(INSTALL_LIB_DIR)/lib/$(GGML_PRECOMPILED_SUBDIR)/; \
	fi
	@echo "Installing launcher script to $(INSTALL_DIR)..."
	mkdir -p $(INSTALL_DIR)
	@python3 scripts/gen_run_wrapper.py \
		--mode install \
		$(if $(filter 1,$(LIGHT)),--light) \
		--install-app-dir '$(INSTALL_LIB_DIR)' \
		--binary '$(WRAPPED_BINARY)' \
		--output '$(INSTALL_DIR)/run_aifilesorter.sh'
	chmod 755 $(INSTALL_DIR)/run_aifilesorter.sh
	ln -sf $(INSTALL_DIR)/run_aifilesorter.sh $(INSTALL_DIR)/aifilesorter
	@echo "Installation complete."

else ifeq ($(PLATFORM), MacOS)
	@echo "Installing binary to $(INSTALL_DIR)..."
	mkdir -p $(INSTALL_DIR)
	cp $(TARGET) $(INSTALL_DIR)/aifilesorter

	@echo "Installing libraries to $(INSTALL_LIB_DIR)..."
	mkdir -p $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libggml-base.dylib $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libggml-blas.dylib $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libggml-cpu.dylib $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libggml-metal.dylib $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libggml.dylib $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libmtmd.dylib $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libllama.dylib $(INSTALL_LIB_DIR)
	cp lib/$(GGML_PRECOMPILED_SUBDIR)/libllama-common.dylib $(INSTALL_LIB_DIR)
	ln -sf libllama-common.dylib $(INSTALL_LIB_DIR)/libllama-common.0.dylib
	if [ -n "$(PDFIUM_LIB)" ] && [ -f "$(PDFIUM_LIB)" ]; then \
		cp "$(PDFIUM_LIB)" $(INSTALL_LIB_DIR); \
	fi

	install_name_tool -add_rpath $(INSTALL_LIB_DIR) $(INSTALL_DIR)/aifilesorter
ifeq ($(MACOS_ARCH),x86_64)
	bash $(MACOS_ADHOC_CODESIGN_SCRIPT) "$(INSTALL_DIR)/aifilesorter"
endif

	@echo "macOS installation complete."
endif

uninstall:
ifeq ($(PLATFORM), Linux)
	@echo "Uninstalling aifilesorter binary and libraries..."

	@echo "Removing binary from /usr/local/bin..."
	rm -f /usr/local/bin/aifilesorter

	@echo "Removing libraries from /usr/local/lib/aifilesorter..."
	rm -rf /usr/local/lib/aifilesorter

	@echo "Removing ld config file..."
	rm -f /etc/ld.so.conf.d/aifilesorter.conf

	@echo "Running ldconfig..."
	ldconfig

	@echo "Core uninstallation complete."

	@bash -c 'read -p "Do you also want to delete the downloaded local LLM models in ~/.local/share/aifilesorter/llms/? [y/N] " ans; \
		if [ "$$ans" = "y" ] || [ "$$ans" = "Y" ]; then \
			echo "Deleting ~/.local/share/aifilesorter/llms/..."; \
			rm -rf "$$HOME/.local/share/aifilesorter/llms"; \
		else \
			echo "Keeping downloaded models."; \
		fi'


else ifeq ($(PLATFORM), MacOS)
	@echo "Uninstalling aifilesorter binary and libraries on macOS..."

	@echo "Removing binary from $(INSTALL_DIR)..."
	rm -f $(INSTALL_DIR)/aifilesorter

	@echo "Removing installed libraries..."
	rm -rf $(INSTALL_LIB_DIR)

	@echo "Core uninstallation complete."

	@read -p "Do you also want to delete the downloaded local LLM models in ~/Library/Application\ Support/aifilesorter/llms/? [y/N] " ans; \
	if [ "$$ans" = "y" ] || [ "$$ans" = "Y" ]; then \
		echo "Deleting ~/Library/Application Support/aifilesorter/llms/..."; \
		rm -rf "$$HOME/Library/Application Support/aifilesorter/llms"; \
	else \
		echo "Keeping downloaded models."; \
	fi
endif

-include $(DEPS)
