#pragma once

#include <QCoreApplication>
#include <QDialog>

#include <memory>

class FolderStructurePluginManager;
class StoragePluginManager;
class QTabWidget;

/**
 * @brief Hosts the existing folder-structure and storage plugin managers in tabs.
 */
class PluginsDialog : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(PluginsDialog)

public:
    /**
     * @brief Constructs the shared plugin management dialog.
     * @param folder_structure_manager Manager for signed folder-structure plugins.
     * @param storage_manager Manager for optional storage-provider plugins.
     * @param parent Optional parent widget.
     */
    PluginsDialog(std::shared_ptr<FolderStructurePluginManager> folder_structure_manager,
                  std::shared_ptr<StoragePluginManager> storage_manager,
                  QWidget* parent = nullptr);

private:
    /**
     * @brief Embeds an existing manager view and forwards its close action.
     * @param page Manager dialog to embed without changing its layout.
     * @param label Translated tab caption.
     */
    void add_plugin_tab(QDialog* page, const QString& label);

    QTabWidget* tabs_{nullptr};
};
