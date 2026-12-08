#include "BackendManagementDialog.hpp"
#include "AppIconResources.hpp"
#include "BackendHardwarePolicy.hpp"
#include "DialogUtils.hpp"
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace {
QString setup_text(const char* text) { return QCoreApplication::translate("BackendSetupDialog", text); }
QString backend_label(const QString& id)
{
    if (id == "cpu") return setup_text("CPU only");
    if (id == "metal") return QStringLiteral("Metal");
    return id == "cuda" ? QStringLiteral("CUDA (NVIDIA)") : QStringLiteral("Vulkan");
}
}

BackendManagementDialog::BackendManagementDialog(BackendSetupDialog::Options options, QWidget* parent)
    : QDialog(parent), options_(std::move(options)), catalog_(options_.application_directory, options_.download_base_url),
      maintenance_(options_.application_directory, options_.runtime_directory)
{
    options_.runtime_directory = maintenance_.runtime_directory();
    setup_ui();
    if (options_.hardware) { hardware_ = *options_.hardware; refresh(); }
    else recheck_hardware();
}

BackendManagementDialog::~BackendManagementDialog() { if (probe_.joinable()) probe_.join(); }

void BackendManagementDialog::setup_ui()
{
    setWindowTitle(tr("Manage local backends..."));
    setWindowIcon(AppIconResources::build_window_icon());
    constexpr int kMinimumWidth = 660;
    setMinimumWidth(kMinimumWidth);
    auto* layout = new QVBoxLayout(this);
    auto* guidance = new QLabel(tr("Changes take effect after restart. Model files are kept. CPU fallback is required while GPU backends are installed."), this);
    guidance->setWordWrap(true);
    layout->addWidget(guidance);
    inventory_ = new QTreeWidget(this);
    inventory_->setObjectName("backendInventory");
    inventory_->setRootIsDecorated(false);
    inventory_->setHeaderLabels({tr("Backend"), tr("Status"), tr("This computer")});
    inventory_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    inventory_->header()->setStretchLastSection(true);
    layout->addWidget(inventory_);
    auto* actions = new QDialogButtonBox(this);
    install_ = actions->addButton(tr("Install..."), QDialogButtonBox::ActionRole);
    install_->setObjectName("backendManageInstall");
    remove_ = actions->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
    remove_->setObjectName("backendManageRemove");
    remove_all_ = actions->addButton(tr("Remove all"), QDialogButtonBox::ActionRole);
    remove_all_->setObjectName("backendManageRemoveAll");
    recheck_ = actions->addButton(tr("Recheck hardware"), QDialogButtonBox::ActionRole);
    recheck_->setObjectName("backendRecheckHardware");
    layout->addWidget(actions);
    status_ = new QLabel(this);
    status_->setObjectName("backendManagementStatus");
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    close_ = buttons->button(QDialogButtonBox::Close);
    cancel_pending_ = buttons->addButton(tr("Cancel pending changes"), QDialogButtonBox::ActionRole);
    cancel_pending_->setObjectName("backendCancelPending");
    restart_ = buttons->addButton(setup_text("Restart AI File Sorter"), QDialogButtonBox::AcceptRole);
    restart_->setObjectName("backendManagementRestart");
    layout->addWidget(buttons);
    connect(inventory_, &QTreeWidget::currentItemChanged, this, [this] { update_actions(); });
    connect(install_, &QPushButton::clicked, this, &BackendManagementDialog::install_selected);
    connect(remove_, &QPushButton::clicked, this, [this] { remove_selected(false); });
    connect(remove_all_, &QPushButton::clicked, this, [this] { remove_selected(true); });
    connect(recheck_, &QPushButton::clicked, this, &BackendManagementDialog::recheck_hardware);
    connect(cancel_pending_, &QPushButton::clicked, this, [this] {
        try { maintenance_.cancel_pending(); refresh(); }
        catch (const std::exception& error) { DialogUtils::show_error_dialog(this, error.what()); }
    });
    connect(restart_, &QPushButton::clicked, this, [this] { restart_requested_ = true; accept(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &BackendManagementDialog::reject);
}

void BackendManagementDialog::recheck_hardware()
{
    if (detecting_) return;
    detecting_ = true;
    status_->setText(setup_text("Checking system compatibility..."));
    update_actions();
    if (probe_.joinable()) probe_.join();
    const QPointer<BackendManagementDialog> self(this);
    probe_ = std::jthread([self] {
        const auto support = detect_backend_hardware();
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, support] {
            if (!self) return;
            self->hardware_ = support;
            self->detecting_ = false;
            self->refresh();
        }, Qt::QueuedConnection);
    });
}

