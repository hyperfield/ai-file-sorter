#pragma once

#include "BackendHardwareProbe.hpp"
#include "BackendPackCatalog.hpp"
#include <QDialog>
#include <QCoreApplication>
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <thread>

class LLMDownloader;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QProcess;

/** @brief Guides hardware selection and downloads and installs a compatible local backend pack. */
class BackendSetupDialog : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(BackendSetupDialog)
public:
    /** @brief Installation paths and an optional deterministic hardware result for embedding and tests. */
    struct Options {
        std::filesystem::path application_directory;
        std::filesystem::path cache_directory;
        QString download_base_url;
        std::optional<BackendHardwareSupport> hardware;
        std::filesystem::path runtime_directory;
        QString preferred_backend;
        bool force_reinstall{false};
        bool defer_installation{false};
    };
    /**
     * @brief Creates guided backend setup using the application's download controls.
     * @param options Installation paths, endpoint and optional hardware probe result.
     * @param parent Owning model selection dialog.
     */
    explicit BackendSetupDialog(Options options, QWidget* parent = nullptr);
    /** @brief Cancels network work and waits for any installation transaction. */
    ~BackendSetupDialog() override;
    /** @brief Reports whether a compatible pack is installed and ready for the next app start. */
    bool installation_ready() const { return ready_; }
    /** @brief Reports an explicit restart choice after successful backend setup. */
    bool restart_requested() const { return restart_requested_; }

protected:
    /** @brief Cancels an active transfer before closing, or accepts completed setup. */
    void reject() override;
    /** @brief Prevents closing during the installation transaction. */
    void closeEvent(QCloseEvent* event) override;

private:
#ifdef AI_FILE_SORTER_TEST_BUILD
    friend class BackendSetupDialogTestAccess;
#endif
    /** @brief Builds the standard dialog controls and shared download progress bar. */
    void setup_ui();
    /** @brief Filters compatible packs and recommends the preferred supported backend. */
    void apply_hardware(BackendHardwareSupport support);
    /** @brief Refreshes guidance and installation state for the selected backend. */
    void update_choice();
    /** @brief Shows restart actions only after the selected pack is installed. */
    void update_completion_controls();
    /** @brief Starts a resumable download without blocking the UI thread. */
    void start_download();
    /** @brief Checks headers and starts transfer callbacks on a worker thread. */
    void prepare_download();
    /** @brief Opens the offline archive picker. */
    void install_from_zip();
    /** @brief Invokes the shipped integrity-checking installer without a console window. */
    void install_archive(const std::filesystem::path& archive);
    /** @brief Prepares and queues a native archive on the installation worker.
     * @param archive Release-matched ZIP selected on the UI thread.
     * @param destination Private maintenance staging directory.
     */
    void prepare_native_archive(const std::filesystem::path& archive, const std::filesystem::path& destination);
    /** @brief Handles transaction completion and restores the application runtime lock. */
    void installer_finished(int exit_code);
    /** @brief Finishes installation after deferred verification/queueing has completed. */
    void finish_installation();
    /** @brief Restores the process runtime lock and returns any error message. */
    QString restore_runtime_lock();
    /** @brief Displays an error and enables retry. */
    void show_failure(const QString& message);
    /** @brief Updates controls while a download or installation is active. */
    void set_busy(bool busy);
    /** @brief Returns the currently selected compatible pack. */
    const BackendPack& selected_pack() const;
    /** @brief Dispatches a lifetime-checked callback to the dialog's UI thread. */
    void post(std::function<void(BackendSetupDialog&)> action);

    Options options_;
    BackendPackCatalog catalog_;
    std::vector<BackendPack> supported_packs_;
    QComboBox* backend_combo_{};
    QLabel* guidance_{};
    QLabel* size_label_{};
    QLabel* status_{};
    QProgressBar* progress_{};
    QPushButton* download_button_{};
    QPushButton* import_button_{};
    QPushButton* close_button_{};
    QPushButton* restart_button_{};
    QProcess* installer_{};
    std::unique_ptr<LLMDownloader> downloader_;
    std::jthread worker_;
    std::atomic<bool> cancel_requested_{false};
    bool busy_{false};
    bool installing_{false};
    bool close_requested_{false};
    bool ready_{false};
    bool restart_requested_{false};
    bool runtime_lock_released_{false};
    QString installer_output_;
    std::filesystem::path staging_directory_;
    bool queued_{false};
};
