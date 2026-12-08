#pragma once

#include <QCoreApplication>
#include <QDialog>

#include <atomic>
#include <memory>
#include <string>

class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QPushButton;
class PluginPurchaseButton;

class StoragePluginManager;
struct StoragePluginManifest;

/**
 * @brief Simple plugin installer dialog for optional storage-provider packages.
 */
class StoragePluginDialog : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(StoragePluginDialog)

public:
    /**
     * @brief Constructs the storage-plugin dialog.
     * @param plugin_manager Shared plugin manager used to query, install, update, and uninstall plugins.
     * @param parent Parent widget for the dialog.
     */
    explicit StoragePluginDialog(std::shared_ptr<StoragePluginManager> plugin_manager,
                                 QWidget* parent = nullptr);

private:
    /**
     * @brief Rebuilds the plugin list from the current manager state.
     */
    void populate_plugins();
    /**
     * @brief Updates button enabled state and the description panel for the current selection.
     */
    void update_selection_state();
    /**
     * @brief Updates the selected plugin's details and available actions.
     * @param plugin Verified or catalog-provided metadata for the current selection.
     * @param busy True while refreshing metadata or activating a license.
     */
    void update_selected_plugin(const StoragePluginManifest& plugin, bool busy);
    /**
     * @brief Formats the current plugin's description and status messages.
     * @param plugin Metadata whose description should be shown.
     * @param entitled True when the plugin's license requirements are satisfied.
     * @param supported True when the plugin can run in this app.
     * @param update_available True when an installed plugin has an available update.
     */
    void update_plugin_description(const StoragePluginManifest& plugin, bool entitled,
                                   bool supported, bool update_available);
    /**
     * @brief Starts a background remote-catalog refresh.
     * @param interactive True when the refresh was triggered explicitly by the user.
     */
    void start_catalog_refresh(bool interactive);
    /**
     * @brief Applies the result of a completed background refresh on the UI thread.
     * @param success True when the refresh succeeded.
     * @param error Optional user-facing error description from the refresh attempt.
     * @param interactive True when the refresh was triggered explicitly by the user.
     */
    void finish_catalog_refresh(bool success, const std::string& error, bool interactive);
    /**
     * @brief Updates the currently selected plugin from the configured source.
     * @param plugin_id Plugin identifier to update.
     */
    void update_selected_plugin(const std::string& plugin_id);
    /**
     * @brief Imports and installs a plugin archive chosen by the user.
     */
    void import_plugin_archive();
    /**
     * @brief Installs the currently selected plugin.
     */
    void install_selected_plugin();
    /**
     * @brief Prompts for a license key and starts activation for the selected plugin.
     */
    void activate_selected_plugin_license();
    /**
     * @brief Refreshes license state and reports a failed activation on the UI thread.
     * @param success True when the selected plugin was unlocked.
     * @param error Optional user-facing failure description.
     */
    void finish_license_activation(bool success, const std::string& error);
    /**
     * @brief Uninstalls the currently selected plugin.
     */
    void uninstall_selected_plugin();
    /**
     * @brief Returns the id of the currently selected plugin.
     * @return Empty string when no plugin is selected.
     */
    std::string selected_plugin_id() const;

    std::shared_ptr<StoragePluginManager> plugin_manager_;
    QTreeWidget* plugin_list_{nullptr};
    QLabel* description_label_{nullptr};
    QPushButton* check_updates_button_{nullptr};
    QPushButton* import_button_{nullptr};
    QPushButton* install_button_{nullptr};
    QPushButton* activate_button_{nullptr};
    PluginPurchaseButton* obtain_button_{nullptr};
    QPushButton* uninstall_button_{nullptr};
    std::atomic<bool> refresh_in_progress_{false};
    bool activation_in_progress_{false};
};
