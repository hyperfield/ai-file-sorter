cmake_minimum_required(VERSION 3.21)

# Set the deployment target before compiler detection, including caches with an empty target.
# Floating-point std::from_chars requires macOS 26 in Apple's standard library.
if(CMAKE_HOST_APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    if(NOT "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
        set(_aifs_macos_deployment_target "$ENV{MACOSX_DEPLOYMENT_TARGET}")
    else()
        set(_aifs_macos_deployment_target "26.0")
    endif()
    set(CMAKE_OSX_DEPLOYMENT_TARGET "${_aifs_macos_deployment_target}" CACHE STRING
        "Minimum macOS deployment version" FORCE)
endif()

project(AIFileSorter LANGUAGES CXX)

if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "26.0")
    message(FATAL_ERROR "AI File Sorter requires macOS 26.0 or later. Set CMAKE_OSX_DEPLOYMENT_TARGET to 26.0 or newer.")
endif()

# C++ standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(CMAKE_OBJCXX_EXTENSIONS OFF)
    find_library(AIFS_FOUNDATION_FRAMEWORK Foundation REQUIRED)
    find_library(AIFS_METAL_FRAMEWORK Metal REQUIRED)
    find_library(AIFS_COREGRAPHICS_FRAMEWORK CoreGraphics REQUIRED)
endif()

option(AI_FILE_SORTER_BUILD_TESTS "Build unit tests (requires Catch2 submodule)" OFF)
option(AI_FILE_SORTER_LIGHT "Omit local runtimes and allow API use before backend setup." OFF)
if(AI_FILE_SORTER_LIGHT)
    if((WIN32 AND NOT MSVC) OR (NOT WIN32 AND NOT APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux"))
        message(FATAL_ERROR "AI_FILE_SORTER_LIGHT requires macOS, Linux or Windows with MSVC delay loading.")
    endif()
    add_compile_definitions(AI_FILE_SORTER_LIGHT)
    if(APPLE)
        add_compile_definitions(GGML_USE_METAL)
    endif()
endif()
option(AI_FILE_SORTER_ENABLE_LIVE_LLM_TESTS
    "Register opt-in headless tests that run real local LLM models against real files." OFF)
option(AI_FILE_SORTER_REQUIRE_EMBEDDED_PDF_BACKEND
    "Require vendored PDFium for PDF extraction instead of silently falling back to external CLI tools." ON)
option(AI_FILE_SORTER_ENABLE_PLUGIN_ENTITLEMENT_DEV_BYPASS
    "Enable an environment-variable development bypass for plugin entitlement checks." OFF)
option(AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD
    "Build a Linux repository-friendly profile with local plugins only and no in-app plugin handout." OFF)
option(AI_FILE_SORTER_ENABLE_REMOTE_PLUGIN_CATALOGS
    "Enable remote plugin catalog checks, downloads, and catalog-delivered plugin updates." ON)
option(AI_FILE_SORTER_ENABLE_COMMERCIAL_PLUGIN_ACTIONS
    "Enable in-app licensed plugin obtain and activation actions." ON)
set(AI_FILE_SORTER_UPDATE_MODE "PLATFORM_DEFAULT" CACHE STRING
    "Updater behavior for this build: PLATFORM_DEFAULT, AUTO_INSTALL, NOTIFY_ONLY, or DISABLED")
set_property(CACHE AI_FILE_SORTER_UPDATE_MODE PROPERTY STRINGS
    PLATFORM_DEFAULT AUTO_INSTALL NOTIFY_ONLY DISABLED)
set(AI_FILE_SORTER_WINDOWS_PACKAGE_KIND "STANDARD" CACHE STRING
    "Windows packaging target: STANDARD, MSIX, or STANDALONE")
set_property(CACHE AI_FILE_SORTER_WINDOWS_PACKAGE_KIND PROPERTY STRINGS
    STANDARD MSIX STANDALONE)
if(WIN32 AND AI_FILE_SORTER_LIGHT AND
   NOT AI_FILE_SORTER_WINDOWS_PACKAGE_KIND MATCHES "^(STANDARD|STANDALONE)$")
    message(FATAL_ERROR
        "AI_FILE_SORTER_LIGHT supports STANDARD and STANDALONE packaging only.")
endif()
if(WIN32 AND AI_FILE_SORTER_LIGHT AND AI_FILE_SORTER_WINDOWS_PACKAGE_KIND STREQUAL "STANDALONE")
    set_source_files_properties(lib/UpdateFeed.cpp PROPERTIES COMPILE_DEFINITIONS AI_FILE_SORTER_WINDOWS_LIGHT_PORTABLE)
endif()
if(AI_FILE_SORTER_LIGHT AND (APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR AI_FILE_SORTER_WINDOWS_PACKAGE_KIND STREQUAL "STANDARD"))
    add_compile_definitions(AI_FILE_SORTER_LIGHT_USER_BACKENDS)
endif()
set(AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL
    "https://filesorter.app/download/plugins/storage/catalog.json"
    CACHE STRING
    "Default remote storage plugin catalog URL baked into the application build.")
set(AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_CATALOG_URL
    "https://filesorter.app/api/plugins/folder-structures/catalog/"
    CACHE STRING
    "Default remote folder-structure plugin catalog URL baked into the application build.")
set(_aifs_folder_structure_plugin_public_keys_default "")
if(DEFINED ENV{AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS})
    set(_aifs_folder_structure_plugin_public_keys_default "$ENV{AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS}")
endif()
set(AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS
    "${_aifs_folder_structure_plugin_public_keys_default}"
    CACHE STRING
    "Trusted folder-structure plugin Ed25519 public keys as key-id:base64 entries separated by comma or semicolon.")
set(_aifs_storage_plugin_public_keys_default "")
if(DEFINED ENV{AI_FILE_SORTER_STORAGE_PLUGIN_PUBLIC_KEYS})
    set(_aifs_storage_plugin_public_keys_default "$ENV{AI_FILE_SORTER_STORAGE_PLUGIN_PUBLIC_KEYS}")
endif()
set(AI_FILE_SORTER_STORAGE_PLUGIN_PUBLIC_KEYS
    "${_aifs_storage_plugin_public_keys_default}"
    CACHE STRING
    "Trusted storage plugin package Ed25519 public keys as key-id:base64 entries separated by comma or semicolon.")
set(_aifs_plugin_entitlement_public_keys_default "")
if(DEFINED ENV{AI_FILE_SORTER_PLUGIN_ENTITLEMENT_PUBLIC_KEYS})
    set(_aifs_plugin_entitlement_public_keys_default "$ENV{AI_FILE_SORTER_PLUGIN_ENTITLEMENT_PUBLIC_KEYS}")
endif()
set(AI_FILE_SORTER_PLUGIN_ENTITLEMENT_PUBLIC_KEYS
    "${_aifs_plugin_entitlement_public_keys_default}"
    CACHE STRING
    "Trusted plugin entitlement Ed25519 public keys as key-id:base64 entries separated by comma or semicolon.")

if(AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(WARNING
            "AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD is intended for Linux distro packaging, "
            "but the current target system is '${CMAKE_SYSTEM_NAME}'.")
    endif()
    set(AI_FILE_SORTER_ENABLE_REMOTE_PLUGIN_CATALOGS OFF CACHE BOOL
        "Enable remote plugin catalog checks, downloads, and catalog-delivered plugin updates." FORCE)
    set(AI_FILE_SORTER_ENABLE_COMMERCIAL_PLUGIN_ACTIONS OFF CACHE BOOL
        "Enable in-app licensed plugin obtain and activation actions." FORCE)
endif()

if(NOT DEFINED AI_FILE_SORTER_PDF_BACKEND)
    if(AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD)
        set(_aifs_default_pdf_backend "pdftotext")
    elseif(AI_FILE_SORTER_REQUIRE_EMBEDDED_PDF_BACKEND)
        set(_aifs_default_pdf_backend "embedded-pdfium")
    else()
        set(_aifs_default_pdf_backend "auto")
    endif()
    set(AI_FILE_SORTER_PDF_BACKEND "${_aifs_default_pdf_backend}" CACHE STRING
        "PDF extraction backend: embedded-pdfium, system-pdfium, pdftotext, or auto")
else()
    set(AI_FILE_SORTER_PDF_BACKEND "${AI_FILE_SORTER_PDF_BACKEND}" CACHE STRING
        "PDF extraction backend: embedded-pdfium, system-pdfium, pdftotext, or auto")
endif()
set_property(CACHE AI_FILE_SORTER_PDF_BACKEND PROPERTY STRINGS
    embedded-pdfium system-pdfium pdftotext auto)
set(_aifs_allowed_pdf_backends embedded-pdfium system-pdfium pdftotext auto)
list(FIND _aifs_allowed_pdf_backends "${AI_FILE_SORTER_PDF_BACKEND}" _aifs_pdf_backend_index)
if(_aifs_pdf_backend_index EQUAL -1)
    message(FATAL_ERROR
        "Unsupported AI_FILE_SORTER_PDF_BACKEND='${AI_FILE_SORTER_PDF_BACKEND}'. "
        "Expected embedded-pdfium, system-pdfium, pdftotext, or auto.")
endif()

if(NOT DEFINED AI_FILE_SORTER_LLAMA_PROVIDER)
    if(WIN32)
        set(_aifs_default_llama_provider "precompiled")
    elseif(AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD)
        set(_aifs_default_llama_provider "system")
    else()
        set(_aifs_default_llama_provider "bundled-source")
    endif()
    set(AI_FILE_SORTER_LLAMA_PROVIDER "${_aifs_default_llama_provider}" CACHE STRING
        "llama.cpp provider: precompiled, bundled-source, or system")
else()
    set(AI_FILE_SORTER_LLAMA_PROVIDER "${AI_FILE_SORTER_LLAMA_PROVIDER}" CACHE STRING
        "llama.cpp provider: precompiled, bundled-source, or system")
endif()
set_property(CACHE AI_FILE_SORTER_LLAMA_PROVIDER PROPERTY STRINGS
    precompiled bundled-source system)
set(_aifs_allowed_llama_providers precompiled bundled-source system)
if(WIN32 AND AI_FILE_SORTER_LIGHT AND NOT AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "precompiled")
    message(FATAL_ERROR "AI_FILE_SORTER_LIGHT requires AI_FILE_SORTER_LLAMA_PROVIDER=precompiled.")
endif()
list(FIND _aifs_allowed_llama_providers "${AI_FILE_SORTER_LLAMA_PROVIDER}" _aifs_llama_provider_index)
if(_aifs_llama_provider_index EQUAL -1)
    message(FATAL_ERROR
        "Unsupported AI_FILE_SORTER_LLAMA_PROVIDER='${AI_FILE_SORTER_LLAMA_PROVIDER}'. "
        "Expected precompiled, bundled-source, or system.")
endif()

set(AI_FILE_SORTER_LLAMA_BACKENDS "cpu" CACHE STRING
    "Semicolon- or comma-separated llama.cpp backend set expected by this package: cpu, vulkan, cuda")
string(REPLACE "," ";" _aifs_llama_backend_list "${AI_FILE_SORTER_LLAMA_BACKENDS}")
list(REMOVE_DUPLICATES _aifs_llama_backend_list)
list(FIND _aifs_llama_backend_list "cpu" _aifs_llama_cpu_backend_index)
if(_aifs_llama_cpu_backend_index EQUAL -1)
    message(FATAL_ERROR "AI_FILE_SORTER_LLAMA_BACKENDS must include 'cpu'.")
endif()
foreach(_aifs_llama_backend IN LISTS _aifs_llama_backend_list)
    if(NOT _aifs_llama_backend MATCHES "^(cpu|vulkan|cuda)$")
        message(FATAL_ERROR
            "Unsupported AI_FILE_SORTER_LLAMA_BACKENDS entry '${_aifs_llama_backend}'. "
            "Expected only cpu, vulkan, and cuda.")
    endif()
endforeach()
if(AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD
   AND AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "precompiled")
    message(FATAL_ERROR
        "AI_FILE_SORTER_LLAMA_PROVIDER=precompiled is not allowed with "
        "AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD=ON.")
endif()

set(_aifs_effective_update_mode "${AI_FILE_SORTER_UPDATE_MODE}")
if(_aifs_effective_update_mode STREQUAL "PLATFORM_DEFAULT")
    if(WIN32 AND NOT (AI_FILE_SORTER_LIGHT AND AI_FILE_SORTER_WINDOWS_PACKAGE_KIND STREQUAL "STANDALONE"))
        set(_aifs_effective_update_mode "AUTO_INSTALL")
    else()
        set(_aifs_effective_update_mode "NOTIFY_ONLY")
    endif()
endif()

set(_aifs_allowed_update_modes AUTO_INSTALL NOTIFY_ONLY DISABLED)
list(FIND _aifs_allowed_update_modes "${_aifs_effective_update_mode}" _aifs_update_mode_index)
if(_aifs_update_mode_index EQUAL -1)
    message(FATAL_ERROR
        "Unsupported AI_FILE_SORTER_UPDATE_MODE='${AI_FILE_SORTER_UPDATE_MODE}'. "
        "Expected PLATFORM_DEFAULT, AUTO_INSTALL, NOTIFY_ONLY, or DISABLED.")
endif()

if(_aifs_effective_update_mode STREQUAL "AUTO_INSTALL")
    set(AI_FILE_SORTER_UPDATE_MODE_DEFINE AI_FILE_SORTER_UPDATE_MODE_AUTO_INSTALL)
elseif(_aifs_effective_update_mode STREQUAL "NOTIFY_ONLY")
    set(AI_FILE_SORTER_UPDATE_MODE_DEFINE AI_FILE_SORTER_UPDATE_MODE_NOTIFY_ONLY)
else()
    set(AI_FILE_SORTER_UPDATE_MODE_DEFINE AI_FILE_SORTER_UPDATE_MODE_DISABLED)
endif()

if(DEFINED VCPKG_INSTALLED_DIR AND NOT "${VCPKG_INSTALLED_DIR}" STREQUAL "")
    set(AIFS_VCPKG_INSTALLED_ROOT "${VCPKG_INSTALLED_DIR}")
else()
    set(AIFS_VCPKG_INSTALLED_ROOT "${CMAKE_BINARY_DIR}/vcpkg_installed")
endif()

message(STATUS "AI File Sorter updater mode: ${_aifs_effective_update_mode}")
message(STATUS "AI File Sorter distro repository build: ${AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD}")
message(STATUS "AI File Sorter remote plugin catalogs: ${AI_FILE_SORTER_ENABLE_REMOTE_PLUGIN_CATALOGS}")
message(STATUS "AI File Sorter licensed plugin actions: ${AI_FILE_SORTER_ENABLE_COMMERCIAL_PLUGIN_ACTIONS}")
message(STATUS "AI File Sorter PDF backend: ${AI_FILE_SORTER_PDF_BACKEND}")
message(STATUS "AI File Sorter llama.cpp provider: ${AI_FILE_SORTER_LLAMA_PROVIDER}")
message(STATUS "AI File Sorter llama.cpp backends: ${_aifs_llama_backend_list}")

set(_aifs_effective_windows_package_kind "")
set(_aifs_windows_enable_starter FALSE)
set(_aifs_windows_main_output_name "aifilesorter")
if(WIN32)
    set(_aifs_effective_windows_package_kind "${AI_FILE_SORTER_WINDOWS_PACKAGE_KIND}")
    set(_aifs_allowed_windows_package_kinds STANDARD MSIX STANDALONE)
    list(FIND _aifs_allowed_windows_package_kinds
        "${_aifs_effective_windows_package_kind}"
        _aifs_windows_package_kind_index)
    if(_aifs_windows_package_kind_index EQUAL -1)
        message(FATAL_ERROR
            "Unsupported AI_FILE_SORTER_WINDOWS_PACKAGE_KIND='${AI_FILE_SORTER_WINDOWS_PACKAGE_KIND}'. "
            "Expected STANDARD, MSIX, or STANDALONE.")
    endif()

    if(NOT _aifs_effective_windows_package_kind STREQUAL "MSIX")
        set(_aifs_windows_enable_starter TRUE)
        set(_aifs_windows_main_output_name "aifilesorter-bin")
    endif()

    message(STATUS "AI File Sorter Windows package kind: ${_aifs_effective_windows_package_kind}")
endif()

include(CheckSymbolExists)
include(CheckCXXSourceCompiles)
include(GNUInstallDirs)

if(WIN32)
    set(_aifs_windows_powershell_candidates
        "$ENV{ProgramW6432}/PowerShell/7/pwsh.exe"
        "$ENV{ProgramFiles}/PowerShell/7/pwsh.exe"
        "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe")
    set(_aifs_windows_powershell "")
    foreach(_aifs_windows_powershell_candidate IN LISTS _aifs_windows_powershell_candidates)
        if(EXISTS "${_aifs_windows_powershell_candidate}")
            set(_aifs_windows_powershell "${_aifs_windows_powershell_candidate}")
            break()
        endif()
    endforeach()
    if(NOT _aifs_windows_powershell)
        find_program(_aifs_windows_powershell NAMES powershell.exe powershell pwsh.exe pwsh)
    endif()
    if(_aifs_windows_powershell MATCHES "([/\\\\])WindowsApps([/\\\\])")
        set(_aifs_windows_powershell "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe")
    endif()
    if(_aifs_windows_powershell AND EXISTS "${_aifs_windows_powershell}")
        set(POWERSHELL_EXECUTABLE "${_aifs_windows_powershell}" CACHE FILEPATH
            "PowerShell executable used for Windows resource generation" FORCE)
        set(Z_VCPKG_POWERSHELL_PATH "${_aifs_windows_powershell}" CACHE INTERNAL
            "The path to the PowerShell implementation to use." FORCE)
    endif()
endif()

function(aifs_find_required_package package_name)
    find_package(${package_name} ${ARGN} QUIET)
    if(${package_name}_FOUND)
        return()
    endif()

    if(WIN32)
        message(FATAL_ERROR
            "Could not find package '${package_name}'. On Windows, AI File Sorter source/test builds "
            "expect third-party dependencies from the vcpkg manifest in app/vcpkg.json. "
            "Re-run CMake from a Visual Studio Developer PowerShell with a writable vcpkg clone and your Qt 6 MSVC kit, for example:\n"
            "  $env:VCPKG_ROOT = \"D:/path/to/vcpkg\"\n"
            "  $qt = \"C:/Qt/6.6.3/msvc2019_64\"\n"
            "  $toolchain = Join-Path $env:VCPKG_ROOT \"scripts/buildsystems/vcpkg.cmake\"\n"
            "  cmake -S app -B build-tests -G \"Ninja\" "
            "-DCMAKE_PREFIX_PATH=$qt "
            "\"-DCMAKE_TOOLCHAIN_FILE=$toolchain\" "
            "-DVCPKG_MANIFEST_DIR=app "
            "-DVCPKG_TARGET_TRIPLET=x64-windows "
            "-DAI_FILE_SORTER_BUILD_TESTS=ON "
            "-DAI_FILE_SORTER_REQUIRE_MEDIAINFOLIB=ON\n"
            "The README Windows build and testing sections include the matching PowerShell example.")
    endif()

    find_package(${package_name} ${ARGN} REQUIRED)
endfunction()

function(aifs_apply_update_mode target_name)
    target_compile_definitions(${target_name} PRIVATE ${AI_FILE_SORTER_UPDATE_MODE_DEFINE})
endfunction()

function(aifs_apply_named_update_mode target_name update_mode)
    if(update_mode STREQUAL "AUTO_INSTALL")
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_UPDATE_MODE_AUTO_INSTALL)
    elseif(update_mode STREQUAL "NOTIFY_ONLY")
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_UPDATE_MODE_NOTIFY_ONLY)
    elseif(update_mode STREQUAL "DISABLED")
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_UPDATE_MODE_DISABLED)
    else()
        message(FATAL_ERROR
            "Unsupported explicit updater mode '${update_mode}' for target '${target_name}'.")
    endif()
endfunction()

function(aifs_apply_expected_update_mode target_name update_mode)
    if(update_mode STREQUAL "AUTO_INSTALL")
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_EXPECTED_UPDATE_MODE_AUTO_INSTALL)
    elseif(update_mode STREQUAL "NOTIFY_ONLY")
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_EXPECTED_UPDATE_MODE_NOTIFY_ONLY)
    elseif(update_mode STREQUAL "DISABLED")
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_EXPECTED_UPDATE_MODE_DISABLED)
    else()
        message(FATAL_ERROR
            "Unsupported expected updater mode '${update_mode}' for target '${target_name}'.")
    endif()
