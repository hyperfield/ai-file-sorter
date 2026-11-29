#pragma once

/** @brief Hardware support discovered before any local runtime pack is installed. */
struct BackendHardwareSupport {
    bool cuda{false};
    bool vulkan{false};
    int cuda_driver_version{0};
};

/**
 * @brief Detects usable CUDA drivers and Vulkan physical devices without loading GGML.
 * @return Driver/device availability on Windows/Linux, or an empty result on other platforms.
 */
BackendHardwareSupport detect_backend_hardware();