QString BackendManagementDialog::selected_backend() const
{
    const auto* item = inventory_->currentItem();
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

void BackendManagementDialog::refresh()
{
    const auto selection = selected_backend();
    const auto supported = BackendHardwarePolicy::supported(catalog_, hardware_);
    const QSignalBlocker block(inventory_);
    inventory_->clear();
    try {
        for (const auto& id : catalog_.backend_ids()) {
            QString state = maintenance_.installed(id) ? tr("Installed") : tr("Not installed");
            const auto pending = maintenance_.pending(id);
            if (pending == BackendMaintenance::Pending::Install) state = tr("Installation pending");
            if (pending == BackendMaintenance::Pending::Remove) state = tr("Removal pending");
            auto* item = new QTreeWidgetItem(inventory_, {backend_label(id), state,
                supported.contains(id) ? tr("Supported") : tr("Not supported on this computer")});
            item->setData(0, Qt::UserRole, id);
            if (id == selection || (selection.isEmpty() && id == supported.value(0))) inventory_->setCurrentItem(item);
        }
        status_->setText(maintenance_.has_pending() ? setup_text("Backend changes are ready. Restart AI File Sorter to apply them.") : QString());
    } catch (const std::exception& error) { status_->setText(QString::fromUtf8(error.what())); }
    update_actions();
}

void BackendManagementDialog::update_actions()
{
    const auto id = selected_backend();
    const bool any_pending = maintenance_.has_pending();
    restart_->setVisible(any_pending);
    cancel_pending_->setVisible(any_pending);
    close_->setText(any_pending ? setup_text("Restart later") : QCoreApplication::translate("QPlatformTheme", "Close"));
    recheck_->setEnabled(!detecting_);
    inventory_->setEnabled(!detecting_);
    install_->setEnabled(!detecting_ && !id.isEmpty() && BackendHardwarePolicy::supported(catalog_, hardware_).contains(id));
    install_->setText(!id.isEmpty() && maintenance_.installed(id) ? tr("Reinstall...") : tr("Install..."));
    update_removal_actions();
}

void BackendManagementDialog::update_removal_actions()
{
    remove_->setEnabled(false);
    remove_all_->setEnabled(false);
    if (detecting_) return;
    try {
        const auto id = selected_backend();
        const auto backends = catalog_.backend_ids();
        const bool gpu = std::any_of(backends.begin(), backends.end(), [&](const auto& backend) {
            return backend != "cpu" && maintenance_.installed_after_restart(backend);
        });
        const bool selected = !id.isEmpty() && maintenance_.installed_after_restart(id);
        remove_->setEnabled(selected && (id != "cpu" || !gpu));
        remove_all_->setEnabled(gpu || maintenance_.installed_after_restart("cpu"));
    } catch (const std::exception&) { install_->setEnabled(false); }
}

void BackendManagementDialog::install_selected()
{
    if (detecting_ || selected_backend().isEmpty()) return;
    try {
        auto options = options_;
        options.hardware = hardware_;
        options.preferred_backend = selected_backend();
        options.force_reinstall = true;
        options.defer_installation = true;
        BackendSetupDialog setup(std::move(options), this);
        setup.exec();
        refresh();
        if (setup.restart_requested()) { restart_requested_ = true; accept(); }
    } catch (const std::exception& error) { DialogUtils::show_error_dialog(this, error.what()); }
}

void BackendManagementDialog::remove_selected(bool all)
{
    const auto id = all ? QStringLiteral("all") : selected_backend();
    if (id.isEmpty()) return;
    const auto label = all ? tr("Remove all") : backend_label(id);
    if (QMessageBox::question(this, windowTitle(), all ? tr("Remove all backends?") : tr("Remove %1?").arg(label), QMessageBox::Yes | QMessageBox::No,
                             QMessageBox::No) != QMessageBox::Yes) return;
    try { maintenance_.schedule_remove(id); refresh(); }
    catch (const std::exception& error) { DialogUtils::show_error_dialog(this, error.what()); }
}

void BackendManagementDialog::reject() { QDialog::reject(); }
