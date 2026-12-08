#include "StoragePluginDialog.hpp"

#include "PluginBuildConfig.hpp"
#include "PluginPurchaseButton.hpp"
#include "StoragePluginManager.hpp"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QThread>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include <thread>

StoragePluginDialog::StoragePluginDialog(std::shared_ptr<StoragePluginManager> plugin_manager,
                                         QWidget* parent)
    : QDialog(parent),
      plugin_manager_(std::move(plugin_manager))
{
    setWindowTitle(tr("Manage Storage Plugins"));
    resize(620, 380);

    auto* layout = new QVBoxLayout(this);

    auto* intro = new QLabel(
        tr("Install optional storage plugins to enable compatibility support for cloud-backed folders."),
        this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    plugin_list_ = new QTreeWidget(this);
    plugin_list_->setColumnCount(2);
    plugin_list_->setHeaderLabels({tr("Plugin"), tr("Action")});
    plugin_list_->setRootIsDecorated(false);
    plugin_list_->setUniformRowHeights(true);
    plugin_list_->setSelectionMode(QAbstractItemView::SingleSelection);
    plugin_list_->header()->setStretchLastSection(false);
    plugin_list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    plugin_list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layout->addWidget(plugin_list_, 1);

    description_label_ = new QLabel(this);
    description_label_->setTextFormat(Qt::PlainText);
    description_label_->setWordWrap(true);
    description_label_->setMinimumHeight(72);
    obtain_button_ = new PluginPurchaseButton(this);
    obtain_button_->setObjectName(QStringLiteral("obtainStoragePlugin"));
    auto* description_row = new QHBoxLayout();
    description_row->addWidget(description_label_, 1);
    description_row->addWidget(obtain_button_, 0, Qt::AlignTop);
    layout->addLayout(description_row);

    auto* button_row = new QDialogButtonBox(QDialogButtonBox::Close, this);
    check_updates_button_ = button_row->addButton(tr("Check for updates"), QDialogButtonBox::ActionRole);
    import_button_ = button_row->addButton(tr("Install from File…"), QDialogButtonBox::ActionRole);
    install_button_ = button_row->addButton(tr("Install"), QDialogButtonBox::ActionRole);
    activate_button_ = button_row->addButton(tr("Activate License..."), QDialogButtonBox::ActionRole);
    activate_button_->setObjectName(QStringLiteral("activateStoragePluginLicense"));
    uninstall_button_ = button_row->addButton(tr("Uninstall"), QDialogButtonBox::ActionRole);
    check_updates_button_->setVisible(PluginBuildConfig::remote_catalogs_enabled());
    button_row->setCenterButtons(true);
    layout->addWidget(button_row);

    connect(button_row, &QDialogButtonBox::rejected, this, &QDialog::accept);
    connect(plugin_list_, &QTreeWidget::currentItemChanged, this, [this]() {
        update_selection_state();
    });
    connect(check_updates_button_, &QPushButton::clicked, this, [this]() {
        start_catalog_refresh(true);
    });
    connect(import_button_, &QPushButton::clicked, this, [this]() {
        import_plugin_archive();
    });
    connect(install_button_, &QPushButton::clicked, this, [this]() {
        install_selected_plugin();
    });
    connect(activate_button_, &QPushButton::clicked, this, [this]() {
        activate_selected_plugin_license();
    });
    connect(uninstall_button_, &QPushButton::clicked, this, [this]() {
        uninstall_selected_plugin();
    });

    populate_plugins();
    update_selection_state();
    if (PluginBuildConfig::remote_catalogs_enabled()) {
        start_catalog_refresh(false);
    }
}

void StoragePluginDialog::populate_plugins()
{
    if (!plugin_manager_ || !plugin_list_) {
        return;
    }

    const std::string current_plugin_id = selected_plugin_id();
    const QSignalBlocker blocker(plugin_list_);
    plugin_list_->clear();
    for (const auto& plugin : plugin_manager_->available_plugins()) {
        const bool installed = plugin_manager_->is_installed(plugin.id);
        const bool supported = plugin_manager_->supports_plugin(plugin.id);
        const bool can_update = plugin_manager_->can_update(plugin.id);
        QString label = QString::fromStdString(plugin.name);
        if (installed) {
            label += tr(" (Installed)");
        }

        auto* item = new QTreeWidgetItem(plugin_list_);
        item->setText(0, label);
        item->setData(0, Qt::UserRole, QString::fromStdString(plugin.id));

        if (installed && supported && can_update) {
            auto* button = new QPushButton(tr("Update"), plugin_list_);
            button->setEnabled(plugin_manager_->has_required_entitlement(plugin));
            connect(button, &QPushButton::clicked, this, [this, item, plugin_id = plugin.id]() {
                if (plugin_list_) {
                    plugin_list_->setCurrentItem(item);
                }
                update_selected_plugin(plugin_id);
            });

            auto* button_host = new QWidget(plugin_list_);
            auto* row_layout = new QHBoxLayout(button_host);
            row_layout->setContentsMargins(0, 0, 0, 0);
            row_layout->addStretch(1);
            row_layout->addWidget(button);
            row_layout->addStretch(1);
            plugin_list_->setItemWidget(item, 1, button_host);
        }
    }

    if (!current_plugin_id.empty()) {
        for (int row = 0; row < plugin_list_->topLevelItemCount(); ++row) {
            auto* item = plugin_list_->topLevelItem(row);
            if (item && item->data(0, Qt::UserRole).toString().toStdString() == current_plugin_id) {
                plugin_list_->setCurrentItem(item);
                break;
            }
        }
    }

    if (plugin_list_->topLevelItemCount() > 0 && !plugin_list_->currentItem()) {
        plugin_list_->setCurrentItem(plugin_list_->topLevelItem(0));
    }
}

void StoragePluginDialog::update_selection_state()
{
    const bool busy = refresh_in_progress_.load() || activation_in_progress_;
    plugin_list_->setEnabled(!busy);
    check_updates_button_->setEnabled(!busy && plugin_manager_ && plugin_manager_->can_check_for_updates());
    import_button_->setEnabled(!busy && plugin_manager_);
    install_button_->setEnabled(false);
    activate_button_->setEnabled(false);
    activate_button_->hide();
    obtain_button_->set_plugin_page({}, false, true);
    uninstall_button_->setEnabled(false);

    auto* current = plugin_list_->currentItem();
    if (!plugin_manager_ || !current) {
        description_label_->clear();
        return;
    }

    const std::string plugin_id = current->data(0, Qt::UserRole).toString().toStdString();
    const auto plugin = plugin_manager_->find_plugin(plugin_id);
    if (!plugin.has_value()) {
        description_label_->setText(tr("Unknown plugin."));
        return;
    }

    update_selected_plugin(*plugin, busy);
}

void StoragePluginDialog::update_selected_plugin(const StoragePluginManifest& plugin, bool busy)
{
    const bool installed = plugin_manager_->is_installed(plugin.id);
    const bool supported = plugin_manager_->supports_plugin(plugin.id);
    const bool entitled = plugin_manager_->has_required_entitlement(plugin);
    update_plugin_description(plugin, entitled, supported, installed && plugin_manager_->can_update(plugin.id));

    const bool can_activate = PluginBuildConfig::commercial_plugin_actions_enabled() && supported &&
                              plugin.requires_entitlement() && !plugin.product_id.empty() && !entitled;
    activate_button_->setVisible(can_activate);
    activate_button_->setEnabled(can_activate && !busy);
    const bool show_read_more = plugin.requires_entitlement() ? entitled : installed;
    obtain_button_->set_plugin_page(QString::fromStdString(plugin.purchase_url), show_read_more, busy);
    install_button_->setEnabled(!busy && !installed && supported && entitled);
    uninstall_button_->setEnabled(!busy && installed);
}

void StoragePluginDialog::update_plugin_description(const StoragePluginManifest& plugin, bool entitled,
                                                   bool supported, bool update_available)
{
    QString description = QString::fromStdString(plugin.description);
    if (plugin.requires_entitlement()) {
        QString license_status = entitled ? tr("Active") : tr("Activation needed");
        if (activation_in_progress_) {
            license_status = tr("Activating license...");
        }
        description += QStringLiteral("\n\n") + tr("License: %1").arg(license_status);
    }
    if (!supported) {
        description +=
            QStringLiteral("\n\n") +
            tr("This plugin entry point is not supported by this version of the app.");
    } else if (update_available) {
        description +=
            QStringLiteral("\n\n") +
            tr("A newer or refreshed package can be installed from the configured plugin source.");
    }
    description_label_->setText(description);

}

void StoragePluginDialog::start_catalog_refresh(bool interactive)
{
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        return;
    }

    if (!plugin_manager_ || activation_in_progress_ || refresh_in_progress_.exchange(true)) {
        return;
    }

    update_selection_state();

    auto manager = plugin_manager_;
    QPointer<StoragePluginDialog> self(this);
    std::thread([manager, self, interactive]() {
        std::string error;
        const bool success = manager->refresh_remote_catalog(&error);
        if (!self) {
            return;
        }

        QMetaObject::invokeMethod(
            self,
            [self, success, error = std::move(error), interactive]() mutable {
                if (!self) {
                    return;
                }
                self->finish_catalog_refresh(success, error, interactive);
            },
            Qt::QueuedConnection);
    }).detach();
}