endfunction()

function(aifs_apply_plugin_build_config target_name)
    if(AI_FILE_SORTER_DISTRO_REPOSITORY_BUILD)
        target_compile_definitions(${target_name} PRIVATE AIFS_DISTRO_REPOSITORY_BUILD)
    endif()
    if(NOT AI_FILE_SORTER_ENABLE_REMOTE_PLUGIN_CATALOGS)
        target_compile_definitions(${target_name} PRIVATE AIFS_REMOTE_PLUGIN_CATALOGS_DISABLED)
    endif()
    if(NOT AI_FILE_SORTER_ENABLE_COMMERCIAL_PLUGIN_ACTIONS)
        target_compile_definitions(${target_name} PRIVATE AIFS_COMMERCIAL_PLUGIN_ACTIONS_DISABLED)
    endif()
endfunction()

if(WIN32)
    set(AIFS_COPY_QT_PLUGINS_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/cmake/aifs-copy-qt-plugins.cmake")
    file(GENERATE OUTPUT "${AIFS_COPY_QT_PLUGINS_SCRIPT}" CONTENT [=[
if(AIFS_QT_PLUGIN_CONFIG STREQUAL "Debug")
    set(_aifs_qt_plugin_roots
        "${AIFS_QT_PLUGIN_BASE}/debug/Qt6/plugins"
        "${AIFS_QT_PLUGIN_BASE}/Qt6/plugins"
        "${AIFS_QT_PLUGIN_BASE}/debug/plugins"
        "${AIFS_QT_PLUGIN_BASE}/plugins")
else()
    set(_aifs_qt_plugin_roots
        "${AIFS_QT_PLUGIN_BASE}/Qt6/plugins"
        "${AIFS_QT_PLUGIN_BASE}/plugins"
        "${AIFS_QT_PLUGIN_BASE}/debug/Qt6/plugins"
        "${AIFS_QT_PLUGIN_BASE}/debug/plugins")
endif()

set(_aifs_qt_plugin_root "")
foreach(_aifs_qt_plugin_candidate IN LISTS _aifs_qt_plugin_roots)
    if(EXISTS "${_aifs_qt_plugin_candidate}")
        set(_aifs_qt_plugin_root "${_aifs_qt_plugin_candidate}")
        break()
    endif()
endforeach()

if(NOT _aifs_qt_plugin_root)
    message(WARNING
        "Qt plugin root not found under '${AIFS_QT_PLUGIN_BASE}' for configuration "
        "'${AIFS_QT_PLUGIN_CONFIG}'. The application may fail to start without "
        "platform plugins.")
    return()
endif()

foreach(_aifs_qt_plugin_subdir IN ITEMS platforms styles imageformats networkinformation tls)
    set(_aifs_qt_plugin_src_dir "${_aifs_qt_plugin_root}/${_aifs_qt_plugin_subdir}")
    if(EXISTS "${_aifs_qt_plugin_src_dir}")
        file(GLOB _aifs_qt_plugin_dlls LIST_DIRECTORIES FALSE "${_aifs_qt_plugin_src_dir}/*.dll")
        if(_aifs_qt_plugin_dlls)
            file(MAKE_DIRECTORY "${AIFS_QT_PLUGIN_DEST}/${_aifs_qt_plugin_subdir}")
            file(COPY ${_aifs_qt_plugin_dlls} DESTINATION "${AIFS_QT_PLUGIN_DEST}/${_aifs_qt_plugin_subdir}")
        endif()
    endif()
endforeach()
]=])
endif()

function(aifs_stage_windows_qt_plugins target_name)
    if(NOT WIN32 OR NOT VCPKG_TARGET_TRIPLET OR NOT DEFINED AIFS_COPY_QT_PLUGINS_SCRIPT)
        return()
    endif()

    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DAIFS_QT_PLUGIN_BASE=${AIFS_VCPKG_INSTALLED_ROOT}/${VCPKG_TARGET_TRIPLET}"
            "-DAIFS_QT_PLUGIN_DEST=$<TARGET_FILE_DIR:${target_name}>"
            "-DAIFS_QT_PLUGIN_CONFIG=$<CONFIG>"
            -P "${AIFS_COPY_QT_PLUGINS_SCRIPT}"
        VERBATIM
    )
endfunction()

if(WIN32)
    set(AIFS_COPY_WEBP_RUNTIME_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/cmake/aifs-copy-webp-runtime.cmake")
    file(GENERATE OUTPUT "${AIFS_COPY_WEBP_RUNTIME_SCRIPT}" CONTENT [=[
set(_aifs_webp_runtime_roots "")
if(AIFS_WEBP_RUNTIME_CONFIG STREQUAL "Debug")
    list(APPEND _aifs_webp_runtime_roots
        "${AIFS_WEBP_RUNTIME_BASE}/debug/bin"
        "${AIFS_WEBP_RUNTIME_BASE}/bin")
else()
    list(APPEND _aifs_webp_runtime_roots
        "${AIFS_WEBP_RUNTIME_BASE}/bin"
        "${AIFS_WEBP_RUNTIME_BASE}/debug/bin")
endif()

foreach(_aifs_webp_runtime_root IN LISTS _aifs_webp_runtime_roots)
    if(EXISTS "${_aifs_webp_runtime_root}")
        file(GLOB _aifs_webp_runtime_dlls LIST_DIRECTORIES FALSE
            "${_aifs_webp_runtime_root}/libwebp*.dll"
            "${_aifs_webp_runtime_root}/webp*.dll")
        if(_aifs_webp_runtime_dlls)
            file(COPY ${_aifs_webp_runtime_dlls} DESTINATION "${AIFS_WEBP_RUNTIME_DEST}")
            return()
        endif()
    endif()
endforeach()
]=])
endif()

function(aifs_stage_windows_webp_runtime target_name)
    if(NOT WIN32 OR NOT VCPKG_TARGET_TRIPLET OR NOT DEFINED AIFS_COPY_WEBP_RUNTIME_SCRIPT)
        return()
    endif()

    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DAIFS_WEBP_RUNTIME_BASE=${AIFS_VCPKG_INSTALLED_ROOT}/${VCPKG_TARGET_TRIPLET}"
            "-DAIFS_WEBP_RUNTIME_DEST=$<TARGET_FILE_DIR:${target_name}>"
            "-DAIFS_WEBP_RUNTIME_CONFIG=$<CONFIG>"
            -P "${AIFS_COPY_WEBP_RUNTIME_SCRIPT}"
        VERBATIM
    )
endfunction()

# Prefer MSVC on Windows if available
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    add_definitions(-D_CRT_SECURE_NO_WARNINGS)
    # Keep MSVC worker processes busy within each project in addition to
    # the top-level cmake --build --parallel job scheduling.
    add_compile_options(
        "$<$<COMPILE_LANGUAGE:C>:/MP>"
        "$<$<COMPILE_LANGUAGE:CXX>:/MP>"
        "$<$<COMPILE_LANGUAGE:C>:/utf-8>"
        "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>"
    )
endif()

