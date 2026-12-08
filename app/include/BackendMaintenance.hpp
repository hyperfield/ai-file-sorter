#pragma once

#include <QJsonObject>
#include <QStringList>
#include <filesystem>

/** @brief Queues verified backend changes and applies them before runtime loading. */
class BackendMaintenance {
public:
    /** @brief A backend's requested change for the next process start. */
    enum class Pending { None, Install, Remove };
    /** @brief Binds maintenance to this release and its writable runtime storage.
     * @param application_directory Executable directory used to resolve the release manifest.
     * @param runtime_directory Installation root, or empty for the normal platform storage.
     */
    explicit BackendMaintenance(std::filesystem::path application_directory,
                                std::filesystem::path runtime_directory = {});
    /** @brief Returns the fixed runtime directory name for a validated backend identifier.
     * @param backend One of cpu, cuda, vulkan or metal.
     */
    static QString runtime_name(const QString& backend);
    /** @brief Lists backend identifiers in fallback-first order. */
    static QStringList backend_ids();
    /** @brief Reports whether a runtime directory exists, including damaged/obsolete installs.
     * @param backend Backend identifier.
     */
    bool installed(const QString& backend) const;
    /** @brief Reports a backend's queued operation.
     * @param backend Backend identifier.
     */
    Pending pending(const QString& backend) const;
    /** @brief Reports effective installation after queued changes.
     * @param backend Backend identifier.
     */
    bool installed_after_restart(const QString& backend) const;
    /** @brief Reports whether changes await restart. */
    bool has_pending() const;
    /** @brief Reserves a private staging directory for the existing verified installer. */
    std::filesystem::path create_staging_directory() const;
    /** @brief Verifies and queues an installer-prepared pack and its CPU fallback.
     * @param backend Backend identifier.
     * @param staging_directory Directory returned by create_staging_directory().
     */
    void schedule_install(const QString& backend, const std::filesystem::path& staging_directory);
    /** @brief Queues removal, preserving CPU fallback unless every backend is removed.
     * @param backend Backend identifier, or all.
     */
    void schedule_remove(const QString& backend);
    /** @brief Cancels queued changes without modifying installed runtimes. */
    void cancel_pending();
    /** @brief Applies queued changes under the exclusive runtime lock before loading libraries.
     * @return Empty on success, or a diagnostic while retaining the queued operation.
     */
    QString apply_pending();
    /** @brief Records current hardware support and decides whether to offer management once.
     * @param capability_key Stable supported-backend signature for this computer.
     * @param changes_useful Whether installed backends need attention on this hardware.
     */
    bool observe_hardware(const QString& capability_key, bool changes_useful);
    /** @brief Returns the writable installation root. */
    const std::filesystem::path& runtime_directory() const { return root_; }

private:
    /** @brief Reads the pending transaction with release and identifier validation. */
    QJsonObject read_changes() const;
    /** @brief Atomically stores the pending transaction.
     * @param changes Validated backend-to-stage mapping; null values indicate removal.
     */
    void write_changes(const QJsonObject& changes) const;
    /** @brief Resolves a backend directory inside the installation root.
     * @param backend Validated backend identifier.
     */
    std::filesystem::path runtime_path(const QString& backend) const;
    /** @brief Verifies every staged runtime file against the bundled manifest.
     * @param backend Backend identifier.
     * @param stage Validated staging root.
     */
    void verify_staged(const QString& backend, const std::filesystem::path& stage) const;
    std::filesystem::path application_;
    std::filesystem::path root_;
    std::filesystem::path maintenance_;
};
