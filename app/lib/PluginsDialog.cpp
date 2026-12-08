#include "PluginsDialog.hpp"

#include "FolderStructurePluginDialog.hpp"
#include "StoragePluginDialog.hpp"

#include <QTabWidget>
#include <QVBoxLayout>

#include <utility>

namespace {
constexpr int kInitialDialogWidth = 640;
constexpr int kInitialDialogHeight = 420;
} // namespace

PluginsDialog::PluginsDialog(std::shared_ptr<FolderStructurePluginManager> folder_structure_manager,
                             std::shared_ptr<StoragePluginManager> storage_manager,
                             QWidget* parent)
    : QDialog(parent), tabs_(new QTabWidget(this))
{
    setWindowTitle(tr("Manage plugins"));
    resize(kInitialDialogWidth, kInitialDialogHeight);

    add_plugin_tab(new FolderStructurePluginDialog(std::move(folder_structure_manager), tabs_),
                   tr("Folder structure plugins"));
    add_plugin_tab(new StoragePluginDialog(std::move(storage_manager), tabs_),
                   tr("Storage plugins"));

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs_);
}

void PluginsDialog::add_plugin_tab(QDialog* page, const QString& label)
{
    page->setWindowFlags(Qt::Widget);
    connect(page, &QDialog::finished, this, &QDialog::done);
    tabs_->addTab(page, label);
}
