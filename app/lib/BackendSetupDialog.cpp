#include "BackendSetupDialog.hpp"
#include "AppIconResources.hpp"
#include "DownloadProgressStyle.hpp"
#include "LLMDownloader.hpp"
#include "Logger.hpp"
#include "Utils.hpp"
#include "WindowsGgmlRuntime.hpp"
#include "BackendInstallPaths.hpp"
#include "BackendMaintenance.hpp"
#include "BackendArchiveInstaller.hpp"
#include "BackendHardwarePolicy.hpp"
#include "LocalBackendRuntime.hpp"
#include "UnixGgmlRuntime.hpp"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLabel>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
constexpr int kProgressMaximum = 100;
QString model_text(const char* text)
{
    return QCoreApplication::translate("LLMSelectionDialog", text);
}

QString backend_name(const QString& id)
{
    if (id == "cuda") return QStringLiteral("CUDA (NVIDIA)");
    if (id == "vulkan") return QStringLiteral("Vulkan");
    if (id == "metal") return QStringLiteral("Metal");
    return QCoreApplication::translate("BackendSetupDialog", "CPU only");
}

int backend_preference(const QString& id)
{
    if (id == "cuda") return 0;
    if (id == "metal") return 0;
    if (id == "vulkan") return 1;
    return 2;
}

bool runtime_matches(const std::filesystem::path& directory, const std::filesystem::path& manifest)
{
#ifdef _WIN32
    if (!std::filesystem::exists(directory / "llama.dll")) return false;
    return WindowsGgmlRuntime::matches_manifest(directory, manifest);
#else
    return BackendPackCatalog::matches_runtime(directory, manifest);
#endif
}
} // namespace

BackendSetupDialog::BackendSetupDialog(Options options, QWidget* parent)
    : QDialog(parent), options_(std::move(options)),
      catalog_(options_.application_directory, options_.download_base_url)
{
    if (options_.runtime_directory.empty()) options_.runtime_directory = BackendInstallPaths::root(options_.application_directory);
#ifdef __APPLE__
    options_.defer_installation = true;
#endif
#ifdef AI_FILE_SORTER_LIGHT
    options_.defer_installation |= LocalBackendRuntime::available();
#endif
    setup_ui();
    if (options_.hardware) {
        apply_hardware(*options_.hardware);
        return;
    }
    set_busy(true);
    status_->setText(tr("Checking system compatibility..."));
    worker_ = std::jthread([this] {
        const auto support = detect_backend_hardware();
        post([support](auto& dialog) { dialog.apply_hardware(support); });
    });
}

BackendSetupDialog::~BackendSetupDialog()
{
    cancel_requested_ = true;
    if (downloader_) downloader_->cancel_download();
    if (worker_.joinable()) worker_.join();
    if (downloader_) downloader_->cancel_download();
    downloader_.reset();
    if (installer_->state() != QProcess::NotRunning) installer_->waitForFinished(-1);
    const auto error = restore_runtime_lock();
    if (!error.isEmpty()) {
        if (auto logger = Logger::get_logger("core_logger")) logger->warn("{}", error.toStdString());
    }
}

void BackendSetupDialog::post(std::function<void(BackendSetupDialog&)> action)
{
    const QPointer<BackendSetupDialog> self(this);
    QMetaObject::invokeMethod(this, [self, action = std::move(action)] {
        if (self) action(*self);
    }, Qt::QueuedConnection);
}