if(APPLE)
    set(_aifs_macos_arches "${CMAKE_OSX_ARCHITECTURES}")
    if(NOT _aifs_macos_arches)
        set(_aifs_macos_arches "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    if(_aifs_macos_arches MATCHES "(^|;)(arm64|aarch64)($|;)")
        # Qt 6 headers on newer Apple SDKs require arm_acle.h for __yield().
        add_compile_options(
            "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:-include>"
            "$<$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>:arm_acle.h>"
        )
    endif()
endif()

# Qt6
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)
find_package(Qt6LinguistTools CONFIG QUIET)
if(NOT Qt6LinguistTools_FOUND)
    set(_aifs_qttools_hints "")
    if(DEFINED ENV{HOMEBREW_PREFIX} AND NOT "$ENV{HOMEBREW_PREFIX}" STREQUAL "")
        list(APPEND _aifs_qttools_hints "$ENV{HOMEBREW_PREFIX}/opt/qttools")
    endif()
    list(APPEND _aifs_qttools_hints /opt/homebrew/opt/qttools /usr/local/opt/qttools)
    if(DEFINED Qt6_DIR AND NOT "${Qt6_DIR}" STREQUAL "")
        get_filename_component(_aifs_qt6_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
        list(APPEND _aifs_qttools_hints "${_aifs_qt6_prefix}")
    endif()
    list(REMOVE_DUPLICATES _aifs_qttools_hints)
    foreach(_aifs_qttools_hint IN LISTS _aifs_qttools_hints)
        if(EXISTS "${_aifs_qttools_hint}/lib/cmake/Qt6LinguistTools/Qt6LinguistToolsConfig.cmake")
            list(APPEND CMAKE_PREFIX_PATH "${_aifs_qttools_hint}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES CMAKE_PREFIX_PATH)
    find_package(Qt6LinguistTools CONFIG QUIET)
    if(NOT Qt6LinguistTools_FOUND)
        message(FATAL_ERROR
            "Qt6LinguistTools development files are required, including for the translation tests. "
            "On Debian/Ubuntu install qt6-tools-dev and qt6-l10n-tools; "
            "on macOS install qttools, or add its prefix to CMAKE_PREFIX_PATH.")
    endif()
endif()

# Third-party deps (resolved best via vcpkg on Windows)
aifs_find_required_package(CURL)
if(APPLE)
    # Execute the same policy used by every HTTP client against the selected
    # libcurl. Finding headers/libraries alone does not establish native trust.
    unset(AIFS_CURL_TRUST_RUN CACHE)
    unset(AIFS_CURL_TRUST_COMPILED CACHE)
    try_run(AIFS_CURL_TRUST_RUN AIFS_CURL_TRUST_COMPILED
        "${CMAKE_CURRENT_BINARY_DIR}/curl-trust-check"
        SOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/scripts/curl_tls_probe.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/CurlTls.cpp"
        CMAKE_FLAGS
            "-DINCLUDE_DIRECTORIES=${CMAKE_CURRENT_SOURCE_DIR}/include"
            "-DCMAKE_CXX_STANDARD=20"
        LINK_LIBRARIES CURL::libcurl
        COMPILE_OUTPUT_VARIABLE _aifs_curl_trust_compile_output
        RUN_OUTPUT_VARIABLE _aifs_curl_trust_output
    )
    if(NOT AIFS_CURL_TRUST_COMPILED OR NOT "${AIFS_CURL_TRUST_RUN}" STREQUAL "0")
        message(FATAL_ERROR
            "macOS requires libcurl with Apple native certificate verification "
            "(active Secure Transport; AppleSecTrust alone is insufficient). "
            "Select the macOS SDK/system libcurl; clear a cached CURL_ROOT and "
            "reconfigure. No bundled-CA fallback is used.\n"
            "${_aifs_curl_trust_compile_output}\n${_aifs_curl_trust_output}")
    endif()
    message(STATUS "Verified macOS native TLS trust: ${_aifs_curl_trust_output}")
endif()
aifs_find_required_package(OpenSSL)
aifs_find_required_package(TIFF 4.3)
aifs_find_required_package(SQLite3)
if(TARGET SQLite3::SQLite3)
    set(AIFS_SQLITE_TARGET SQLite3::SQLite3)
elseif(TARGET SQLite::SQLite3)
    set(AIFS_SQLITE_TARGET SQLite::SQLite3)
elseif(TARGET unofficial::sqlite3::sqlite3)
    set(AIFS_SQLITE_TARGET unofficial::sqlite3::sqlite3)
elseif(SQLite3_LIBRARIES)
    add_library(AIFS::SQLite3 INTERFACE IMPORTED)
    target_link_libraries(AIFS::SQLite3 INTERFACE ${SQLite3_LIBRARIES})
    if(SQLite3_INCLUDE_DIRS)
        target_include_directories(AIFS::SQLite3 INTERFACE ${SQLite3_INCLUDE_DIRS})
    endif()
    set(AIFS_SQLITE_TARGET AIFS::SQLite3)
else()
    message(FATAL_ERROR
        "SQLite3 was found, but no usable imported target is available. "
        "Expected one of SQLite::SQLite3, SQLite3::SQLite3, or unofficial::sqlite3::sqlite3.")
endif()
# JsonCpp may not ship a CMake config on some distros (e.g. Ubuntu). Try
# config mode first, then fall back to pkg-config.
find_package(JsonCpp CONFIG QUIET)
if(NOT JsonCpp_FOUND)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(JSONCPP REQUIRED jsoncpp)
    add_library(JsonCpp::JsonCpp INTERFACE IMPORTED)
    target_include_directories(JsonCpp::JsonCpp INTERFACE ${JSONCPP_INCLUDE_DIRS})
    target_link_directories(JsonCpp::JsonCpp INTERFACE ${JSONCPP_LIBRARY_DIRS})
    target_link_libraries(JsonCpp::JsonCpp INTERFACE ${JSONCPP_LINK_LIBRARIES})
else()
    if(NOT TARGET JsonCpp::JsonCpp)
        add_library(JsonCpp::JsonCpp INTERFACE IMPORTED)
    endif()
endif()
aifs_find_required_package(fmt CONFIG)
aifs_find_required_package(spdlog CONFIG)
aifs_find_required_package(Intl) # libintl/gettext
# MediaInfoLib from vcpkg depends on the separate ZenLib package and refers to
# its imported target as plain "zen".
find_package(ZenLib CONFIG QUIET)

# MediaInfoLib policy:
# - Must come from package managers (apt/dnf/pacman/brew/vcpkg)
# - Vendored submodules / checked-in binaries are rejected
option(AI_FILE_SORTER_REQUIRE_MEDIAINFOLIB
    "Require MediaInfoLib at configure time for full audio/video metadata extraction" ON)
option(AI_FILE_SORTER_ALLOW_VENDORED_MEDIAINFOLIB
    "Allow vendored MediaInfo in the repository (not recommended)" OFF)

file(REAL_PATH "${CMAKE_CURRENT_SOURCE_DIR}/.." AI_FILE_SORTER_REPO_ROOT)

set(_aifs_blocked_mediainfo_paths
    "${AI_FILE_SORTER_REPO_ROOT}/external/MediaInfoLib"
    "${AI_FILE_SORTER_REPO_ROOT}/external/libmediainfo"
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/mediainfo"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/MediaInfo"
)
if(NOT AI_FILE_SORTER_ALLOW_VENDORED_MEDIAINFOLIB)
    foreach(_blocked_path IN LISTS _aifs_blocked_mediainfo_paths)
        if(EXISTS "${_blocked_path}")
            message(FATAL_ERROR
                "Found vendored MediaInfo content at '${_blocked_path}'. "
                "Use a package-managed libmediainfo (apt/dnf/pacman/brew/vcpkg) instead.")
        endif()
    endforeach()
endif()

function(aifs_assert_path_not_in_repo path_value label)
    if(NOT path_value)
        return()
    endif()

    file(TO_CMAKE_PATH "${AI_FILE_SORTER_REPO_ROOT}" _repo_root_norm)
    string(REGEX REPLACE "([][+.*^$(){}|?\\\\])" "\\\\\\1" _repo_root_regex "${_repo_root_norm}")

    foreach(_entry IN LISTS path_value)
        if(NOT _entry OR _entry MATCHES "^\\$<")
            continue()
        endif()

        file(TO_CMAKE_PATH "${_entry}" _entry_norm)
        # vcpkg manifest mode can stage package-managed headers/libs inside the
        # build tree under a local vcpkg_installed directory. That is still a
        # package-manager origin, not vendored MediaInfo content.
        if(_entry_norm MATCHES "(^|/)(vcpkg_installed|[^/]+-vcpkg_installed)(/|$)")
            continue()
        endif()
        if(_entry_norm MATCHES "^${_repo_root_regex}(/|$)")
            message(FATAL_ERROR
                "MediaInfo must come from a package manager. "
                "Repository-local path detected for ${label}: '${_entry}'.")
        endif()
    endforeach()
endfunction()

function(aifs_assert_mediainfo_target_external target_name)
    if(NOT TARGET ${target_name})
        return()
    endif()

    foreach(_prop IN ITEMS IMPORTED_LOCATION IMPORTED_IMPLIB INTERFACE_INCLUDE_DIRECTORIES INTERFACE_LINK_DIRECTORIES)
        get_target_property(_prop_value ${target_name} ${_prop})
        if(NOT _prop_value OR _prop_value STREQUAL "_prop_value-NOTFOUND")
            continue()
        endif()
        aifs_assert_path_not_in_repo("${_prop_value}" "${target_name}:${_prop}")
    endforeach()
endfunction()

set(MEDIAINFO_DEPS_LIBS "")
find_package(MediaInfoLib CONFIG QUIET)
if(TARGET MediaInfoLib::MediaInfoLib)
    list(APPEND MEDIAINFO_DEPS_LIBS MediaInfoLib::MediaInfoLib)
elseif(TARGET MediaInfoLib::MediaInfo)
    list(APPEND MEDIAINFO_DEPS_LIBS MediaInfoLib::MediaInfo)
elseif(TARGET MediaInfo::MediaInfo)
    list(APPEND MEDIAINFO_DEPS_LIBS MediaInfo::MediaInfo)
elseif(DEFINED MediaInfoLib_LIBRARY AND TARGET ${MediaInfoLib_LIBRARY})
    # The vcpkg MediaInfoLib port exports a plain imported target named
    # "mediainfo" and exposes that name through MediaInfoLib_LIBRARY.
    list(APPEND MEDIAINFO_DEPS_LIBS ${MediaInfoLib_LIBRARY})
elseif(TARGET mediainfo)
    list(APPEND MEDIAINFO_DEPS_LIBS mediainfo)
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(MEDIAINFO QUIET IMPORTED_TARGET libmediainfo)
        if(TARGET PkgConfig::MEDIAINFO)
            list(APPEND MEDIAINFO_DEPS_LIBS PkgConfig::MEDIAINFO)
        endif()
    endif()
    if(NOT MEDIAINFO_DEPS_LIBS AND APPLE)
        set(_aifs_mediainfo_prefixes "")
        if(DEFINED ENV{HOMEBREW_PREFIX} AND NOT "$ENV{HOMEBREW_PREFIX}" STREQUAL "")
            list(APPEND _aifs_mediainfo_prefixes "$ENV{HOMEBREW_PREFIX}")
        endif()
        list(APPEND _aifs_mediainfo_prefixes /opt/homebrew /usr/local)
        list(REMOVE_DUPLICATES _aifs_mediainfo_prefixes)

        set(_aifs_mediainfo_include_hints "")
        set(_aifs_mediainfo_library_hints "")
        foreach(_aifs_prefix IN LISTS _aifs_mediainfo_prefixes)
            list(APPEND _aifs_mediainfo_include_hints
                "${_aifs_prefix}/opt/libmediainfo/include"
                "${_aifs_prefix}/include"
            )
            list(APPEND _aifs_mediainfo_library_hints
                "${_aifs_prefix}/opt/libmediainfo/lib"
                "${_aifs_prefix}/lib"
            )
        endforeach()

        find_path(AIFS_MEDIAINFO_INCLUDE_DIR
            NAMES MediaInfo/MediaInfo.h
            HINTS ${_aifs_mediainfo_include_hints}
        )
        find_library(AIFS_MEDIAINFO_LIBRARY
            NAMES mediainfo libmediainfo
            HINTS ${_aifs_mediainfo_library_hints}
        )
        if(AIFS_MEDIAINFO_INCLUDE_DIR AND AIFS_MEDIAINFO_LIBRARY)
            if(NOT TARGET AIFS::MediaInfoLib)
                add_library(AIFS::MediaInfoLib UNKNOWN IMPORTED)
                set_target_properties(AIFS::MediaInfoLib PROPERTIES
                    IMPORTED_LOCATION "${AIFS_MEDIAINFO_LIBRARY}"
                    INTERFACE_INCLUDE_DIRECTORIES "${AIFS_MEDIAINFO_INCLUDE_DIR}"
                )
            endif()
            list(APPEND MEDIAINFO_DEPS_LIBS AIFS::MediaInfoLib)
        endif()

        unset(_aifs_mediainfo_include_hints)
        unset(_aifs_mediainfo_library_hints)
        unset(_aifs_mediainfo_prefixes)
    endif()
endif()
if(MEDIAINFO_DEPS_LIBS)
    foreach(_mediainfo_target IN LISTS MEDIAINFO_DEPS_LIBS)
        aifs_assert_mediainfo_target_external(${_mediainfo_target})
    endforeach()
    add_compile_definitions(AI_FILE_SORTER_USE_MEDIAINFOLIB)
    message(STATUS "MediaInfoLib found via package-managed dependency: enabling full audio/video metadata extraction.")
elseif(AI_FILE_SORTER_REQUIRE_MEDIAINFOLIB)
    message(FATAL_ERROR
        "MediaInfoLib is required but was not found. Install libmediainfo development files "
        "(Linux: libmediainfo-dev, macOS: brew install mediainfo, Windows/vcpkg: libmediainfo). "
        "Vendored MediaInfo submodules/binaries are not supported.")
else()
    message(STATUS
        "MediaInfoLib not found: using built-in metadata fallback parsers "
        "(audio + MP4/MOV/M4V/3GP tags only).")
endif()

# Vendored document analysis deps
set(EXTERNAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../external")
set(PUGIXML_DIR "${EXTERNAL_DIR}/pugixml")
set(LIBZIP_DIR "${EXTERNAL_DIR}/libzip")
set(PDFIUM_DIR "${EXTERNAL_DIR}/pdfium")
set(DOC_DEPS_INCLUDE_DIRS "")
set(DOC_DEPS_LIBS "")

# Tesseract is used by both PDF extraction backends, including Light builds.
find_package(Tesseract 5 CONFIG QUIET)
if(TARGET Tesseract::libtesseract)
    list(APPEND DOC_DEPS_LIBS Tesseract::libtesseract)
elseif(TARGET libtesseract)
    list(APPEND DOC_DEPS_LIBS libtesseract)
elseif(NOT WIN32)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(AIFS_TESSERACT REQUIRED IMPORTED_TARGET tesseract>=5)
    list(APPEND DOC_DEPS_LIBS PkgConfig::AIFS_TESSERACT)
else()
    message(FATAL_ERROR "Tesseract 5 is required for PDF OCR. Install the dependencies in app/vcpkg.json.")
endif()

if(WIN32)
    set(AIFS_TESSDATA_DIR "$ENV{AIFS_TESSDATA_DIR}" CACHE PATH "Existing Tesseract data directory for offline or multilingual Windows builds")
    if(AIFS_TESSDATA_DIR)
        set(_aifs_ocr_data_dir "${AIFS_TESSDATA_DIR}")
    else()
        set(_aifs_ocr_data_dir "${CMAKE_CURRENT_BINARY_DIR}/ocr-tessdata")
        include("${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_ocr_data.cmake")
        aifs_prepare_ocr_data("${_aifs_ocr_data_dir}")
    endif()
    if(NOT EXISTS "${_aifs_ocr_data_dir}/eng.traineddata" OR
       NOT EXISTS "${_aifs_ocr_data_dir}/osd.traineddata")
        message(FATAL_ERROR "Tesseract English and orientation models are required in ${_aifs_ocr_data_dir}.")
    endif()
endif()

function(aifs_stage_ocr_data target_name)
    if(WIN32)
        add_custom_target(${target_name}_ocr_data
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${_aifs_ocr_data_dir}" "$<TARGET_FILE_DIR:${target_name}>/tessdata"
            VERBATIM)
        add_dependencies(${target_name} ${target_name}_ocr_data)
    endif()
endfunction()

# Pugixml (compiled via PugixmlBundle.cpp)
if(EXISTS "${PUGIXML_DIR}/src/pugixml.hpp")
    list(APPEND DOC_DEPS_INCLUDE_DIRS "${PUGIXML_DIR}/src")
    add_compile_definitions(PUGIXML_NO_EXCEPTIONS AI_FILE_SORTER_USE_PUGIXML)
endif()

# libzip (build from vendored source)
if(EXISTS "${LIBZIP_DIR}/CMakeLists.txt")
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_REGRESS OFF CACHE BOOL "" FORCE)
    set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(BUILD_OSSFUZZ OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ENABLE_BZIP2 OFF CACHE BOOL "" FORCE)
    set(ENABLE_LZMA OFF CACHE BOOL "" FORCE)
    set(ENABLE_ZSTD OFF CACHE BOOL "" FORCE)
    set(ENABLE_OPENSSL OFF CACHE BOOL "" FORCE)
    set(ENABLE_GNUTLS OFF CACHE BOOL "" FORCE)
    set(ENABLE_MBEDTLS OFF CACHE BOOL "" FORCE)
    set(ENABLE_COMMONCRYPTO OFF CACHE BOOL "" FORCE)
    set(ENABLE_WINDOWS_CRYPTO OFF CACHE BOOL "" FORCE)
    add_subdirectory("${LIBZIP_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/libzip")
    if(TARGET libzip::zip)
        add_compile_definitions(AI_FILE_SORTER_USE_LIBZIP)
        list(APPEND DOC_DEPS_INCLUDE_DIRS "${LIBZIP_DIR}/lib" "${CMAKE_CURRENT_BINARY_DIR}/libzip")
        list(APPEND DOC_DEPS_LIBS libzip::zip)
    endif()
endif()

set(PDFIUM_PLATFORM_DIR "")
set(PDFIUM_LIBRARY "")
set(PDFIUM_RUNTIME "")
set(PDFIUM_INCLUDE_DIR "")
set(_aifs_pdfium_missing_reason "")
set(_aifs_pdfium_ready FALSE)
set(_aifs_pdfium_uses_embedded_runtime FALSE)

set(_aifs_try_system_pdfium FALSE)
set(_aifs_try_embedded_pdfium FALSE)
if(AI_FILE_SORTER_PDF_BACKEND STREQUAL "system-pdfium")
    set(_aifs_try_system_pdfium TRUE)
elseif(AI_FILE_SORTER_PDF_BACKEND STREQUAL "embedded-pdfium")
    set(_aifs_try_embedded_pdfium TRUE)
elseif(AI_FILE_SORTER_PDF_BACKEND STREQUAL "auto")
    set(_aifs_try_system_pdfium TRUE)
    set(_aifs_try_embedded_pdfium TRUE)
endif()

if(_aifs_try_system_pdfium)
    find_path(SYSTEM_PDFIUM_INCLUDE_DIR
        NAMES fpdfview.h
        PATH_SUFFIXES pdfium)
    find_library(SYSTEM_PDFIUM_LIBRARY NAMES pdfium)
    if(SYSTEM_PDFIUM_INCLUDE_DIR AND SYSTEM_PDFIUM_LIBRARY)
        add_library(pdfium SHARED IMPORTED)
        set_target_properties(pdfium PROPERTIES
            IMPORTED_LOCATION "${SYSTEM_PDFIUM_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${SYSTEM_PDFIUM_INCLUDE_DIR}"
        )
        set(PDFIUM_INCLUDE_DIR "${SYSTEM_PDFIUM_INCLUDE_DIR}")
        set(PDFIUM_LIBRARY "${SYSTEM_PDFIUM_LIBRARY}")
        set(_aifs_pdfium_ready TRUE)
        message(STATUS "Using system PDFium from '${SYSTEM_PDFIUM_LIBRARY}'.")
    elseif(AI_FILE_SORTER_PDF_BACKEND STREQUAL "system-pdfium")
        message(FATAL_ERROR
            "AI_FILE_SORTER_PDF_BACKEND=system-pdfium was requested, but fpdfview.h "
            "and libpdfium were not found.")
    endif()
endif()

if(NOT _aifs_pdfium_ready AND _aifs_try_embedded_pdfium)
    if(WIN32)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            set(PDFIUM_PLATFORM_DIR "${PDFIUM_DIR}/windows-x64")
            set(PDFIUM_LIBRARY "${PDFIUM_PLATFORM_DIR}/lib/pdfium.dll.lib")
            set(PDFIUM_RUNTIME "${PDFIUM_PLATFORM_DIR}/bin/pdfium.dll")
        else()
            set(_aifs_pdfium_missing_reason
                "Embedded PDFium is only vendored for 64-bit Windows builds.")
        endif()
    elseif(APPLE)
        set(_aifs_pdfium_apple_arch "")
        if(CMAKE_OSX_ARCHITECTURES)
            list(LENGTH CMAKE_OSX_ARCHITECTURES _aifs_pdfium_arch_count)
            if(_aifs_pdfium_arch_count GREATER 1)
                set(_aifs_pdfium_missing_reason
                    "Embedded PDFium is vendored per-architecture. Configure a single macOS architecture instead of a universal build.")
            else()
                list(GET CMAKE_OSX_ARCHITECTURES 0 _aifs_pdfium_apple_arch)
            endif()
        endif()
        if(NOT _aifs_pdfium_apple_arch)
            set(_aifs_pdfium_apple_arch "${CMAKE_SYSTEM_PROCESSOR}")
        endif()
        string(TOLOWER "${_aifs_pdfium_apple_arch}" _aifs_pdfium_apple_arch)
        if(_aifs_pdfium_apple_arch MATCHES "^(arm64|aarch64)$")
            set(PDFIUM_PLATFORM_DIR "${PDFIUM_DIR}/macos-arm64")
            set(PDFIUM_LIBRARY "${PDFIUM_PLATFORM_DIR}/lib/libpdfium.dylib")
            set(PDFIUM_RUNTIME "${PDFIUM_LIBRARY}")
        elseif(_aifs_pdfium_apple_arch MATCHES "^(x86_64|amd64)$")
            set(PDFIUM_PLATFORM_DIR "${PDFIUM_DIR}/macos-x64")
            set(PDFIUM_LIBRARY "${PDFIUM_PLATFORM_DIR}/lib/libpdfium.dylib")
            set(PDFIUM_RUNTIME "${PDFIUM_LIBRARY}")
        else()
            set(_aifs_pdfium_missing_reason
                "Embedded PDFium is not vendored for macOS architecture '${_aifs_pdfium_apple_arch}'.")
        endif()
    elseif(UNIX)
        string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _aifs_pdfium_linux_arch)
        if(_aifs_pdfium_linux_arch MATCHES "^(x86_64|amd64)$")
            set(PDFIUM_PLATFORM_DIR "${PDFIUM_DIR}/linux-x64")
            set(PDFIUM_LIBRARY "${PDFIUM_PLATFORM_DIR}/lib/libpdfium.so")
            set(PDFIUM_RUNTIME "${PDFIUM_LIBRARY}")
        else()
            set(_aifs_pdfium_missing_reason
                "Embedded PDFium is not vendored for Linux architecture '${CMAKE_SYSTEM_PROCESSOR}'.")
        endif()
    endif()

    if(PDFIUM_PLATFORM_DIR
       AND EXISTS "${PDFIUM_PLATFORM_DIR}/include/fpdfview.h"
       AND EXISTS "${PDFIUM_LIBRARY}"
       AND PDFIUM_RUNTIME
       AND EXISTS "${PDFIUM_RUNTIME}")
        add_library(pdfium SHARED IMPORTED)
        if(APPLE)
            # Link against a normalized build-local copy. The vendored dylib's
            # ./libpdfium.dylib install name otherwise depends on the launch cwd.
            set(_aifs_pdfium_source "${PDFIUM_LIBRARY}")
            set(PDFIUM_LIBRARY "${CMAKE_CURRENT_BINARY_DIR}/pdfium-runtime/libpdfium.dylib")
            set(PDFIUM_RUNTIME "${PDFIUM_LIBRARY}")
            set(_aifs_pdfium_codesign_script
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/adhoc_codesign_macos.sh")
            add_custom_command(
                OUTPUT "${PDFIUM_RUNTIME}"
                COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/pdfium-runtime"
                COMMAND ${CMAKE_COMMAND} -E copy "${_aifs_pdfium_source}" "${PDFIUM_RUNTIME}"
                COMMAND /bin/chmod u+w "${PDFIUM_RUNTIME}"
                COMMAND "${CMAKE_INSTALL_NAME_TOOL}" -id "@rpath/libpdfium.dylib" "${PDFIUM_RUNTIME}"
                COMMAND /bin/bash "${_aifs_pdfium_codesign_script}" "${PDFIUM_RUNTIME}"
                DEPENDS "${_aifs_pdfium_source}" "${_aifs_pdfium_codesign_script}"
                COMMENT "Normalizing and signing the macOS PDFium runtime"
                VERBATIM
            )
            add_custom_target(aifs_pdfium_runtime DEPENDS "${PDFIUM_RUNTIME}")
            add_dependencies(pdfium aifs_pdfium_runtime)
            set_target_properties(pdfium PROPERTIES IMPORTED_SONAME "@rpath/libpdfium.dylib")
        endif()
        if(WIN32)
            set_target_properties(pdfium PROPERTIES
                IMPORTED_IMPLIB "${PDFIUM_LIBRARY}"
                IMPORTED_LOCATION "${PDFIUM_RUNTIME}"
                INTERFACE_INCLUDE_DIRECTORIES "${PDFIUM_PLATFORM_DIR}/include"
            )
        else()
            set_target_properties(pdfium PROPERTIES
                IMPORTED_LOCATION "${PDFIUM_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${PDFIUM_PLATFORM_DIR}/include"
            )
        endif()
        set(PDFIUM_INCLUDE_DIR "${PDFIUM_PLATFORM_DIR}/include")
        set(_aifs_pdfium_ready TRUE)
        set(_aifs_pdfium_uses_embedded_runtime TRUE)
        message(STATUS "Using embedded PDFium from '${PDFIUM_PLATFORM_DIR}'.")
    elseif(AI_FILE_SORTER_PDF_BACKEND STREQUAL "embedded-pdfium")
        if(NOT _aifs_pdfium_missing_reason)
            set(_aifs_pdfium_missing_reason
                "Embedded PDFium is incomplete under '${PDFIUM_PLATFORM_DIR}'. Run app/scripts/vendor_doc_deps.sh or app/scripts/vendor_doc_deps.ps1 to populate the vendored runtime files.")
        endif()
        message(FATAL_ERROR "${_aifs_pdfium_missing_reason}")
    endif()
endif()

if(_aifs_pdfium_ready)
    add_compile_definitions(AI_FILE_SORTER_USE_PDFIUM)
    list(APPEND DOC_DEPS_INCLUDE_DIRS "${PDFIUM_INCLUDE_DIR}")
    list(APPEND DOC_DEPS_LIBS pdfium)
elseif(AI_FILE_SORTER_PDF_BACKEND STREQUAL "pdftotext")
    message(STATUS "PDFium disabled: PDF extraction will use Poppler's pdftotext and pdftoppm utilities.")
else()
    message(WARNING "PDFium was not found. Falling back to Poppler's PDF utilities when available.")
endif()

function(aifs_stage_pdfium_runtime target_name)
    if(NOT _aifs_pdfium_uses_embedded_runtime)
        return()
    endif()
    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PDFIUM_RUNTIME}" "$<TARGET_FILE_DIR:${target_name}>"
        VERBATIM
    )
    if(NOT WIN32)
        if(APPLE)
            set(_pdfium_rpath "@loader_path")
        else()
            set(_pdfium_rpath "$ORIGIN")
        endif()
        set_target_properties(${target_name} PROPERTIES
            BUILD_RPATH "${_pdfium_rpath}"
            INSTALL_RPATH "${_pdfium_rpath}"
        )
    endif()
