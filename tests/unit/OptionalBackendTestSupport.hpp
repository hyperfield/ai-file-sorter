#pragma once
#include "LocalBackendRuntime.hpp"
#include "UnixGgmlRuntime.hpp"
#include "Utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>

/** @brief Loads an explicitly supplied optional test runtime or skips runtime-dependent checks. */
inline void require_optional_test_runtime()
{
#if defined(AI_FILE_SORTER_LIGHT) && (defined(__linux__) || defined(__APPLE__))
    if (LocalBackendRuntime::available()) return;
    const auto* application = std::getenv("AIFS_TEST_BACKEND_APPLICATION");
    if (!application) SKIP("Optional runtime check: set AIFS_TEST_BACKEND_APPLICATION and install matching packs in the test profile.");
    UnixGgmlRuntime::initialize(Utils::utf8_to_path(application));
    REQUIRE(LocalBackendRuntime::available());
#endif
}