void BackendSetupDialog::setup_ui()
{
    setWindowTitle(tr("Local model backends"));
    setWindowIcon(AppIconResources::build_window_icon());
    setModal(true);
    constexpr int kMinimumDialogWidth = 580;
    setMinimumWidth(kMinimumDialogWidth);
    auto* layout = new QVBoxLayout(this);
    auto* introduction = new QLabel(tr("Install a backend to run local text and image models on this computer. Model files are downloaded separately."), this);
    introduction->setWordWrap(true);
    layout->addWidget(introduction);
    backend_combo_ = new QComboBox(this);
    backend_combo_->setObjectName(QStringLiteral("backendPackCombo"));
    layout->addWidget(backend_combo_);
    guidance_ = new QLabel(this);
    guidance_->setWordWrap(true);
    layout->addWidget(guidance_);
    size_label_ = new QLabel(this);
    layout->addWidget(size_label_);
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("backendDownloadProgress"));
    DownloadProgressStyle::configure(progress_);
    layout->addWidget(progress_);
    progress_->hide();
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("backendSetupStatus"));
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    download_button_ = buttons->addButton(tr("Download and install"), QDialogButtonBox::ActionRole);
    download_button_->setObjectName(QStringLiteral("backendDownloadButton"));
    import_button_ = buttons->addButton(tr("Install from ZIP..."), QDialogButtonBox::ActionRole);
    import_button_->setObjectName(QStringLiteral("backendImportButton"));
    close_button_ = buttons->button(QDialogButtonBox::Close);
    close_button_->setObjectName(QStringLiteral("backendRestartLaterButton"));
    restart_button_ = buttons->addButton(tr("Restart AI File Sorter"), QDialogButtonBox::AcceptRole);
    restart_button_->setObjectName(QStringLiteral("backendRestartButton"));
    restart_button_->hide();
    layout->addWidget(buttons);
    installer_ = new QProcess(this);
    installer_->setProcessChannelMode(QProcess::MergedChannels);
#ifdef _WIN32
    installer_->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    connect(backend_combo_, &QComboBox::currentIndexChanged, this, &BackendSetupDialog::update_choice);
    connect(download_button_, &QPushButton::clicked, this, &BackendSetupDialog::start_download);
    connect(import_button_, &QPushButton::clicked, this, &BackendSetupDialog::install_from_zip);
    connect(buttons, &QDialogButtonBox::rejected, this, &BackendSetupDialog::reject);
    connect(restart_button_, &QPushButton::clicked, this, [this] {
        if (!ready_ || busy_) return;
        restart_requested_ = true;
        QDialog::accept();
    });
    connect(installer_, &QProcess::readyReadStandardOutput, this, [this] {
        installer_output_ += QString::fromLocal8Bit(installer_->readAllStandardOutput());
    });
    connect(installer_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        installer_finished(code);
    });
    connect(installer_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            installing_ = false;
            show_failure(installer_->errorString() + restore_runtime_lock());
        }
    });
}

void BackendSetupDialog::apply_hardware(BackendHardwareSupport support)
{
    try {
        BackendMaintenance(options_.application_directory, options_.runtime_directory)
            .observe_hardware(BackendHardwarePolicy::supported(catalog_, support).join(','), false);
    } catch (const std::exception& error) {
        if (auto logger = Logger::get_logger("core_logger")) logger->warn("Could not record backend setup hardware: {}", error.what());
    }
    supported_packs_.clear();
    for (const auto& pack : catalog_.packs()) {
        if (BackendHardwarePolicy::supports(pack, support)) {
            supported_packs_.push_back(pack);
        }
    }
    std::stable_sort(supported_packs_.begin(), supported_packs_.end(), [](const auto& left, const auto& right) {
        return backend_preference(left.id) < backend_preference(right.id);
    });
    {
        const QSignalBlocker block(backend_combo_);
        backend_combo_->clear();
        for (const auto& pack : supported_packs_) backend_combo_->addItem(backend_name(pack.id), pack.id);
        if (backend_combo_->count()) {
            backend_combo_->setItemText(0, backend_combo_->itemText(0) + " (" + model_text("Recommended") + ")");
        }
        const int preferred = backend_combo_->findData(options_.preferred_backend);
        if (preferred >= 0) backend_combo_->setCurrentIndex(preferred);
    }
    set_busy(false);
    update_choice();
}

const BackendPack& BackendSetupDialog::selected_pack() const
{
    return supported_packs_.at(static_cast<std::size_t>(backend_combo_->currentIndex()));
}

