#pragma once

/** @brief Hardware support discovered before any local runtime pack is installed. */
struct BackendHardwareSupport {
    bool cuda{false};
    bool vulkan{false};
    int cuda_driver_version{0};
    bool metal{false};
};

/**
 * @brief Detects supported GPU drivers/devices without loading GGML.
 * @return CUDA/Vulkan support on Windows/Linux and Metal support on macOS.
 */
BackendHardwareSupport detect_backend_hardware();
