#pragma once
#include "BackendHardwareProbe.hpp"
#include <QObject>
#include <filesystem>
#include <functional>
#include <thread>

/** @brief Probes startup hardware asynchronously and offers useful backend changes once. */
class BackendHardwareMonitor : public QObject {
public:
    /** @brief Binds the monitor to a release and normal per-user/portable backend storage.
     * @param application_directory Directory containing BackendPacks.json.
     */
    explicit BackendHardwareMonitor(std::filesystem::path application_directory);
    /** @brief Joins driver probing before releasing callback ownership. */
    ~BackendHardwareMonitor() override;
    /** @brief Starts the one-time startup check.
     * @param offer Callback on the UI thread when useful hardware changes are newly observed.
     */
    void start(std::function<void(BackendHardwareSupport)> offer);
private:
    std::filesystem::path application_;
    std::jthread worker_;
};
