#pragma once
#include "BackendSetupDialog.hpp"
#include "BackendMaintenance.hpp"
#include <QDialog>
#include <thread>

class QTreeWidget;
class QLabel;
class QPushButton;

/** @brief Manages optional Light backends without modifying loaded runtime libraries. */
class BackendManagementDialog : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(BackendManagementDialog)
public:
    /** @brief Creates the backend inventory and hardware controls.
     * @param options Release, storage and optional injected hardware support.
     * @param parent Owning window.
     */
    explicit BackendManagementDialog(BackendSetupDialog::Options options, QWidget* parent = nullptr);
    /** @brief Joins hardware detection before destroying the dialog. */
    ~BackendManagementDialog() override;
    /** @brief Reports an explicit request to restart after management. */
    bool restart_requested() const { return restart_requested_; }
protected:
    /** @brief Preserves queued changes when deferring restart. */
    void reject() override;
private:
    /** @brief Builds standard Qt controls and restart actions. */
    void setup_ui();
    /** @brief Detects hardware off the UI thread and refreshes the inventory. */
    void recheck_hardware();
    /** @brief Lists installed, supported and pending backends. */
    void refresh();
    /** @brief Updates actions for the selected backend and CPU dependency. */
    void update_actions();
    /** @brief Updates removal actions while enforcing CPU fallback dependencies. */
    void update_removal_actions();
    /** @brief Opens shared guided download/offline setup for the selected backend. */
    void install_selected();
    /** @brief Confirms and queues removal.
     * @param all Whether every backend should be removed.
     */
    void remove_selected(bool all);
    /** @brief Returns the selected backend identifier. */
    QString selected_backend() const;
    BackendSetupDialog::Options options_;
    BackendPackCatalog catalog_;
    BackendMaintenance maintenance_;
    BackendHardwareSupport hardware_;
    QTreeWidget* inventory_{};
    QLabel* status_{};
    QPushButton* install_{};
    QPushButton* remove_{};
    QPushButton* remove_all_{};
    QPushButton* recheck_{};
    QPushButton* cancel_pending_{};
    QPushButton* restart_{};
    QPushButton* close_{};
    std::jthread probe_;
    bool detecting_{false};
    bool restart_requested_{false};
};