void BackendSetupDialog::update_choice()
{
    if (backend_combo_->currentIndex() < 0) return;
    const auto& pack = selected_pack();
    guidance_->setText(pack.id == "cpu" ? tr("Runs on the CPU. Smallest download.")
        : tr("Uses the selected GPU backend and includes a separate CPU backend for fallback."));
    size_label_->setText(tr("Installed size %1").arg(QString::fromStdString(Utils::format_size(pack.installed_bytes))));
    const auto runtime = BackendMaintenance::runtime_name(pack.id).toStdString();
    const auto cpu_directory = options_.runtime_directory / "lib/ggml/wocuda";
    const auto directory = options_.runtime_directory / "lib/ggml" / runtime;
    const auto manifest = BackendInstallPaths::manifest_path(options_.application_directory);
    const BackendMaintenance maintenance(options_.application_directory, options_.runtime_directory);
    try { queued_ = maintenance.pending(pack.id) == BackendMaintenance::Pending::Install; }
    catch (const std::exception& error) { show_failure(QString::fromUtf8(error.what())); return; }
    ready_ = queued_ || (!options_.force_reinstall && runtime_matches(cpu_directory, manifest) && runtime_matches(directory, manifest));
    status_->setText(queued_ ? tr("Backend changes are ready. Restart AI File Sorter to apply them.")
        : (ready_ ? tr("Backend installed. Restart AI File Sorter to use local models.") : model_text("Download required.")));
    update_completion_controls();
}

void BackendSetupDialog::update_completion_controls()
{
    const bool completed = ready_ && !busy_;
    restart_button_->setVisible(completed);
    restart_button_->setEnabled(completed);
    restart_button_->setDefault(completed);
    download_button_->setVisible(!ready_);
    import_button_->setVisible(!ready_);
    download_button_->setEnabled(!busy_ && !ready_);
    import_button_->setEnabled(!busy_ && !ready_);
    close_button_->setText(busy_ ? QCoreApplication::translate("QPlatformTheme", "Cancel")
        : (ready_ ? tr("Restart later") : QCoreApplication::translate("QPlatformTheme", "Close")));
}

void BackendSetupDialog::set_busy(bool busy)
{
    busy_ = busy;
    backend_combo_->setEnabled(!busy);
    close_button_->setEnabled(!installing_);
#ifdef __APPLE__
    close_button_->setEnabled(true);
#endif
    update_completion_controls();
}

void BackendSetupDialog::start_download()
{
    if (busy_) return;
    const QUrl url(selected_pack().download_url);
    const bool loopback = url.host() == "127.0.0.1" || url.host() == "localhost" || url.host() == "::1";
    if (!url.isValid() || (url.scheme() != "https" && !(url.scheme() == "http" && loopback))) {
        show_failure(tr("Use an HTTPS download source, or install a matching ZIP pack."));
        return;
    }
    cancel_requested_ = false;
    close_requested_ = false;
    set_busy(true);
    progress_->setRange(0, kProgressMaximum);
    progress_->setValue(0);
    progress_->show();
    status_->setText(model_text("Downloading…"));
    try {
        const auto destination = options_.cache_directory / catalog_.build_id().toStdString() / (selected_pack().id.toStdString() + ".zip");
        downloader_ = std::make_unique<LLMDownloader>(url.toString().toStdString(), Utils::path_to_utf8(destination));
        worker_ = std::jthread([this] { prepare_download(); });
    } catch (const std::exception& error) {
        show_failure(QString::fromUtf8(error.what()));
    }
}