endfunction()

# Sources
set(APP_MAIN_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
file(GLOB APP_LIB_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/*.cpp"
)
if(APPLE)
    set(_aifs_one_drive_mutations "${CMAKE_CURRENT_SOURCE_DIR}/lib/OneDriveMacMutations.mm")
    list(APPEND APP_LIB_SOURCES "${_aifs_one_drive_mutations}")
    set_source_files_properties("${_aifs_one_drive_mutations}" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    list(APPEND APP_LIB_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/lib/MacMetalProbe.mm")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/lib/MacMetalProbe.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
else()
    list(FILTER APP_LIB_SOURCES EXCLUDE REGEX "/OneDriveMac[^/]+\\.cpp$")
endif()
set(AIFS_TEST_ONLY_APP_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/lib/MainAppTestAccess.cpp"
)
list(REMOVE_ITEM APP_LIB_SOURCES ${AIFS_TEST_ONLY_APP_SOURCES})
file(GLOB APP_HEADER_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
)
set(APP_SOURCES ${APP_MAIN_SOURCE} ${APP_LIB_SOURCES})
set(AIFS_TRANSLATION_TS_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_fr.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_de.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_hi.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_it.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_es.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_nl.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_zh_cn.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_sv.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_is.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_nb.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_fi.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_da.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_tr.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_ko.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_pt_pt.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_pl.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_ru.ts"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/aifilesorter_uk.ts"
)
set(AIFS_TRANSLATION_QM_DIR "${CMAKE_CURRENT_BINARY_DIR}/i18n")
set(AIFS_TRANSLATION_QM_FILES)

# Executable (GUI subsystem on Windows)
if(WIN32)
    add_executable(aifilesorter WIN32 ${APP_SOURCES})
    set_target_properties(aifilesorter PROPERTIES
        OUTPUT_NAME "${_aifs_windows_main_output_name}"
    )
else()
    add_executable(aifilesorter ${APP_SOURCES})
endif()

aifs_apply_update_mode(aifilesorter)

target_include_directories(aifilesorter PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    ${DOC_DEPS_INCLUDE_DIRS}
)

qt_add_lupdate(
    aifilesorter
    NO_GLOBAL_TARGET
    TS_FILES ${AIFS_TRANSLATION_TS_FILES}
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/startapp_windows.cpp" ${APP_HEADER_SOURCES}
    OPTIONS -no-obsolete
)

set_source_files_properties(${AIFS_TRANSLATION_TS_FILES}
    PROPERTIES OUTPUT_LOCATION "${AIFS_TRANSLATION_QM_DIR}")

# Keep Qt catalogs in the executable, independent of the host's Qt installation.
# These vendor/fallback contexts must not be processed by application lupdate.
file(GLOB AIFS_QT_TRANSLATION_TS_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/qt/qtbase_*.ts")
set_source_files_properties(${AIFS_QT_TRANSLATION_TS_FILES}
    PROPERTIES OUTPUT_LOCATION "${AIFS_TRANSLATION_QM_DIR}")

qt_add_lrelease(
    aifilesorter
    TS_FILES ${AIFS_TRANSLATION_TS_FILES} ${AIFS_QT_TRANSLATION_TS_FILES}
    QM_FILES_OUTPUT_VARIABLE AIFS_TRANSLATION_QM_FILES
)

set_source_files_properties(${AIFS_TRANSLATION_QM_FILES} PROPERTIES GENERATED TRUE)

function(aifs_add_translation_resources target_name)
    if(NOT AIFS_TRANSLATION_QM_FILES)
        return()
    endif()
    qt_add_resources(${target_name} "${target_name}_translations"
        PREFIX "/i18n"
        BASE "${AIFS_TRANSLATION_QM_DIR}"
        FILES ${AIFS_TRANSLATION_QM_FILES}
    )
    qt_add_resources(${target_name} "${target_name}_qt_translation_licenses"
        PREFIX "/licenses/qttranslations"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/qt"
        FILES resources/i18n/qt/GPL-3.0-only.txt resources/i18n/qt/Qt-GPL-exception-1.0.txt
              resources/i18n/qt/licenseRule.json resources/i18n/qt/README.md
    )
endfunction()

aifs_add_translation_resources(aifilesorter)

# Resources (equivalent to rcc generation in Makefile)
set(AIFS_IMAGE_RESOURCE_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/logo.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/hf_logo.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/app_icon_64.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/app_icon_128.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/app_icon_256.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/app_icon_256_arrows.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/app_icon_256.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/app_icon_arrows.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_16x16.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_32x32.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_64x64.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_128x128.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_256x256.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_512x512.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_1080x1080.png"
)

set(AIFS_HELP_RESOURCE_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_pt_pt.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_pl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_ru.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_uk.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_da.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_de.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_es.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_fi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_fr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_hi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_is.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_it.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_ko.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_nb.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_nl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_sv.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_tr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_pt_pt.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_pl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_ru.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_uk.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_da.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_de.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_es.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_fi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_fr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_hi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_is.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_it.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_ko.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_nb.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_nl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_sv.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_tr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_windows_zh_cn.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/help/quick_start_zh_cn.md"
)

set(AIFS_WHATS_NEW_RESOURCE_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_pt_pt.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_pl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_ru.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_uk.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_da.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_de.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_es.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_fi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_fr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_hi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_is.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_it.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_ko.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_nb.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_nl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_sv.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_tr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.1.0_zh_cn.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_pt_pt.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_pl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_ru.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_uk.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_da.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_de.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_es.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_fi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_fr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_hi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_is.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_it.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_ko.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_nb.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_nl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_sv.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_tr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/2.0.0_zh_cn.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_pt_pt.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_pl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_ru.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_uk.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_da.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_de.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_es.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_fi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_fr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_hi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_is.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_it.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_ko.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_nb.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_nl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_sv.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_tr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.2_zh_cn.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_pt_pt.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_pl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_ru.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_uk.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_da.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_de.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_es.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_fi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_fr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_hi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_is.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_it.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_ko.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_nb.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_nl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_sv.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_tr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.1_zh_cn.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_pt_pt.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_pl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_ru.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_uk.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_da.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_de.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_es.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_fi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_fr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_hi.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_is.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_it.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_ko.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_nb.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_nl.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_sv.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_tr.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/whats_new/1.9.0_zh_cn.md"
)

set(APP_RESOURCE_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/.env"
    ${AIFS_IMAGE_RESOURCE_FILES}
    ${AIFS_HELP_RESOURCE_FILES}
    ${AIFS_WHATS_NEW_RESOURCE_FILES}
)

set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/.env"
    PROPERTIES QT_RESOURCE_ALIAS ".env"
)
foreach(_aifs_image_resource IN LISTS AIFS_IMAGE_RESOURCE_FILES)
    get_filename_component(_aifs_image_name "${_aifs_image_resource}" NAME)
    set_source_files_properties(
        "${_aifs_image_resource}"
        PROPERTIES QT_RESOURCE_ALIAS "images/${_aifs_image_name}"
    )
endforeach()
foreach(_aifs_help_resource IN LISTS AIFS_HELP_RESOURCE_FILES)
    get_filename_component(_aifs_help_name "${_aifs_help_resource}" NAME)
    set_source_files_properties(
        "${_aifs_help_resource}"
        PROPERTIES QT_RESOURCE_ALIAS "help/${_aifs_help_name}"
    )
endforeach()
foreach(_aifs_whats_new_resource IN LISTS AIFS_WHATS_NEW_RESOURCE_FILES)
    get_filename_component(_aifs_whats_new_name "${_aifs_whats_new_resource}" NAME)
    set_source_files_properties(
        "${_aifs_whats_new_resource}"
        PROPERTIES QT_RESOURCE_ALIAS "whats_new/${_aifs_whats_new_name}"
    )
endforeach()

qt_add_resources(aifilesorter "app_resources"
    PREFIX "/dev/hfstudio/AIFileSorter"
    FILES ${APP_RESOURCE_FILES}
)

set(AIFS_LLAMA_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/common"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/vendor"
)
set(AIFS_LLAMA_LINK_LIBRARIES llama llama-common)
set(HAVE_MTMD_HELPER_SET_PROGRESS_CALLBACK FALSE)
set(HAVE_MTMD_HELPER_LOG_SET FALSE)
list(FIND _aifs_llama_backend_list "cuda" _aifs_llama_cuda_backend_index)
list(FIND _aifs_llama_backend_list "vulkan" _aifs_llama_vulkan_backend_index)
set(_aifs_llama_has_cuda_backend FALSE)
set(_aifs_llama_has_vulkan_backend FALSE)
if(NOT _aifs_llama_cuda_backend_index EQUAL -1)
    set(_aifs_llama_has_cuda_backend TRUE)
endif()
if(NOT _aifs_llama_vulkan_backend_index EQUAL -1)
    set(_aifs_llama_has_vulkan_backend TRUE)
endif()

if(AI_FILE_SORTER_LIGHT AND UNIX)
    list(APPEND AIFS_LLAMA_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/ggml/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/tools/mtmd")
    set(AIFS_LLAMA_LINK_LIBRARIES ${CMAKE_DL_LIBS})
    target_compile_definitions(aifilesorter PRIVATE AI_FILE_SORTER_HAS_MTMD)
    # Probe declarations without linking an inference library into Light.
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/tools/mtmd/mtmd-helper.h"
        HAVE_MTMD_HELPER_SET_PROGRESS_CALLBACK REGEX "MTMD_API.*mtmd_helper_set_progress_callback")
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/tools/mtmd/mtmd-helper.h"
        HAVE_MTMD_HELPER_LOG_SET REGEX "MTMD_API.*mtmd_helper_log_set")
elseif(AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "precompiled")
    list(APPEND AIFS_LLAMA_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/llama"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/tools/mtmd"
    )
    if(NOT WIN32)
        message(FATAL_ERROR
            "AI_FILE_SORTER_LLAMA_PROVIDER=precompiled is currently supported only for "
            "Windows CMake builds. Use bundled-source or system on Linux/macOS.")
    endif()
    if(DEFINED ENV{WindowsSdkDir} AND DEFINED ENV{WindowsSDKLibVersion})
        set(WIN_SDK_UM_DIR "$ENV{WindowsSdkDir}Lib/$ENV{WindowsSDKLibVersion}/um/x64")
        set(WIN_SDK_UCRT_DIR "$ENV{WindowsSdkDir}Lib/$ENV{WindowsSDKLibVersion}/ucrt/x64")
        if(EXISTS "${WIN_SDK_UM_DIR}")
            link_directories("${WIN_SDK_UM_DIR}")
        endif()
        if(EXISTS "${WIN_SDK_UCRT_DIR}")
            link_directories("${WIN_SDK_UCRT_DIR}")
        endif()
    endif()

    set(PRECOMPILED_CPU_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled/cpu/lib")
    set(PRECOMPILED_CPU_BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled/cpu/bin")
    set(PRECOMPILED_CUDA_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled/cuda/lib")
    set(PRECOMPILED_CUDA_BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled/cuda/bin")
    set(PRECOMPILED_VULKAN_ROOT_DIR "")
    foreach(_aifs_precompiled_vulkan_candidate
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled/vulkan-blas"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled/vulkan")
        if(EXISTS "${_aifs_precompiled_vulkan_candidate}/bin")
            set(PRECOMPILED_VULKAN_ROOT_DIR "${_aifs_precompiled_vulkan_candidate}")
            break()
        endif()
    endforeach()
    if(PRECOMPILED_VULKAN_ROOT_DIR STREQUAL "")
        set(PRECOMPILED_VULKAN_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled/vulkan-blas")
    endif()
    set(PRECOMPILED_VULKAN_LIB_DIR "${PRECOMPILED_VULKAN_ROOT_DIR}/lib")
    set(PRECOMPILED_VULKAN_BIN_DIR "${PRECOMPILED_VULKAN_ROOT_DIR}/bin")
    set(LLAMA_CPU_IMPORT "${PRECOMPILED_CPU_LIB_DIR}/llama.lib")
    set(LLAMA_CPU_DLL "${PRECOMPILED_CPU_BIN_DIR}/llama.dll")
    if(NOT EXISTS "${LLAMA_CPU_IMPORT}")
        message(FATAL_ERROR "Missing ${LLAMA_CPU_IMPORT}. Run app/scripts/build_llama_windows.ps1 cuda=off vcpkgroot=<path> first.")
    endif()
    if(NOT EXISTS "${LLAMA_CPU_DLL}")
        message(FATAL_ERROR "Missing ${LLAMA_CPU_DLL}. Run app/scripts/build_llama_windows.ps1 cuda=off vcpkgroot=<path> to stage runtime DLLs.")
    endif()
    add_library(llama SHARED IMPORTED)
    set_target_properties(llama PROPERTIES
        IMPORTED_IMPLIB "${LLAMA_CPU_IMPORT}"
        IMPORTED_LOCATION "${LLAMA_CPU_DLL}"
    )

    foreach(libName IN ITEMS ggml ggml-base ggml-cpu llama-common)
        set(import_path "${PRECOMPILED_CPU_LIB_DIR}/${libName}.lib")
        set(dll_path "${PRECOMPILED_CPU_BIN_DIR}/${libName}.dll")
        if(NOT EXISTS "${import_path}")
            message(FATAL_ERROR "Missing ${import_path}. Run app/scripts/build_llama_windows.ps1 cuda=off vcpkgroot=<path> first.")
        endif()
        if(NOT EXISTS "${dll_path}")
            message(FATAL_ERROR "Missing ${dll_path}. Run app/scripts/build_llama_windows.ps1 cuda=off vcpkgroot=<path> to stage runtime DLLs.")
        endif()
        if(libName STREQUAL "llama-common")
            set(imported_target "llama-common")
        else()
            string(REPLACE "-" "_" imported_target "${libName}")
        endif()
        add_library(${imported_target} SHARED IMPORTED)
        set_target_properties(${imported_target} PROPERTIES
            IMPORTED_IMPLIB "${import_path}"
            IMPORTED_LOCATION "${dll_path}"
        )
    endforeach()

    set(MTMD_IMPORT "${PRECOMPILED_CPU_LIB_DIR}/mtmd.lib")
    set(MTMD_DLL "${PRECOMPILED_CPU_BIN_DIR}/mtmd.dll")
    if(EXISTS "${MTMD_IMPORT}" AND EXISTS "${MTMD_DLL}")
        add_library(mtmd SHARED IMPORTED)
        set_target_properties(mtmd PROPERTIES
            IMPORTED_IMPLIB "${MTMD_IMPORT}"
            IMPORTED_LOCATION "${MTMD_DLL}"
        )
        set(_aifs_saved_required_libs "${CMAKE_REQUIRED_LIBRARIES}")
        set(CMAKE_REQUIRED_LIBRARIES "${MTMD_IMPORT}")
        check_cxx_source_compiles([[
            extern "C" void mtmd_helper_set_progress_callback(void*, void*);
            int main() {
                mtmd_helper_set_progress_callback(0, 0);
                return 0;
            }
        ]] HAVE_MTMD_HELPER_SET_PROGRESS_CALLBACK)
        check_cxx_source_compiles([[
            extern "C" void mtmd_helper_log_set(void*, void*);
            int main() {
                mtmd_helper_log_set(0, 0);
                return 0;
            }
        ]] HAVE_MTMD_HELPER_LOG_SET)
        set(CMAKE_REQUIRED_LIBRARIES "${_aifs_saved_required_libs}")
        unset(_aifs_saved_required_libs)
    else()
        message(WARNING "Visual LLM support disabled: missing mtmd.lib/mtmd.dll under app/lib/precompiled/cpu. Run app/scripts/build_llama_windows.ps1 to stage mtmd.")
    endif()
elseif(AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "system")
    if(WIN32)
        message(FATAL_ERROR
            "AI_FILE_SORTER_LLAMA_PROVIDER=system is not supported for Windows builds.")
    endif()

    find_package(llama CONFIG QUIET)
    if(NOT TARGET llama)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(AIFS_LLAMA REQUIRED IMPORTED_TARGET llama)
        add_library(llama INTERFACE IMPORTED)
        target_link_libraries(llama INTERFACE PkgConfig::AIFS_LLAMA)
    endif()

    find_path(AIFS_SYSTEM_LLAMA_INCLUDE_DIR NAMES llama.h)
    find_path(AIFS_SYSTEM_GGML_INCLUDE_DIR NAMES ggml-backend.h)
    find_path(AIFS_SYSTEM_GGUF_INCLUDE_DIR NAMES gguf.h)
    find_path(AIFS_SYSTEM_MTMD_INCLUDE_DIR NAMES mtmd.h mtmd-helper.h)
    find_library(AIFS_SYSTEM_MTMD_LIBRARY NAMES mtmd)
    find_library(AIFS_SYSTEM_LLAMA_COMMON_LIBRARY NAMES llama-common)
    if(NOT AIFS_SYSTEM_LLAMA_INCLUDE_DIR
       OR NOT AIFS_SYSTEM_GGML_INCLUDE_DIR
       OR NOT AIFS_SYSTEM_GGUF_INCLUDE_DIR
       OR NOT AIFS_SYSTEM_MTMD_INCLUDE_DIR
       OR NOT AIFS_SYSTEM_MTMD_LIBRARY
       OR NOT AIFS_SYSTEM_LLAMA_COMMON_LIBRARY)
        message(FATAL_ERROR
            "AI_FILE_SORTER_LLAMA_PROVIDER=system requires system llama.cpp development "
            "artifacts for llama.h, ggml-backend.h, gguf.h, mtmd.h, mtmd-helper.h, "
            "libllama, libggml, libmtmd, and libllama-common matching the bundled revision.")
    endif()

    if(NOT TARGET llama-common)
        add_library(llama-common UNKNOWN IMPORTED)
        set_target_properties(llama-common PROPERTIES
            IMPORTED_LOCATION "${AIFS_SYSTEM_LLAMA_COMMON_LIBRARY}"
            INTERFACE_LINK_LIBRARIES "llama"
        )
    endif()

    add_library(mtmd UNKNOWN IMPORTED)
    set_target_properties(mtmd PROPERTIES
        IMPORTED_LOCATION "${AIFS_SYSTEM_MTMD_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${AIFS_SYSTEM_MTMD_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES "llama"
    )
    list(APPEND AIFS_LLAMA_INCLUDE_DIRS
        "${AIFS_SYSTEM_LLAMA_INCLUDE_DIR}"
        "${AIFS_SYSTEM_GGML_INCLUDE_DIR}"
        "${AIFS_SYSTEM_GGUF_INCLUDE_DIR}"
        "${AIFS_SYSTEM_MTMD_INCLUDE_DIR}"
    )
    list(REMOVE_DUPLICATES AIFS_LLAMA_INCLUDE_DIRS)

    set(_aifs_saved_required_includes "${CMAKE_REQUIRED_INCLUDES}")
    set(CMAKE_REQUIRED_INCLUDES ${AIFS_LLAMA_INCLUDE_DIRS})
    check_symbol_exists(mtmd_helper_set_progress_callback "mtmd-helper.h" HAVE_MTMD_HELPER_SET_PROGRESS_CALLBACK)
    check_symbol_exists(mtmd_helper_log_set "mtmd-helper.h" HAVE_MTMD_HELPER_LOG_SET)
    set(CMAKE_REQUIRED_INCLUDES "${_aifs_saved_required_includes}")
    unset(_aifs_saved_required_includes)

    message(STATUS "Using system llama.cpp provider.")
elseif(AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "bundled-source")
    if(WIN32)
        message(FATAL_ERROR
            "AI_FILE_SORTER_LLAMA_PROVIDER=bundled-source is not supported for Windows "
            "CMake builds. Use precompiled on Windows.")
    endif()
    if(_aifs_llama_has_cuda_backend AND _aifs_llama_has_vulkan_backend)
        message(FATAL_ERROR
            "bundled-source llama builds support only one accelerator backend per build. "
            "Choose either cuda or vulkan in AI_FILE_SORTER_LLAMA_BACKENDS.")
    endif()

    # Build llama.cpp from the included submodule for non-Windows platforms
    set(LLAMA_BUILD_COMMON ON CACHE BOOL "llama: build common utils library" FORCE)
    set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "llama: build tools" FORCE)
    set(LLAMA_BUILD_APP OFF CACHE BOOL "llama: build unified binary" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "llama: build examples" FORCE)
    set(LLAMA_BUILD_TESTS OFF CACHE BOOL "llama: build tests" FORCE)
    set(LLAMA_BUILD_MTMD ON CACHE BOOL "llama: build visual library" FORCE)
    set(MTMD_VIDEO OFF CACHE BOOL "mtmd: build video support" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared libs" FORCE)
    if(_aifs_llama_has_cuda_backend)
        set(GGML_CUDA ON CACHE BOOL "ggml: enable CUDA backend" FORCE)
    else()
        set(GGML_CUDA OFF CACHE BOOL "ggml: enable CUDA backend" FORCE)
    endif()
    if(_aifs_llama_has_vulkan_backend)
        set(GGML_VULKAN ON CACHE BOOL "ggml: enable Vulkan backend" FORCE)
    else()
        set(GGML_VULKAN OFF CACHE BOOL "ggml: enable Vulkan backend" FORCE)
    endif()
    if(UNIX AND NOT APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|X86_64|amd64|AMD64)$")
        # Keep x64 Linux builds compatible with older SSE4.2-capable CPUs instead of
        # auto-targeting AVX/F16C/FMA/AVX2/BMI2 based on the build host.
        set(GGML_NATIVE OFF CACHE BOOL "ggml: optimize the build for the current system" FORCE)
        set(GGML_SSE42 ON CACHE BOOL "ggml: enable SSE 4.2" FORCE)
        set(GGML_F16C OFF CACHE BOOL "ggml: enable F16C" FORCE)
        set(GGML_FMA OFF CACHE BOOL "ggml: enable FMA" FORCE)
        set(GGML_AVX OFF CACHE BOOL "ggml: enable AVX" FORCE)
        set(GGML_AVX_VNNI OFF CACHE BOOL "ggml: enable AVX-VNNI" FORCE)
        set(GGML_AVX2 OFF CACHE BOOL "ggml: enable AVX2" FORCE)
        set(GGML_BMI2 OFF CACHE BOOL "ggml: enable BMI2" FORCE)
        set(GGML_AVX512 OFF CACHE BOOL "ggml: enable AVX512F" FORCE)
        set(GGML_AVX512_VBMI OFF CACHE BOOL "ggml: enable AVX512-VBMI" FORCE)
        set(GGML_AVX512_VNNI OFF CACHE BOOL "ggml: enable AVX512-VNNI" FORCE)
        set(GGML_AVX512_BF16 OFF CACHE BOOL "ggml: enable AVX512-BF16" FORCE)
    endif()
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp" "${CMAKE_CURRENT_BINARY_DIR}/llama-build")
    if(TARGET vendor-hash)
        # MediaInfo exports incompatible functions with the same SHA-256 names.
        target_compile_definitions(vendor-hash PRIVATE
            sha256_init=aifs_llama_sha256_init
            sha256_update=aifs_llama_sha256_update
            sha256_final=aifs_llama_sha256_final
            sha256_hash=aifs_llama_sha256_hash
        )
    endif()
    get_directory_property(_llama_install_version DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/llama-build" DEFINITION LLAMA_INSTALL_VERSION)
    if (NOT _llama_install_version OR _llama_install_version STREQUAL "LLAMA_INSTALL_VERSION-NOTFOUND")
        set(_llama_install_version "0.0.0")
    endif()
    set(LLAMA_INSTALL_VERSION "${_llama_install_version}")
    list(APPEND AIFS_LLAMA_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/tools/mtmd"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/ggml/include"
    )
    set(_aifs_saved_required_includes "${CMAKE_REQUIRED_INCLUDES}")
    set(CMAKE_REQUIRED_INCLUDES
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/tools/mtmd"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/external/llama.cpp/ggml/include"
    )
    check_symbol_exists(mtmd_helper_set_progress_callback "mtmd-helper.h" HAVE_MTMD_HELPER_SET_PROGRESS_CALLBACK)
    check_symbol_exists(mtmd_helper_log_set "mtmd-helper.h" HAVE_MTMD_HELPER_LOG_SET)
    set(CMAKE_REQUIRED_INCLUDES "${_aifs_saved_required_includes}")
    unset(_aifs_saved_required_includes)
    if(MSVC)
        target_compile_options(llama PRIVATE /Zc:char8_t-)
    endif()
endif()

if(TARGET mtmd)
    list(APPEND AIFS_LLAMA_LINK_LIBRARIES mtmd)
endif()

function(aifs_apply_llama_feature_config target_name)
    if(TARGET mtmd OR (AI_FILE_SORTER_LIGHT AND UNIX))
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_HAS_MTMD)
    endif()
    if(HAVE_MTMD_HELPER_SET_PROGRESS_CALLBACK)
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_MTMD_PROGRESS_CALLBACK)
    endif()
    if(HAVE_MTMD_HELPER_LOG_SET)
        target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_MTMD_LOG_CALLBACK)
    endif()
endfunction()

if(AIFS_LLAMA_INCLUDE_DIRS)
    target_include_directories(aifilesorter PRIVATE ${AIFS_LLAMA_INCLUDE_DIRS})
endif()
aifs_apply_llama_feature_config(aifilesorter)

# Link libraries
target_link_libraries(aifilesorter PRIVATE
    Qt6::Widgets Qt6::Gui Qt6::Core Qt6::Network
    CURL::libcurl
    TIFF::TIFF
    OpenSSL::SSL OpenSSL::Crypto
    ${AIFS_SQLITE_TARGET}
    JsonCpp::JsonCpp
    fmt::fmt
    spdlog::spdlog
    Intl::Intl
    ${AIFS_LLAMA_LINK_LIBRARIES}
    ${MEDIAINFO_DEPS_LIBS}
    ${DOC_DEPS_LIBS}
)
set(_aifs_folder_structure_plugin_public_keys_define
    "${AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS}")
string(REPLACE "\\" "\\\\" _aifs_folder_structure_plugin_public_keys_define
    "${_aifs_folder_structure_plugin_public_keys_define}")
string(REPLACE "\"" "\\\"" _aifs_folder_structure_plugin_public_keys_define
    "${_aifs_folder_structure_plugin_public_keys_define}")
string(REPLACE ";" "\\;" _aifs_folder_structure_plugin_public_keys_define
    "${_aifs_folder_structure_plugin_public_keys_define}")
set(_aifs_storage_plugin_public_keys_define
    "${AI_FILE_SORTER_STORAGE_PLUGIN_PUBLIC_KEYS}")
string(REPLACE "\\" "\\\\" _aifs_storage_plugin_public_keys_define
    "${_aifs_storage_plugin_public_keys_define}")
string(REPLACE "\"" "\\\"" _aifs_storage_plugin_public_keys_define
    "${_aifs_storage_plugin_public_keys_define}")
string(REPLACE ";" "\\;" _aifs_storage_plugin_public_keys_define
    "${_aifs_storage_plugin_public_keys_define}")
set(_aifs_plugin_entitlement_public_keys_define
    "${AI_FILE_SORTER_PLUGIN_ENTITLEMENT_PUBLIC_KEYS}")
string(REPLACE "\\" "\\\\" _aifs_plugin_entitlement_public_keys_define
    "${_aifs_plugin_entitlement_public_keys_define}")
string(REPLACE "\"" "\\\"" _aifs_plugin_entitlement_public_keys_define
    "${_aifs_plugin_entitlement_public_keys_define}")
string(REPLACE ";" "\\;" _aifs_plugin_entitlement_public_keys_define
    "${_aifs_plugin_entitlement_public_keys_define}")

target_compile_definitions(aifilesorter PRIVATE
    AIFS_STORAGE_PLUGIN_CATALOG_URL="${AI_FILE_SORTER_STORAGE_PLUGIN_CATALOG_URL}"
    AIFS_FOLDER_STRUCTURE_PLUGIN_CATALOG_URL="${AI_FILE_SORTER_FOLDER_STRUCTURE_PLUGIN_CATALOG_URL}"
    AIFS_FOLDER_STRUCTURE_PLUGIN_PUBLIC_KEYS="${_aifs_folder_structure_plugin_public_keys_define}"
    AIFS_STORAGE_PLUGIN_PUBLIC_KEYS="${_aifs_storage_plugin_public_keys_define}"
    AIFS_PLUGIN_ENTITLEMENT_PUBLIC_KEYS="${_aifs_plugin_entitlement_public_keys_define}"
)
aifs_apply_plugin_build_config(aifilesorter)
if(APPLE)
    target_link_libraries(aifilesorter PRIVATE "${AIFS_FOUNDATION_FRAMEWORK}" "${AIFS_METAL_FRAMEWORK}" "${AIFS_COREGRAPHICS_FRAMEWORK}")
endif()
if(AI_FILE_SORTER_ENABLE_PLUGIN_ENTITLEMENT_DEV_BYPASS)
    target_compile_definitions(aifilesorter PRIVATE AIFS_ENABLE_PLUGIN_ENTITLEMENT_DEV_BYPASS)
endif()

if(WIN32)
    target_link_libraries(aifilesorter PRIVATE ggml ggml_base ggml_cpu)
endif()

if(WIN32 AND MSVC AND AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "precompiled")
    # Vulkan payloads can import vulkan-1.dll through ggml.dll. Resolve these
    # imports only after main has validated Vulkan and selected a safe runtime.
    target_compile_definitions(aifilesorter PRIVATE AI_FILE_SORTER_DELAY_LOAD_GGML)
    target_link_libraries(aifilesorter PRIVATE delayimp)
    foreach(_aifs_delayed_runtime IN ITEMS ggml ggml-base llama llama-common)
        target_link_options(aifilesorter PRIVATE "/DELAYLOAD:${_aifs_delayed_runtime}.dll")
    endforeach()
    if(TARGET mtmd)
        target_link_options(aifilesorter PRIVATE "/DELAYLOAD:mtmd.dll")
    endif()
endif()

aifs_stage_pdfium_runtime(aifilesorter)
aifs_stage_ocr_data(aifilesorter)

if(AI_FILE_SORTER_LIGHT AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(AIFS_LIGHT_BACKEND_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/precompiled" CACHE PATH
        "Staged Linux runtime artifacts used to generate the Light release manifest.")
    add_custom_command(TARGET aifilesorter POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/linux_backend_packs.py"
            --stage --source "${AIFS_LIGHT_BACKEND_SOURCE_DIR}" --light-directory "$<TARGET_FILE_DIR:aifilesorter>"
        VERBATIM)
    install(FILES "$<TARGET_FILE_DIR:aifilesorter>/BackendPacks.json"
                  "${CMAKE_CURRENT_SOURCE_DIR}/scripts/install_local_backends.py"
        DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(AI_FILE_SORTER_LIGHT AND APPLE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_aifs_backend_arch "${CMAKE_OSX_ARCHITECTURES}")
    if(NOT _aifs_backend_arch)
        set(_aifs_backend_arch "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    if(NOT _aifs_backend_arch MATCHES "^(arm64|x86_64)$")
        message(FATAL_ERROR "macOS Light requires a separate arm64 or x86_64 build; universal Light packs are not supported.")
    endif()
    set(_aifs_macos_dist_root "$ENV{HOME}/projects/dist/ai-file-sorter")
    if(NOT "$ENV{AI_FILE_SORTER_DIST_DIR}" STREQUAL "")
        set(_aifs_macos_dist_root "$ENV{AI_FILE_SORTER_DIST_DIR}")
    endif()
    set(AIFS_LIGHT_BACKEND_SOURCE_DIR "${_aifs_macos_dist_root}/macos-backend-runtime/${_aifs_backend_arch}" CACHE PATH
        "Prepared and signed macOS CPU/Metal runtime artifacts for Light packs.")
    add_custom_command(TARGET aifilesorter POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/macos_backend_packs.py"
            --stage --source "${AIFS_LIGHT_BACKEND_SOURCE_DIR}" --light-directory "$<TARGET_FILE_DIR:aifilesorter>"
            --arch "${_aifs_backend_arch}"
        VERBATIM)
endif()

if(UNIX AND NOT APPLE)
    install(TARGETS aifilesorter
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endif()

aifs_stage_windows_qt_plugins(aifilesorter)
aifs_stage_windows_webp_runtime(aifilesorter)

set(STARTER_TARGET "")
if(WIN32 AND _aifs_windows_enable_starter)
    set(STARTER_TARGET StartAiFileSorter)
    add_executable(${STARTER_TARGET} WIN32
        "${CMAKE_CURRENT_SOURCE_DIR}/startapp_windows.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/GgmlRuntimePaths.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/WindowsGgmlRuntime.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/BackendInstallPaths.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/BackendMaintenance.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/ApplicationRestartHandoff.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/WindowsCudaProbe.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/WindowsCudaRuntimeSelection.cpp"
    )
    set_target_properties(${STARTER_TARGET} PROPERTIES
        OUTPUT_NAME "aifilesorter"
    )
    aifs_apply_update_mode(${STARTER_TARGET})
    target_include_directories(${STARTER_TARGET} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    target_link_libraries(${STARTER_TARGET} PRIVATE
        Qt6::Widgets Qt6::Gui Qt6::Core
    )
    target_compile_definitions(${STARTER_TARGET} PRIVATE
        AIFS_MAIN_EXECUTABLE_NAME="${_aifs_windows_main_output_name}.exe"
    )
    target_compile_definitions(${STARTER_TARGET} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_definitions(${STARTER_TARGET} PRIVATE AI_FILE_SORTER_GGML_RUNTIME_PATHS_NO_BACKEND_LOADING)
    add_custom_command(TARGET ${STARTER_TARGET} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -f "$<TARGET_FILE_DIR:${STARTER_TARGET}>/StartAiFileSorter.exe"
    )
    aifs_stage_windows_qt_plugins(${STARTER_TARGET})
endif()

# Single-config generators otherwise put the test DLLs inside the application
# layout. Keep the same sibling directories used by Visual Studio.
if(WIN32 AND AI_FILE_SORTER_BUILD_TESTS AND NOT CMAKE_CONFIGURATION_TYPES)
    set_target_properties(aifilesorter ${STARTER_TARGET} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,bin>")
endif()

# On Windows, ensure Unicode and lean Windows headers in deps that need it
if(WIN32)
    target_compile_definitions(aifilesorter PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    set(WIN_SYSTEM_LIBS advapi32 wininet d3d11 dxgi dxguid d3d12 mpr userenv cldapi ole32 shell32 shlwapi)

    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_win_sdk_arch "x64")
    else()
        set(_win_sdk_arch "x86")
    endif()

    set(_win_sdk_lib_paths "")
    if(DEFINED ENV{WindowsSdkDir} AND DEFINED ENV{WindowsSDKLibVersion})
        file(TO_CMAKE_PATH "$ENV{WindowsSdkDir}" _sdk_dir)
        file(TO_CMAKE_PATH "$ENV{WindowsSDKLibVersion}" _sdk_version_raw)
        string(REGEX REPLACE "/$" "" _sdk_version "${_sdk_version_raw}")
        set(_sdk_root "${_sdk_dir}Lib/${_sdk_version}")
        foreach(_subdir IN ITEMS um ucrt)
            set(_candidate "${_sdk_root}/${_subdir}/${_win_sdk_arch}")
            if(EXISTS "${_candidate}")
                list(APPEND _win_sdk_lib_paths "${_candidate}")
            endif()
        endforeach()
    endif()

    if(NOT _win_sdk_lib_paths AND DEFINED CMAKE_RC_COMPILER AND CMAKE_RC_COMPILER)
        get_filename_component(_rc_dir "${CMAKE_RC_COMPILER}" DIRECTORY)
        get_filename_component(_bin_version_dir "${_rc_dir}" DIRECTORY)
        get_filename_component(_bin_dir "${_bin_version_dir}" DIRECTORY)
        get_filename_component(_kits_root "${_bin_dir}" DIRECTORY)
        get_filename_component(_sdk_version "${_bin_version_dir}" NAME)
        if(_kits_root AND EXISTS "${_kits_root}/Lib/${_sdk_version}")
            set(_sdk_root "${_kits_root}/Lib/${_sdk_version}")
            foreach(_subdir IN ITEMS um ucrt)
                set(_candidate "${_sdk_root}/${_subdir}/${_win_sdk_arch}")
                if(EXISTS "${_candidate}")
                    list(APPEND _win_sdk_lib_paths "${_candidate}")
                endif()
            endforeach()
        endif()
    endif()

    if(NOT _win_sdk_lib_paths)
        set(_default_kits_root "C:/Program Files (x86)/Windows Kits/10")
        if(EXISTS "${_default_kits_root}/Lib")
            set(_sdk_versions "")
            if(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
                list(APPEND _sdk_versions "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
            endif()

            file(GLOB _sdk_version_dirs LIST_DIRECTORIES true "${_default_kits_root}/Lib/*")
            foreach(_sdk_version_dir IN LISTS _sdk_version_dirs)
                if(IS_DIRECTORY "${_sdk_version_dir}")
                    get_filename_component(_sdk_version_name "${_sdk_version_dir}" NAME)
                    list(APPEND _sdk_versions "${_sdk_version_name}")
                endif()
            endforeach()

            list(REMOVE_DUPLICATES _sdk_versions)
            list(SORT _sdk_versions COMPARE NATURAL ORDER DESCENDING)

            foreach(_sdk_version IN LISTS _sdk_versions)
                set(_sdk_root "${_default_kits_root}/Lib/${_sdk_version}")
                set(_sdk_has_arch_paths FALSE)
                foreach(_subdir IN ITEMS um ucrt)
                    set(_candidate "${_sdk_root}/${_subdir}/${_win_sdk_arch}")
                    if(EXISTS "${_candidate}")
                        list(APPEND _win_sdk_lib_paths "${_candidate}")
                        set(_sdk_has_arch_paths TRUE)
                    endif()
                endforeach()
                if(_sdk_has_arch_paths)
                    message(STATUS "Using Windows SDK libraries from ${_sdk_root}")
                    break()
                endif()
            endforeach()
        endif()
    endif()

    foreach(libName IN LISTS WIN_SYSTEM_LIBS)
        string(TOUPPER "${libName}" upperLib)
        set(varName "${upperLib}_LIBRARY")
        unset(${varName})
        if(_win_sdk_lib_paths)
            find_library(${varName} NAMES ${libName}
                PATHS ${_win_sdk_lib_paths}
                NO_DEFAULT_PATH
            )
        endif()
        if(NOT ${varName})
            find_library(${varName} NAMES ${libName})
        endif()
        if(NOT ${varName})
            message(FATAL_ERROR "Required system library '${libName}' not found. Ensure the Windows SDK is installed.")
        endif()
        target_link_libraries(aifilesorter PRIVATE "${${varName}}")
    endforeach()
endif()

if(WIN32)
    set(_aifs_windows_powershell_candidates
        "$ENV{ProgramW6432}/PowerShell/7/pwsh.exe"
        "$ENV{ProgramFiles}/PowerShell/7/pwsh.exe"
        "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe")
    set(_aifs_windows_powershell "")
    foreach(_aifs_windows_powershell_candidate IN LISTS _aifs_windows_powershell_candidates)
        if(EXISTS "${_aifs_windows_powershell_candidate}")
            set(_aifs_windows_powershell "${_aifs_windows_powershell_candidate}")
            break()
        endif()
    endforeach()
    if(NOT _aifs_windows_powershell)
        find_program(_aifs_windows_powershell NAMES powershell.exe powershell pwsh.exe pwsh)
    endif()
    if(_aifs_windows_powershell MATCHES "([/\\\\])WindowsApps([/\\\\])")
        set(_aifs_windows_powershell "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe")
    endif()
    set(POWERSHELL_EXECUTABLE "${_aifs_windows_powershell}" CACHE FILEPATH
        "PowerShell executable used for Windows resource generation" FORCE)
    if(NOT POWERSHELL_EXECUTABLE OR NOT EXISTS "${POWERSHELL_EXECUTABLE}")
        message(FATAL_ERROR "PowerShell is required to generate Windows resources")
    endif()

    set(APP_MANIFEST_FILE "${CMAKE_CURRENT_SOURCE_DIR}/resources/windows/app.manifest")
    set(APP_MANIFEST_SOURCE "${APP_MANIFEST_FILE}")
    if(MINGW)
        # MinGW does not embed .manifest sources through the linker like MSVC does.
        set(APP_MANIFEST_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/generated/app_manifest.rc")
        configure_file(resources/windows/app_manifest.rc.in "${APP_MANIFEST_SOURCE}" @ONLY)
        set_source_files_properties("${APP_MANIFEST_SOURCE}" PROPERTIES OBJECT_DEPENDS "${APP_MANIFEST_FILE}")
    endif()
    target_sources(aifilesorter PRIVATE "${APP_MANIFEST_SOURCE}")
    if(STARTER_TARGET)
        target_sources(${STARTER_TARGET} PRIVATE "${APP_MANIFEST_SOURCE}")
    endif()

    set(APP_ICON_BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/images/icon_256x256.png")
    set(APP_ICON_ICO "${CMAKE_CURRENT_BINARY_DIR}/generated/app_icon.ico")
    add_custom_command(OUTPUT "${APP_ICON_ICO}"
        COMMAND "${POWERSHELL_EXECUTABLE}" -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_icon.ps1" -BasePng "${APP_ICON_BASE}" -Ico "${APP_ICON_ICO}"
        DEPENDS "${APP_ICON_BASE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_icon.ps1"
        COMMENT "Generating Windows icon"
        VERBATIM
    )
    set(APP_ICON_RC "${CMAKE_CURRENT_BINARY_DIR}/generated/app_icon.rc")
    file(TO_NATIVE_PATH "${APP_ICON_ICO}" APP_ICON_ICO_NATIVE_TEMP)
    string(REPLACE "\\" "\\\\" APP_ICON_ICO_NATIVE "${APP_ICON_ICO_NATIVE_TEMP}")
    set(APP_ICON_PATH "${APP_ICON_ICO_NATIVE}")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/windows/app_icon.rc.in"
        "${APP_ICON_RC}"
        @ONLY
    )
    set_source_files_properties("${APP_ICON_ICO}" PROPERTIES GENERATED TRUE)
    add_custom_target(app_icon_resource ALL DEPENDS "${APP_ICON_ICO}")
    add_dependencies(aifilesorter app_icon_resource)
    if(STARTER_TARGET)
        add_dependencies(${STARTER_TARGET} app_icon_resource)
    endif()
    target_sources(aifilesorter PRIVATE "${APP_ICON_RC}")
    if(STARTER_TARGET)
        target_sources(${STARTER_TARGET} PRIVATE "${APP_ICON_RC}")
    endif()

    # Version info resource generated from app_version.hpp
    set(APP_VERSION_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/include/app_version.hpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${APP_VERSION_HEADER}")
    file(READ "${APP_VERSION_HEADER}" APP_VERSION_CONTENTS)
    string(REGEX MATCH
        "APP_VERSION[ \t\r\n]*\\([ \t\r\n]*\\{([0-9]+),[ \t\r\n]*([0-9]+),[ \t\r\n]*([0-9]+)\\}[ \t\r\n]*\\)"
        _
        "${APP_VERSION_CONTENTS}")
    if(CMAKE_MATCH_1)
        set(APP_VER_MAJOR "${CMAKE_MATCH_1}")
        set(APP_VER_MINOR "${CMAKE_MATCH_2}")
        set(APP_VER_PATCH "${CMAKE_MATCH_3}")
    else()
        set(APP_VER_MAJOR "0")
        set(APP_VER_MINOR "0")
        set(APP_VER_PATCH "0")
    endif()

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/windows/version.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc"
        @ONLY
    )
    target_sources(aifilesorter PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc")
    if(STARTER_TARGET)
        target_sources(${STARTER_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc")
    endif()

    file(GLOB _aifs_precompiled_cpu_payload LIST_DIRECTORIES false
        "${PRECOMPILED_CPU_BIN_DIR}/*")
    file(GLOB _aifs_precompiled_cuda_payload LIST_DIRECTORIES false
        "${PRECOMPILED_CUDA_BIN_DIR}/*")
    file(GLOB _aifs_precompiled_vulkan_payload LIST_DIRECTORIES false
        "${PRECOMPILED_VULKAN_BIN_DIR}/*")
    if(AI_FILE_SORTER_LIGHT)
        set(_aifs_precompiled_cpu_payload "")
        set(_aifs_precompiled_cuda_payload "")
        set(_aifs_precompiled_vulkan_payload "")
    endif()
    # Backend payloads must use the application's selected curl, including when
    # old precompiled directories still contain a different runtime.
    foreach(_aifs_payload IN ITEMS _aifs_precompiled_cpu_payload
            _aifs_precompiled_cuda_payload _aifs_precompiled_vulkan_payload)
        list(FILTER ${_aifs_payload} EXCLUDE REGEX "/libcurl[.]dll$")
    endforeach()

    if(_aifs_precompiled_cpu_payload)
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wocuda"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${_aifs_precompiled_cpu_payload}
                "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wocuda"
        )
    else()
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E remove_directory "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wocuda"
        )
    endif()

    if(_aifs_precompiled_cuda_payload)
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wcuda"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${_aifs_precompiled_cuda_payload}
                "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wcuda"
        )
    else()
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E remove_directory "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wcuda"
        )
    endif()

    if(_aifs_precompiled_vulkan_payload)
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wvulkan"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${_aifs_precompiled_vulkan_payload}
                "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wvulkan"
        )
    else()
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E remove_directory "$<TARGET_FILE_DIR:aifilesorter>/lib/ggml/wvulkan"
        )
    endif()

    set(_aifs_root_ggml_runtime_dlls
        llama.dll
        llama-common.dll
        mtmd.dll
        ggml.dll
        ggml-base.dll
        ggml-cpu.dll
        ggml-blas.dll
        ggml-cuda.dll
        ggml-vulkan.dll
        vulkan-1.dll)

    if(_aifs_effective_windows_package_kind STREQUAL "MSIX")
        foreach(_aifs_root_ggml_dll IN LISTS _aifs_root_ggml_runtime_dlls)
            add_custom_command(TARGET aifilesorter POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E rm -f "$<TARGET_FILE_DIR:aifilesorter>/${_aifs_root_ggml_dll}"
            )
        endforeach()
        if(_aifs_precompiled_vulkan_payload)
            add_custom_command(TARGET aifilesorter POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${_aifs_precompiled_vulkan_payload}
                    "$<TARGET_FILE_DIR:aifilesorter>"
                COMMAND_EXPAND_LISTS
            )
        endif()
    else()
        foreach(_aifs_root_ggml_dll IN LISTS _aifs_root_ggml_runtime_dlls)
            add_custom_command(TARGET aifilesorter POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E rm -f "$<TARGET_FILE_DIR:aifilesorter>/${_aifs_root_ggml_dll}"
            )
        endforeach()
    endif()
endif()

if(WIN32)
    # Refresh actual dependency DLLs even in an existing release tree, then test
    # the executable that will ship. A cached curl DLL must not select trust.
    # The Windows build script rechecks this same runtime after deployment.
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/expected-curl-$<CONFIG>.txt"
        CONTENT "$<TARGET_FILE_NAME:CURL::libcurl>")
    if(VCPKG_TARGET_TRIPLET)
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                "-DAIFS_VCPKG_INSTALLED_ROOT=${AIFS_VCPKG_INSTALLED_ROOT}"
                "-DAIFS_VCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET}"
                "-DAIFS_TARGET_CONFIG=$<CONFIG>"
                "-DAIFS_DEST_DIR=$<TARGET_FILE_DIR:aifilesorter>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/scripts/stage_vcpkg_runtime.cmake")
    endif()
    if(AI_FILE_SORTER_LIGHT)
        add_custom_command(TARGET aifilesorter POST_BUILD
            COMMAND "${POWERSHELL_EXECUTABLE}" -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/stage_windows_light.ps1"
                -AppDirectory "${CMAKE_CURRENT_SOURCE_DIR}"
                -OutputDirectory "$<TARGET_FILE_DIR:aifilesorter>"
            VERBATIM)
    endif()
    add_custom_command(TARGET aifilesorter POST_BUILD
        COMMAND "${POWERSHELL_EXECUTABLE}" -NoProfile -ExecutionPolicy Bypass
            -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/verify_windows_tls.ps1"
            -Directory "$<TARGET_FILE_DIR:aifilesorter>"
            -ExpectedCurlDll "$<TARGET_FILE_NAME:CURL::libcurl>" -RemoveLegacyBundle
        VERBATIM)
endif()

if(AI_FILE_SORTER_BUILD_TESTS)
    include(CTest)
    set(_catch2_source_dir "${CMAKE_SOURCE_DIR}/../external/Catch2")
    if(EXISTS "${_catch2_source_dir}/CMakeLists.txt")
        add_subdirectory(${_catch2_source_dir} ${CMAKE_BINARY_DIR}/catch2-build)
    else()
        message(STATUS "Catch2 submodule not found, fetching via FetchContent")
        include(FetchContent)
        FetchContent_Declare(
            Catch2
            GIT_REPOSITORY https://github.com/catchorg/Catch2.git
            GIT_TAG v3.5.2
        )
        FetchContent_MakeAvailable(Catch2)
    endif()

    function(aifs_stage_test_runtime target_name)
        if(WIN32)
            set(_aifs_test_runtime_dlls "")
            add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_RUNTIME_DLLS:${target_name}>
                    $<TARGET_FILE_DIR:${target_name}>
                COMMAND_EXPAND_LISTS
            )

            if(EXISTS "${PRECOMPILED_CPU_BIN_DIR}")
                foreach(_aifs_precompiled_runtime_name IN ITEMS
                    llama.dll
                    llama-common.dll
                    mtmd.dll
                    ggml.dll
                    ggml-base.dll
                    ggml-cpu.dll
                    ggml-blas.dll
                    libopenblas.dll
                    libgomp-1.dll
                    libgcc_s_seh-1.dll
                    libgfortran-5.dll
                    libwinpthread-1.dll
                    libquadmath-0.dll)
                    set(_aifs_precompiled_runtime_path
                        "${PRECOMPILED_CPU_BIN_DIR}/${_aifs_precompiled_runtime_name}")
                    if(EXISTS "${_aifs_precompiled_runtime_path}")
                        list(APPEND _aifs_test_runtime_dlls
                            "${_aifs_precompiled_runtime_path}")
                    endif()
                endforeach()
            endif()

            set(_aifs_mingw_runtime_search_paths "")
            if(DEFINED ENV{OPENBLAS_ROOT} AND NOT "$ENV{OPENBLAS_ROOT}" STREQUAL "")
                list(APPEND _aifs_mingw_runtime_search_paths "$ENV{OPENBLAS_ROOT}/bin")
            endif()
            list(APPEND _aifs_mingw_runtime_search_paths "C:/msys64/ucrt64/bin")
            list(APPEND _aifs_mingw_runtime_search_paths "C:/msys64/mingw64/bin")

            foreach(_aifs_mingw_runtime_name IN ITEMS
                libgomp-1.dll
                libgcc_s_seh-1.dll
                libgfortran-5.dll
                libwinpthread-1.dll
                libquadmath-0.dll)
                foreach(_aifs_runtime_path IN LISTS _aifs_mingw_runtime_search_paths)
                    if(EXISTS "${_aifs_runtime_path}/${_aifs_mingw_runtime_name}")
                        list(APPEND _aifs_test_runtime_dlls
                            "${_aifs_runtime_path}/${_aifs_mingw_runtime_name}")
                        break()
                    endif()
                endforeach()
            endforeach()

            list(REMOVE_DUPLICATES _aifs_test_runtime_dlls)
            if(_aifs_test_runtime_dlls)
                add_custom_command(TARGET ${target_name} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        ${_aifs_test_runtime_dlls}
                        $<TARGET_FILE_DIR:${target_name}>
                    COMMAND_EXPAND_LISTS
                )
            endif()

            if(VCPKG_TARGET_TRIPLET)
                add_custom_command(TARGET ${target_name} POST_BUILD
                    COMMAND ${CMAKE_COMMAND}
                        "-DAIFS_VCPKG_INSTALLED_ROOT=${AIFS_VCPKG_INSTALLED_ROOT}"
                        "-DAIFS_VCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET}"
                        "-DAIFS_TARGET_CONFIG=$<CONFIG>"
                        "-DAIFS_DEST_DIR=$<TARGET_FILE_DIR:${target_name}>"
                        -P "${CMAKE_CURRENT_SOURCE_DIR}/scripts/stage_vcpkg_runtime.cmake"
                )
            endif()

            aifs_stage_windows_qt_plugins(${target_name})
        endif()

        aifs_stage_pdfium_runtime(${target_name})
    endfunction()

    function(aifs_add_windows_test_executable target_name)
        if(WIN32)
            set(VCPKG_APPLOCAL_DEPS OFF)
        endif()
        add_executable(${target_name} ${ARGN})
    endfunction()

    function(aifs_set_windows_test_runtime_output target_name)
        if(NOT WIN32)
            return()
        endif()

        set_target_properties(${target_name} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tests"
        )

        foreach(_aifs_test_config IN ITEMS Debug Release MinSizeRel RelWithDebInfo)
            string(TOUPPER "${_aifs_test_config}" _aifs_test_config_upper)
            set_target_properties(${target_name} PROPERTIES
                "RUNTIME_OUTPUT_DIRECTORY_${_aifs_test_config_upper}"
                "${CMAKE_CURRENT_BINARY_DIR}/tests/${_aifs_test_config}"
            )
        endforeach()
    endfunction()

    aifs_add_windows_test_executable(ai_file_sorter_tests
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/helpers/StoragePluginConformanceHarness.cpp"
        ${APP_LIB_SOURCES}
        ${AIFS_TEST_ONLY_APP_SOURCES}
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_embedded_env.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_tiff_images.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_cloud_path_support.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_validation_ports.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_utils.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_unicode_boundaries.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_curl_tls.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_file_scanner.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_local_fs_provider.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_folder_tree_catalog.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_folder_purpose_metadata.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_folder_structure_plugins.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_folder_structure_templates.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_folder_structure_localization.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_johnny_decimal_tools.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_protected_project_detector.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_local_llm_backend.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_local_llm_prompt_builder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_local_inference_options.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_native_chat_template.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_llm_request_runner.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_inference_audit.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_folder_tree_llm_router.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_folder_tree_selection_contract.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_native_json_schema_grammar.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_ggml_runtime_paths.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_llm_downloader.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_backend_setup_dialog.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_application_restart.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_backend_maintenance.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_backend_archive_installer.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_custom_llm.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_category_date_suffix.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_app_theme.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_category_language_support.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_llm_selection_dialog_local.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_update_feed.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_updater.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_updater_build_modes.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_version.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_visual_llm_runtime.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_visual_input_budget.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_llm_selection_visual_backend_model.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_llm_selection_dialog_visual.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_category_language_menu.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_translation.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_image_options.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_analysis_control_rules.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_sorting_rules.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_storage_support.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_progress_controller.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_connection.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_visual_fallback.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_settings_image_options.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_windows_network_locations.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_ui_translator.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_cache_maintenance_service.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_cache_maintenance_dialog.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_suitability_benchmark_dialog.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_main_app_cache_action.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_storage_plugin_conformance.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_storage_plugin_dialog.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_categorization_dialog.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_review_file_naming.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_review_name_validator.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_review_history_store.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_checkbox_matrix.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_review_dialog_rename_gate.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_cli_reporter.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_support_prompt.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_remote_api_error.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_custom_api_endpoint.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_http_image_analyzer.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_consistency_pass.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_whitelist_and_prompt.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_app_test_runner.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_user_learning_store.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_database_manager_rename_only.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_cache_interactions.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_onedrive_storage_provider.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_dropbox_linux.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_content_analysis_cache.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_document_analysis_budget.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_pdf_ocr.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_content_context_routing.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_image_rename_metadata_service.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_filename_localization_service.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_llava_image_analyzer.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_image_analyzer_factory.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_media_rename_metadata_service.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_analysis_runtime_lock.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_headless_analysis_command.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_headless_settings_overrides_json.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_headless_status_json.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_single_instance_coordinator.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_windows_cuda_probe.cpp"
    )

    aifs_add_windows_test_executable(aifs_storage_plugin_stub
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/helpers/storage_plugin_stub.cpp"
    )
    target_link_libraries(aifs_storage_plugin_stub PRIVATE Qt6::Core)
    set_target_properties(aifs_storage_plugin_stub PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    )
    aifs_set_windows_test_runtime_output(aifs_storage_plugin_stub)

    target_include_directories(ai_file_sorter_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/helpers"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit"
        ${AIFS_LLAMA_INCLUDE_DIRS}
        ${DOC_DEPS_INCLUDE_DIRS}
    )

    if(AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "bundled-source" AND TARGET vendor-hash)
        target_sources(ai_file_sorter_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_bundled_llama_hash.cpp")
    endif()

    target_link_libraries(ai_file_sorter_tests PRIVATE
        Catch2::Catch2WithMain
        Qt6::Core
        Qt6::Network
        Qt6::Widgets
        CURL::libcurl
        TIFF::TIFF
        OpenSSL::SSL OpenSSL::Crypto
        ${AIFS_SQLITE_TARGET}
        JsonCpp::JsonCpp
        spdlog::spdlog
        fmt::fmt
        Intl::Intl
        ${AIFS_LLAMA_LINK_LIBRARIES}
        ${MEDIAINFO_DEPS_LIBS}
        ${DOC_DEPS_LIBS}
    )

    qt_add_resources(ai_file_sorter_tests "ai_file_sorter_test_app_resources"
        PREFIX "/dev/hfstudio/AIFileSorter"
        FILES ${APP_RESOURCE_FILES}
    )

    aifs_add_translation_resources(ai_file_sorter_tests)

    target_compile_definitions(ai_file_sorter_tests PRIVATE
        AI_FILE_SORTER_TEST_BUILD=1
        AIFS_STORAGE_PLUGIN_STUB_NAME="$<TARGET_FILE_NAME:aifs_storage_plugin_stub>"
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    aifs_apply_plugin_build_config(ai_file_sorter_tests)
    if(APPLE)
        target_link_libraries(ai_file_sorter_tests PRIVATE "${AIFS_FOUNDATION_FRAMEWORK}" "${AIFS_METAL_FRAMEWORK}" "${AIFS_COREGRAPHICS_FRAMEWORK}")
    endif()
    aifs_apply_llama_feature_config(ai_file_sorter_tests)
    add_dependencies(ai_file_sorter_tests aifs_storage_plugin_stub)
    aifs_apply_update_mode(ai_file_sorter_tests)
    aifs_apply_expected_update_mode(ai_file_sorter_tests "${_aifs_effective_update_mode}")
    aifs_set_windows_test_runtime_output(ai_file_sorter_tests)

    if(WIN32)
        target_link_libraries(ai_file_sorter_tests PRIVATE ggml ggml_base ggml_cpu)
        foreach(libName IN LISTS WIN_SYSTEM_LIBS)
            string(TOUPPER "${libName}" upperLib)
            set(varName "${upperLib}_LIBRARY")
            if(DEFINED ${varName} AND ${varName})
                target_link_libraries(ai_file_sorter_tests PRIVATE "${${varName}}")
            else()
                target_link_libraries(ai_file_sorter_tests PRIVATE ${libName})
            endif()
        endforeach()
    endif()

    aifs_stage_test_runtime(ai_file_sorter_tests)
    aifs_stage_ocr_data(ai_file_sorter_tests)
    if(WIN32)
        add_custom_command(TARGET ai_file_sorter_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:aifs_storage_plugin_stub>
                $<TARGET_FILE_DIR:ai_file_sorter_tests>
        )
    endif()

    aifs_add_windows_test_executable(aifs_storage_plugin_conformance
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/tools/storage_plugin_conformance_main.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/helpers/StoragePluginConformanceHarness.cpp"
    )
    target_include_directories(aifs_storage_plugin_conformance PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../tests/helpers"
    )
    target_link_libraries(aifs_storage_plugin_conformance PRIVATE Qt6::Core)
    add_dependencies(aifs_storage_plugin_conformance aifs_storage_plugin_stub)
    aifs_set_windows_test_runtime_output(aifs_storage_plugin_conformance)
    aifs_stage_test_runtime(aifs_storage_plugin_conformance)
    if(WIN32)
        add_custom_command(TARGET aifs_storage_plugin_conformance POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:aifs_storage_plugin_stub>
                $<TARGET_FILE_DIR:aifs_storage_plugin_conformance>
        )
    endif()

    if(WIN32)
        set(AIFS_UPDATER_MODE_TEST_APP_SOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/NativeRotatingFileSink.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/CurlTls.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/IniConfig.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/Logger.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/Settings.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/UpdateArchiveExtractor.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/UpdateFeed.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/UpdateInstaller.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/UpdateInstallerDownload.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/Updater.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/Utils.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/VisualModelCatalog.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/WindowsCudaProbe.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/WindowsCudaRuntimeSelection.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/lib/Version.cpp"
        )

        function(aifs_add_updater_mode_test target_name update_mode)
            aifs_add_windows_test_executable(${target_name}
                ${AIFS_UPDATER_MODE_TEST_APP_SOURCES}
                "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit/test_updater_build_modes.cpp"
            )

            target_include_directories(${target_name} PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
                "${CMAKE_CURRENT_SOURCE_DIR}/../tests/unit"
                ${DOC_DEPS_INCLUDE_DIRS}
            )

            target_link_libraries(${target_name} PRIVATE
                Catch2::Catch2WithMain
                Qt6::Core
                Qt6::Widgets
                CURL::libcurl
                OpenSSL::SSL OpenSSL::Crypto
                ${AIFS_SQLITE_TARGET}
                JsonCpp::JsonCpp
                spdlog::spdlog
                fmt::fmt
                Intl::Intl
                ${DOC_DEPS_LIBS}
            )

            target_compile_definitions(${target_name} PRIVATE AI_FILE_SORTER_TEST_BUILD=1 WIN32_LEAN_AND_MEAN NOMINMAX)
            foreach(libName IN LISTS WIN_SYSTEM_LIBS)
                string(TOUPPER "${libName}" upperLib)
                set(varName "${upperLib}_LIBRARY")
                if(DEFINED ${varName} AND ${varName})
                    target_link_libraries(${target_name} PRIVATE "${${varName}}")
                else()
                    target_link_libraries(${target_name} PRIVATE ${libName})
                endif()
            endforeach()

            aifs_apply_named_update_mode(${target_name} "${update_mode}")
            aifs_apply_expected_update_mode(${target_name} "${update_mode}")
            aifs_set_windows_test_runtime_output(${target_name})
            aifs_stage_test_runtime(${target_name})
        endfunction()

        aifs_add_updater_mode_test(ai_file_sorter_updater_notify_only_tests "NOTIFY_ONLY")
        aifs_add_updater_mode_test(ai_file_sorter_updater_disabled_tests "DISABLED")
    endif()

    if(BUILD_TESTING)
        add_test(NAME ai_file_sorter_tests COMMAND ai_file_sorter_tests)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            # Exercise startup/logging in the production executable, not only the test-linked services.
            add_dependencies(ai_file_sorter_tests aifilesorter)
            set(_aifs_headless_stdout_runtime_args "")
            if(APPLE AND _aifs_pdfium_uses_embedded_runtime)
                list(APPEND _aifs_headless_stdout_runtime_args --check-macos-pdfium)
            endif()
            add_test(
                NAME headless_stdout_contract
                COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/../tests/integration/test_headless_stdout.py
                    --app $<TARGET_FILE:aifilesorter> ${_aifs_headless_stdout_runtime_args} -v
            )
            set_tests_properties(headless_stdout_contract PROPERTIES LABELS "headless;integration" TIMEOUT 120)
            if(WIN32)
                set(_aifs_manifest_launcher_args "")
                if(STARTER_TARGET)
                    list(APPEND _aifs_manifest_launcher_args --launcher $<TARGET_FILE:${STARTER_TARGET}>)
                endif()
                add_test(NAME windows_app_manifest
                    COMMAND ${Python3_EXECUTABLE}
                        ${CMAKE_SOURCE_DIR}/../tests/integration/test_windows_app_manifest.py
                        --app $<TARGET_FILE:aifilesorter> ${_aifs_manifest_launcher_args} -v)
                set_tests_properties(windows_app_manifest PROPERTIES LABELS "windows;integration" TIMEOUT 30)
            endif()
            if(WIN32 AND STARTER_TARGET)
                add_dependencies(ai_file_sorter_tests ${STARTER_TARGET})
                add_test(NAME headless_launcher_stdout_contract
                    COMMAND ${Python3_EXECUTABLE}
                        ${CMAKE_SOURCE_DIR}/../tests/integration/test_headless_stdout.py
                        --app $<TARGET_FILE:${STARTER_TARGET}> -v)
                set_tests_properties(headless_launcher_stdout_contract PROPERTIES
                    LABELS "windows;headless;integration" TIMEOUT 120)
            endif()
            add_test(
                NAME live_llm_process_cleanup
                COMMAND ${Python3_EXECUTABLE} -m unittest discover
                    -s ${CMAKE_SOURCE_DIR}/../tests/live_llm
                    -p test_headless_live_llm_processes.py -v)
            set_tests_properties(live_llm_process_cleanup PROPERTIES
                LABELS "headless;integration" TIMEOUT 60)
            if(WIN32 AND MSVC AND AI_FILE_SORTER_LLAMA_PROVIDER STREQUAL "precompiled")
                add_library(aifs_incompatible_vulkan_loader SHARED
                    "${CMAKE_SOURCE_DIR}/../tests/fixtures/incompatible_vulkan_loader.cpp")
                set_target_properties(aifs_incompatible_vulkan_loader PROPERTIES
                    OUTPUT_NAME "vulkan-1"
                    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/vulkan-fixture/$<CONFIG>")
                add_dependencies(ai_file_sorter_tests aifs_incompatible_vulkan_loader)
                set(_aifs_startup_launcher_args "")
                if(STARTER_TARGET)
                    add_dependencies(ai_file_sorter_tests ${STARTER_TARGET})
                    list(APPEND _aifs_startup_launcher_args --launcher $<TARGET_FILE:${STARTER_TARGET}>)
                endif()
                add_test(
                    NAME windows_vulkan_startup
                    COMMAND ${Python3_EXECUTABLE}
                        ${CMAKE_SOURCE_DIR}/../tests/integration/test_windows_vulkan_startup.py
                        --app $<TARGET_FILE:aifilesorter>
                        --incompatible-loader $<TARGET_FILE:aifs_incompatible_vulkan_loader>
                        ${_aifs_startup_launcher_args} -v)
                set_tests_properties(windows_vulkan_startup PROPERTIES
                    LABELS "windows;packaging;integration" TIMEOUT 180)
            endif()
        endif()
        set(_aifs_storage_plugin_stub_for_conformance "$<TARGET_FILE:aifs_storage_plugin_stub>")
        if(WIN32)
            set(_aifs_storage_plugin_stub_for_conformance
                "$<TARGET_FILE_DIR:aifs_storage_plugin_conformance>/$<TARGET_FILE_NAME:aifs_storage_plugin_stub>")
        endif()
        add_test(
            NAME storage_plugin_conformance_stub
            COMMAND
                aifs_storage_plugin_conformance
                --connector "${_aifs_storage_plugin_stub_for_conformance}"
                --provider-id mockcloud
                --plugin-id mockcloud_storage_support
        )
        if(WIN32)
            add_test(NAME ai_file_sorter_updater_notify_only_tests COMMAND ai_file_sorter_updater_notify_only_tests)
            add_test(NAME ai_file_sorter_updater_disabled_tests COMMAND ai_file_sorter_updater_disabled_tests)
        endif()
        if(AI_FILE_SORTER_ENABLE_LIVE_LLM_TESTS)
            find_package(Python3 COMPONENTS Interpreter REQUIRED)
            set(_aifs_live_headless_app_target aifilesorter)
            if(STARTER_TARGET)
                set(_aifs_live_headless_app_target ${STARTER_TARGET})
            endif()
            add_test(
                NAME live_headless_llm_tests
                COMMAND
                    ${Python3_EXECUTABLE}
                    -u
                    ${CMAKE_SOURCE_DIR}/../tests/live_llm/headless_live_llm_tests.py
                    --app $<TARGET_FILE:${_aifs_live_headless_app_target}>
            )
            set_tests_properties(live_headless_llm_tests PROPERTIES
                LABELS "live-llm;headless"
                SKIP_RETURN_CODE 77
                TIMEOUT 7200
            )
        endif()
    endif()

    if(WIN32)
        find_program(AI_FILE_SORTER_POWERSHELL_EXECUTABLE NAMES pwsh powershell REQUIRED)
        add_test(
            NAME windows_cuda_runtime_staging
            COMMAND ${AI_FILE_SORTER_POWERSHELL_EXECUTABLE} -NoProfile -ExecutionPolicy Bypass
                -File ${CMAKE_SOURCE_DIR}/../tests/test_windows_cuda_runtime.ps1
        )
        set_tests_properties(windows_cuda_runtime_staging PROPERTIES LABELS "build;cuda" TIMEOUT 60)
        add_test(
            NAME windows_build_options
            COMMAND ${AI_FILE_SORTER_POWERSHELL_EXECUTABLE} -NoProfile -ExecutionPolicy Bypass
                -File ${CMAKE_SOURCE_DIR}/../tests/test_windows_build_options.ps1
        )
        set_tests_properties(windows_build_options PROPERTIES LABELS "build;windows" TIMEOUT 30)
        add_test(NAME windows_runtime_build
            COMMAND ${AI_FILE_SORTER_POWERSHELL_EXECUTABLE} -NoProfile -ExecutionPolicy Bypass
                -File ${CMAKE_SOURCE_DIR}/../tests/test_windows_runtime_build.ps1)
        set_tests_properties(windows_runtime_build PROPERTIES LABELS "build;windows" TIMEOUT 30)
        add_test(NAME windows_runtime_deployment
            COMMAND ${AI_FILE_SORTER_POWERSHELL_EXECUTABLE} -NoProfile -ExecutionPolicy Bypass
                -File ${CMAKE_SOURCE_DIR}/../tests/test_windows_runtime_deployment.ps1)
        set_tests_properties(windows_runtime_deployment PROPERTIES LABELS "build;windows" TIMEOUT 30)
        add_test(NAME windows_msvc_runtime
            COMMAND ${AI_FILE_SORTER_POWERSHELL_EXECUTABLE} -NoProfile -ExecutionPolicy Bypass
                -File ${CMAKE_SOURCE_DIR}/../tests/test_windows_msvc_runtime.ps1)
        set_tests_properties(windows_msvc_runtime PROPERTIES LABELS "build;windows" TIMEOUT 30)
        add_test(NAME windows_backend_packs
            COMMAND ${AI_FILE_SORTER_POWERSHELL_EXECUTABLE} -NoProfile -ExecutionPolicy Bypass
                -File ${CMAKE_SOURCE_DIR}/../tests/test_windows_backend_packs.ps1)
        set_tests_properties(windows_backend_packs PROPERTIES LABELS "build;windows" TIMEOUT 60)
    endif()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    add_executable(aifs_curl_tls_probe
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/curl_tls_probe.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/CurlTls.cpp")
    target_include_directories(aifs_curl_tls_probe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(aifs_curl_tls_probe PRIVATE CURL::libcurl)
    if(WIN32)
        aifs_set_windows_test_runtime_output(aifs_curl_tls_probe)
        aifs_stage_test_runtime(aifs_curl_tls_probe)
    endif()
    add_dependencies(ai_file_sorter_tests aifs_curl_tls_probe)
    if(Python3_Interpreter_FOUND)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/localize_ai_file_sorter.py")
            add_test(NAME localization_validation
                COMMAND ${Python3_EXECUTABLE} -B
                    ${CMAKE_SOURCE_DIR}/../tests/test_localization_validation.py -v)
            set_tests_properties(localization_validation PROPERTIES LABELS "localization" TIMEOUT 30)
        endif()
        add_test(NAME curl_tls_trust
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/../tests/integration/test_curl_tls.py
                --probe $<TARGET_FILE:aifs_curl_tls_probe> -v)
        set_tests_properties(curl_tls_trust PROPERTIES LABELS "tls;integration" TIMEOUT 60)
        if(APPLE)
            add_test(NAME macos_bundle_runtime
                COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/../tests/test_macos_bundle_runtime.py -v)
            set_tests_properties(macos_bundle_runtime PROPERTIES LABELS "build;packaging" TIMEOUT 60)
            add_test(NAME macos_backend_packs
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/../tests/packaging/test_macos_backend_packs.py -v)
            set_tests_properties(macos_backend_packs PROPERTIES LABELS "build;packaging;macos" TIMEOUT 120)
            add_test(NAME macos_light_options
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/../tests/test_macos_light_options.py -v)
            set_tests_properties(macos_light_options PROPERTIES LABELS "build;packaging;macos" TIMEOUT 30)
        endif()
        if(WIN32)
            add_test(NAME windows_curl_tls_revocation
                COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/../tests/integration/test_windows_curl_tls.py
                    --probe $<TARGET_FILE:aifs_curl_tls_probe>
                    --curl-dll $<TARGET_FILE_NAME:CURL::libcurl> -v)
            set_tests_properties(windows_curl_tls_revocation PROPERTIES
                LABELS "windows;tls;integration" TIMEOUT 120)
            add_test(NAME windows_tls_layout
                COMMAND ${AI_FILE_SORTER_POWERSHELL_EXECUTABLE} -NoProfile -ExecutionPolicy Bypass
                    -File ${CMAKE_SOURCE_DIR}/../tests/test_windows_tls_layout.ps1
                    -Directory $<TARGET_FILE_DIR:aifilesorter>
                    -ExpectedCurlDll $<TARGET_FILE_NAME:CURL::libcurl> -Python ${Python3_EXECUTABLE})
            set_tests_properties(windows_tls_layout PROPERTIES LABELS "windows;tls;packaging" TIMEOUT 60)
        endif()
    endif()
    if(NOT WIN32)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Python3_Interpreter_FOUND)
            add_test(NAME linux_backend_packs
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/../tests/packaging/test_linux_backend_packs.py -v)
            set_tests_properties(linux_backend_packs PROPERTIES LABELS "linux;packaging" TIMEOUT 60)
        endif()
        find_program(AI_FILE_SORTER_MAKE_EXECUTABLE NAMES gmake make)
        if(Python3_Interpreter_FOUND AND AI_FILE_SORTER_MAKE_EXECUTABLE)
            add_test(
                NAME make_build_config
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/../tests/test_make_build_config.py -v
            )
            set_tests_properties(make_build_config PROPERTIES LABELS "build" TIMEOUT 60)
        endif()
        add_test(
            NAME integration_run_all
            COMMAND ${CMAKE_COMMAND} -E env bash ${CMAKE_SOURCE_DIR}/../tests/run_all_tests.sh
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/..
        )
        set_tests_properties(integration_run_all PROPERTIES
            PASS_REGULAR_EXPRESSION "All tests completed successfully."
        )
    endif()
endif()