void StoragePluginDialog::finish_catalog_refresh(bool success,
                                                 const std::string& error,
                                                 bool interactive)
{
    refresh_in_progress_ = false;
    if (!success) {
        update_selection_state();
        if (interactive) {
            QMessageBox::warning(this,
                                 tr("Update check failed"),
                                 error.empty()
                                     ? tr("Failed to check for storage plugin updates.")
                                     : QString::fromStdString(error));
        }
        return;
    }

    populate_plugins();
    update_selection_state();
}

void StoragePluginDialog::import_plugin_archive()
{
    const QString archive_path = QFileDialog::getOpenFileName(
        this,
        tr("Install Storage Plugin"),
        QString(),
        tr("AI File Sorter plugins (*.aifsplugin *.zip);;All files (*)"));
    if (archive_path.isEmpty()) {
        return;
    }

    std::string installed_plugin_id;
    std::string error;
    if (!plugin_manager_ ||
        !plugin_manager_->install_from_archive(archive_path.toStdString(), &installed_plugin_id, &error)) {
        QMessageBox::warning(this,
                             tr("Install failed"),
                             error.empty()
                                 ? tr("Failed to install plugin archive.")
                                 : QString::fromStdString(error));
        return;
    }

    populate_plugins();
    if (!installed_plugin_id.empty() && plugin_list_) {
        for (int row = 0; row < plugin_list_->topLevelItemCount(); ++row) {
            auto* item = plugin_list_->topLevelItem(row);
            if (item && item->data(0, Qt::UserRole).toString().toStdString() == installed_plugin_id) {
                plugin_list_->setCurrentItem(item);
                break;
            }
        }
    }
    update_selection_state();
}