void BackendSetupDialog::prepare_download()
{
    try {
        downloader_->init_if_needed(false);
        if (cancel_requested_) {
            post([](auto& dialog) { dialog.show_failure(model_text("Download cancelled.")); });
            return;
        }
        downloader_->start_download(
            [this](double fraction) {
                post([fraction](auto& dialog) { dialog.progress_->setValue(static_cast<int>(fraction * kProgressMaximum)); });
            },
            [this] {
                post([](auto& dialog) {
                    if (dialog.close_requested_) dialog.show_failure(model_text("Download cancelled."));
                    else dialog.install_archive(Utils::utf8_to_path(dialog.downloader_->get_download_destination()));
                });
            },
            [this](const std::string& text) {
                constexpr std::string_view kDownloadedPrefix = "Downloaded ";
                if (text.starts_with(kDownloadedPrefix)) {
                    const auto sizes = QString::fromStdString(text.substr(kDownloadedPrefix.size()));
                    post([sizes](auto& dialog) { dialog.size_label_->setText(tr("Downloaded %1").arg(sizes)); });
                }
            },
            [this](const std::string& error) {
                post([message = QString::fromStdString(error)](auto& dialog) { dialog.show_failure(message); });
            });
    } catch (const std::exception& error) {
        post([message = QString::fromUtf8(error.what())](auto& dialog) { dialog.show_failure(message); });
    }
}

void BackendSetupDialog::install_from_zip()
{
    const auto archive = QFileDialog::getOpenFileName(this, tr("Install from ZIP..."), {}, QStringLiteral("ZIP (*.zip)"));
    if (!archive.isEmpty()) install_archive(Utils::utf8_to_path(archive.toStdString()));
}

void BackendSetupDialog::install_archive(const std::filesystem::path& archive)
{
    cancel_requested_ = false;
    auto destination = options_.runtime_directory;
    if (options_.defer_installation) {
        try {
            staging_directory_ = BackendMaintenance(options_.application_directory, destination).create_staging_directory();
            destination = staging_directory_;
        } catch (const std::exception& error) { show_failure(QString::fromUtf8(error.what())); return; }
    }
#if defined(AI_FILE_SORTER_LIGHT)
    const auto own_directory = Utils::utf8_to_path(QCoreApplication::applicationDirPath().toStdString());
    if (!options_.defer_installation && options_.application_directory == own_directory) {
#ifdef _WIN32
        const bool unlocked = WindowsGgmlRuntime::unlock_for_installation();
#else
        const bool unlocked = UnixGgmlRuntime::unlock_for_installation();
#endif
        if (!unlocked) {
            show_failure(tr("Restart AI File Sorter before changing installed backends."));
            return;
        }
        runtime_lock_released_ = true;
    }
#endif
    installing_ = true;
    installer_output_.clear();
    set_busy(true);
    progress_->setRange(0, 0);
    progress_->show();
    status_->setText(tr("Verifying and installing..."));
#ifdef __APPLE__
    prepare_native_archive(archive, destination);
#elif defined(_WIN32)
    const auto script = options_.application_directory / "Install-LocalBackends.ps1";
    installer_->start(QStandardPaths::findExecutable(QStringLiteral("powershell.exe")),
        {"-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", QString::fromStdString(Utils::path_to_utf8(script)),
         "-Backend", selected_pack().id, "-Source", QString::fromStdString(Utils::path_to_utf8(archive)),
         "-InstallDirectory", QString::fromStdString(Utils::path_to_utf8(destination)),
         "-ManifestPath", QString::fromStdString(Utils::path_to_utf8(BackendInstallPaths::manifest_path(options_.application_directory))),
         "-AllowRunningProcessId", QString::number(QCoreApplication::applicationPid())});
#else
    installer_->start(QStandardPaths::findExecutable(QStringLiteral("python3")),
        {QString::fromStdString(Utils::path_to_utf8(options_.application_directory / "install_local_backends.py")),
         "--backend", selected_pack().id, "--source", QString::fromStdString(Utils::path_to_utf8(archive)),
         "--manifest", QString::fromStdString(Utils::path_to_utf8(BackendInstallPaths::manifest_path(options_.application_directory))),
         "--install-directory", QString::fromStdString(Utils::path_to_utf8(destination))});
#endif
}