void StoragePluginDialog::install_selected_plugin()
{
    const std::string plugin_id = selected_plugin_id();
    if (plugin_id.empty()) {
        return;
    }

    std::string error;
    if (!plugin_manager_ || !plugin_manager_->install(plugin_id, &error)) {
        QMessageBox::warning(this,
                             tr("Install failed"),
                             error.empty() ? tr("Failed to install plugin.") : QString::fromStdString(error));
        return;
    }

    populate_plugins();
    update_selection_state();
}

void StoragePluginDialog::activate_selected_plugin_license()
{
    if (!activate_button_->isEnabled()) {
        return;
    }
    const auto plugin = plugin_manager_->find_plugin(selected_plugin_id());
    if (!plugin || plugin_manager_->has_required_entitlement(*plugin)) {
        update_selection_state();
        return;
    }

    bool accepted = false;
    const QString license_key = QInputDialog::getText(
        this, tr("Activate Plugin License"),
        tr("Paste the license key for %1:").arg(QString::fromStdString(plugin->name)),
        QLineEdit::Normal, QString(), &accepted).trimmed();
    if (!accepted || license_key.isEmpty()) {
        return;
    }

    activation_in_progress_ = true;
    update_selection_state();

    auto result = std::make_shared<PluginLicenseActivationResult>();
    auto* worker = QThread::create([manager = plugin_manager_, manifest = *plugin, key = license_key.toStdString(),
                                    result]() {
        *result = manager->activate_license(manifest, key);
    });
    connect(worker, &QThread::finished, this, [this, result]() {
        finish_license_activation(result->activated, result->message);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

void StoragePluginDialog::finish_license_activation(bool success, const std::string& error)
{
    activation_in_progress_ = false;
    populate_plugins();
    update_selection_state();
    if (!success) {
        QMessageBox warning(QMessageBox::Warning, tr("Activation failed"),
                            error.empty() ? tr("Failed to activate the plugin license.")
                                          : QString::fromStdString(error),
                            QMessageBox::Ok, this);
        warning.setTextFormat(Qt::PlainText);
        warning.exec();
    }
}

void StoragePluginDialog::update_selected_plugin(const std::string& plugin_id)
{
    if (plugin_id.empty()) {
        return;
    }

    std::string error;
    if (!plugin_manager_ || !plugin_manager_->update(plugin_id, &error)) {
        QMessageBox::warning(this,
                             tr("Update failed"),
                             error.empty() ? tr("Failed to update plugin.") : QString::fromStdString(error));
        return;
    }

    populate_plugins();
    update_selection_state();
}

void StoragePluginDialog::uninstall_selected_plugin()
{
    const std::string plugin_id = selected_plugin_id();
    if (plugin_id.empty()) {
        return;
    }

    std::string error;
    if (!plugin_manager_ || !plugin_manager_->uninstall(plugin_id, &error)) {
        QMessageBox::warning(this,
                             tr("Uninstall failed"),
                             error.empty() ? tr("Failed to uninstall plugin.") : QString::fromStdString(error));
        return;
    }

    populate_plugins();
    update_selection_state();
}

std::string StoragePluginDialog::selected_plugin_id() const
{
    if (!plugin_list_ || !plugin_list_->currentItem()) {
        return {};
    }
    return plugin_list_->currentItem()->data(0, Qt::UserRole).toString().toStdString();
}