void BackendSetupDialog::prepare_native_archive(const std::filesystem::path& archive, const std::filesystem::path& destination)
{
    const auto backend = selected_pack().id;
    worker_ = std::jthread([this, archive, destination, backend] {
        bool scheduling = false;
        try {
            BackendArchiveInstaller::prepare(archive, BackendInstallPaths::manifest_path(options_.application_directory),
                                            destination, backend, cancel_requested_);
            if (cancel_requested_) throw std::runtime_error("Backend installation cancelled.");
            scheduling = true;
            BackendMaintenance(options_.application_directory, options_.runtime_directory).schedule_install(backend, destination);
            post([](auto& dialog) { dialog.finish_installation(); });
        } catch (const std::exception& error) {
            if (!scheduling) {
                std::error_code cleanup_error;
                std::filesystem::remove_all(destination, cleanup_error);
            }
            const QString message = QString::fromUtf8(error.what());
            post([message](BackendSetupDialog& dialog) {
                dialog.installing_ = false;
                dialog.show_failure(message);
            });
        }
    });
}

QString BackendSetupDialog::restore_runtime_lock()
{
#if defined(AI_FILE_SORTER_LIGHT) && defined(_WIN32)
    if (runtime_lock_released_) {
        if (const auto error = WindowsGgmlRuntime::lock_installation(options_.runtime_directory)) {
            return QStringLiteral(" Cannot restore the runtime installation lock (Win32 error %1).").arg(error->code);
        }
        runtime_lock_released_ = false;
    }
#endif
#if defined(AI_FILE_SORTER_LIGHT) && (defined(__linux__) || defined(__APPLE__))
    if (runtime_lock_released_) {
        try { UnixGgmlRuntime::lock_installation(options_.runtime_directory); }
        catch (const std::exception& error) { return QString::fromUtf8(error.what()); }
        runtime_lock_released_ = false;
    }
#endif
    return {};
}

void BackendSetupDialog::installer_finished(int exit_code)
{
    const auto lock_error = restore_runtime_lock();
    installer_output_ += QString::fromLocal8Bit(installer_->readAllStandardOutput());
    if (exit_code != 0 || !lock_error.isEmpty()) {
        installing_ = false;
        show_failure(installer_output_.trimmed() + lock_error);
        return;
    }
    if (options_.defer_installation) {
        const auto backend = selected_pack().id;
        worker_ = std::jthread([this, backend] {
            try {
                BackendMaintenance(options_.application_directory, options_.runtime_directory)
                    .schedule_install(backend, staging_directory_);
                post([](auto& dialog) { dialog.finish_installation(); });
            } catch (const std::exception& error) {
                const QString message = QString::fromUtf8(error.what());
                post([message](BackendSetupDialog& dialog) {
                    dialog.installing_ = false;
                    dialog.show_failure(message);
                });
            }
        });
        return;
    }
    finish_installation();
}

void BackendSetupDialog::finish_installation()
{
    installing_ = false;
    options_.force_reinstall = false;
    set_busy(false);
    progress_->setRange(0, kProgressMaximum);
    progress_->setValue(kProgressMaximum);
    update_choice();
    if (close_requested_) QDialog::accept();
}

void BackendSetupDialog::show_failure(const QString& message)
{
    ready_ = false;
    set_busy(false);
    progress_->setRange(0, kProgressMaximum);
    progress_->hide();
    status_->setText(message);
    if (close_requested_) QDialog::reject();
}

void BackendSetupDialog::reject()
{
#ifdef __APPLE__
    if (installing_) {
        close_requested_ = true;
        cancel_requested_ = true;
        close_button_->setEnabled(false);
        return;
    }
#endif
    if (installing_) return;
    if (busy_ && downloader_) {
        close_requested_ = true;
        cancel_requested_ = true;
        downloader_->cancel_download();
        close_button_->setEnabled(false);
        return;
    }
    if (ready_) QDialog::accept();
    else QDialog::reject();
}

void BackendSetupDialog::closeEvent(QCloseEvent* event)
{
    if (installing_) {
#ifdef __APPLE__
        reject();
#endif
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}
