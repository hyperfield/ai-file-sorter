#include "AnalysisProgressTranslation.hpp"
#include "TextEncoding.hpp"
#include "MainApp.hpp"
#include "ApplicationRestart.hpp"
#include "BackendHardwareMonitor.hpp"
#include "BackendManagementDialog.hpp"
#include "LocalBackendRuntime.hpp"
#include "AnalysisCoordinator.hpp"
#include "AppTheme.hpp"
#include "AppIconResources.hpp"
#include "AppInfo.hpp"

#include "CategorizationSession.hpp"
#include "CacheMaintenanceDialog.hpp"
#include "CacheMaintenanceService.hpp"
#include "DialogUtils.hpp"
#include "ErrorMessages.hpp"
#include "ExplorerExtensionEntitlement.hpp"
#include "FolderStructurePattern.hpp"
#include "FolderTreeCatalog.hpp"
#include "FolderStructureInitializerDialog.hpp"
#include "FolderStructurePluginInstallFlow.hpp"
#include "FolderStructurePluginManager.hpp"
#include "FolderStructureUiText.hpp"
#include "LLMClient.hpp"
#include "LlmCatalog.hpp"
#include "GeminiClient.hpp"
#include "GgmlRuntimePaths.hpp"
#include "LocalFsProvider.hpp"
#include "LLMSelectionDialog.hpp"
#include "Logger.hpp"
#include "MainAppEditActions.hpp"
#include "MainAppHelpActions.hpp"
#include "MainWindowStateBinder.hpp"
#include "Updater.hpp"
#include "TranslationManager.hpp"
#include "Utils.hpp"
#include "VisualLlmRuntime.hpp"
#include "Types.hpp"
#include "WindowsNetworkLocations.hpp"
#include "WhatsNewContent.hpp"
#include "CategoryLanguage.hpp"
#include "CategoryLanguageSupport.hpp"
#include "MainAppUiBuilder.hpp"
#include "MenuMnemonicController.hpp"
#include "PluginBuildConfig.hpp"
#include "PluginsDialog.hpp"
#include "ReviewHistoryDialog.hpp"
#include "SuitabilityBenchmarkDialog.hpp"
#include "UiTranslator.hpp"
#include "UpdaterBuildConfig.hpp"
#include "SupportCodeManager.hpp"
#include "StoragePluginManager.hpp"
#include "WhitelistManagerDialog.hpp"
#include "UndoManager.hpp"
#include "WhitelistTestFixtures.hpp"
#include "ggml-backend.h"

#include <app_version.hpp>

#include <QAction>
#include <QActionGroup>
#include <QAccessible>
#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QAbstractItemView>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QFile>
#include <QFrame>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequence>
#include <QByteArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMetaObject>
#include <QSignalBlocker>
#include <QPushButton>
#include <QRadioButton>
#include <QComboBox>
#include <QScopedValueRollback>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QStringList>
#include <QStatusBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>
#include <QSizePolicy>
#include <QDialog>
#include <QWidget>
#include <QIcon>
#include <QDir>
#include <QStyle>
#include <QEvent>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QtGlobal>

#include <chrono>
#include <filesystem>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <optional>
#include <functional>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <unordered_map>
#include <utility>
#include <vector>

#include <fmt/format.h>
#include <LocalLLMClient.hpp>

using namespace std::chrono_literals;

#include "OptionalLlamaApi.hpp"

namespace {

const QEvent::Type kAnalysisFailureEventType =
    static_cast<QEvent::Type>(QEvent::registerEventType());
constexpr char kJohnnyDecimalPluginId[] = "johnny_decimal_support";
constexpr char kJohnnyDecimalPluginFallbackUrl[] = "https://filesorter.app/plugins/johnny-decimal-support/";

/** @brief Keep GUI services usable when application loggers have not been registered. */
std::shared_ptr<spdlog::logger> resolve_app_logger(const std::string& name)
{
    const auto logger = Logger::get_logger(name);
    return logger ? logger : spdlog::default_logger();
}

class AnalysisFailureEvent final : public QEvent {
public:
    explicit AnalysisFailureEvent(std::string message)
        : QEvent(kAnalysisFailureEventType),
          message_(std::move(message))
    {
    }

    const std::string& message() const { return message_; }

private:
    std::string message_;
};

std::string trim_ws_copy(const std::string& value) {
    const char* whitespace = " \t\n\r\f\v";
    const auto start = value.find_first_not_of(whitespace);
    if (start == std::string::npos) {
        return std::string();
    }
    const auto end = value.find_last_not_of(whitespace);
    return value.substr(start, end - start + 1);
}

QString strip_mnemonic_markers(const QString& value)
{
    QString result;
    result.reserve(value.size());
    for (int i = 0; i < value.size(); ++i) {
        const QChar ch = value.at(i);
        if (ch != QChar('&')) {
            result.push_back(ch);
            continue;
        }
        if (i + 1 < value.size() && value.at(i + 1) == QChar('&')) {
            result.push_back(QChar('&'));
            ++i;
        }
    }
    return result;
}

bool should_emit_manual_accessibility_events()
{
    // Qt accessibility bridges can re-enter QWidget style/layout code while
    // analysis startup is rebuilding UI state; keep metadata, skip manual events.
    return false;
}

QString category_language_sort_key(CategoryLanguage language)
{
    return categoryLanguageToString(language);
}

QString category_language_sort_key(QAction* action, CategoryLanguage language)
{
    if (!action) {
        return category_language_sort_key(language);
    }

    const QString action_text = action->text().trimmed();
    if (!action_text.isEmpty()) {
        return action_text;
    }
    return category_language_sort_key(language);
}

QChar category_language_bucket_initial(const QString& key)
{
    const QString normalized = key.normalized(QString::NormalizationForm_KD);
    for (const QChar ch : normalized) {
        const auto category = ch.category();
        if (category == QChar::Mark_NonSpacing ||
            category == QChar::Mark_SpacingCombining ||
            category == QChar::Mark_Enclosing) {
            continue;
        }
        if (ch.isLetterOrNumber()) {
            return ch.toUpper();
        }
    }
    return QChar();
}

QString category_language_bucket_label(const QString& key)
{
    if (key.isEmpty()) {
        return QStringLiteral("U-Z");
    }

    const QChar initial = category_language_bucket_initial(key);
    if (initial.isNull()) {
        return QStringLiteral("U-Z");
    }
    if (initial <= QChar('C')) {
        return QStringLiteral("A-C");
    }
    if (initial <= QChar('F')) {
        return QStringLiteral("D-F");
    }
    if (initial <= QChar('I')) {
        return QStringLiteral("G-I");
    }
    if (initial <= QChar('L')) {
        return QStringLiteral("J-L");
    }
    if (initial <= QChar('O')) {
        return QStringLiteral("M-O");
    }
    if (initial <= QChar('R')) {
        return QStringLiteral("P-R");
    }
    if (initial <= QChar('T')) {
        return QStringLiteral("S-T");
    }
    return QStringLiteral("U-Z");
}

std::string expand_user_path(const std::string& value) {
    if (value.empty() || value.front() != '~') {
        return value;
    }
    QString home = QDir::homePath();
    if (home.isEmpty()) {
        return value;
    }
    if (value.size() == 1) {
        return home.toUtf8().toStdString();
    }
    const char next = value[1];
    if (next == '/' || next == '\\') {
        QString expanded = home + QString::fromUtf8(value.c_str() + 1);
        return expanded.toUtf8().toStdString();
    }
    return value;
}

std::string normalize_directory_path(const std::string& value) {
    const std::string trimmed = trim_ws_copy(value);
    if (trimmed.empty()) {
        return trimmed;
    }
    const std::string expanded = expand_user_path(trimmed);
    const std::filesystem::path fs_path = Utils::utf8_to_path(expanded).lexically_normal();
    std::string normalized = Utils::path_to_utf8(fs_path);
    if (fs_path.has_relative_path()) {
        while (normalized.size() > 1 &&
               (normalized.back() == '/' || normalized.back() == '\\')) {
            normalized.pop_back();
        }
    }
    return normalized;
}

void schedule_next_support_prompt(Settings& settings, int total_files) {
    settings.set_next_support_prompt_threshold(total_files + 50);
    settings.save();
}

void maybe_show_support_prompt(Settings& settings,
                               bool& prompt_active,
                               std::function<MainApp::SupportPromptResult(int)> show_prompt) {
    if (prompt_active) {
        return;
    }

    if (SupportCodeManager(Utils::utf8_to_path(settings.get_config_dir())).is_prompt_permanently_disabled()) {
        return;
    }
    if (ExplorerExtensionEntitlement::has_paid_entitlement()) {
        (void)SupportCodeManager(Utils::utf8_to_path(settings.get_config_dir()))
            .disable_prompt_for_paid_product("explorer-extension");
        return;
    }
    const ExplorerExtensionManager::State extension_state = ExplorerExtensionManager().state();
    if (extension_state == ExplorerExtensionManager::State::Installed ||
        extension_state == ExplorerExtensionManager::State::InstalledNeedsRepair) {
        return;
    }

    const int total = settings.get_total_categorized_files();
    int threshold = settings.get_next_support_prompt_threshold();
    if (threshold <= 0) {
        const int base = std::max(total, 0);
        threshold = ((base / 50) + 1) * 50;
        settings.set_next_support_prompt_threshold(threshold);
        settings.save();
    }

    if (total < threshold || total == 0) {
        return;
    }

    prompt_active = true;
    MainApp::SupportPromptResult result = MainApp::SupportPromptResult::NotSure;
    if (show_prompt) {
        result = show_prompt(total);
    }
    prompt_active = false;

    if (result == MainApp::SupportPromptResult::Support) {
        return;
    }

    schedule_next_support_prompt(settings, total);
}

void record_categorized_metrics_impl(Settings& settings,
                                     bool& prompt_active,
                                     int count,
                                     std::function<MainApp::SupportPromptResult(int)> show_prompt) {
    if (count <= 0) {
        return;
    }

    settings.add_categorized_files(count);
    settings.save();
    maybe_show_support_prompt(settings, prompt_active, std::move(show_prompt));
}

std::string to_utf8(const QString& value)
{
    const QByteArray bytes = value.toUtf8();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

QString normalized_existing_directory_path(const QString& value)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    const QDir dir(trimmed);
    if (!dir.exists()) {
        return {};
    }
    return QDir::cleanPath(dir.absolutePath());
}

constexpr int kNetworkLocationPathRole = Qt::UserRole + 1;

QString display_name_for_provider_id(const std::string& provider_id)
{
    if (provider_id == "onedrive") {
        return QStringLiteral("OneDrive");
    }
    if (provider_id == "dropbox" || provider_id == "dropbox_native") {
        return QStringLiteral("Dropbox");
    }
    if (provider_id == "pcloud") {
        return QStringLiteral("pCloud");
    }
    return QString::fromStdString(provider_id);
}

std::string to_lower_copy(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(TextEncoding::ascii_lower(ch));
    });
    return value;
}

QString display_name_for_folder_structure_profile(const FolderStructurePluginProfile& profile)
{
    const std::string kind = to_lower_copy(profile.structure_kind);
    const std::string id = to_lower_copy(profile.id);
    if (kind == "johnny_decimal" || kind == "johnny.decimal" ||
        id.find("johnny_decimal") != std::string::npos ||
        id.find("johnny.decimal") != std::string::npos) {
        return QStringLiteral("Johnny.Decimal");
    }
    if (!profile.name.empty()) {
        return QString::fromStdString(profile.name);
    }
    return QString::fromStdString(profile.id);
}

bool case_insensitive_contains(std::string_view haystack, std::string_view needle)
{
    if (needle.empty()) {
        return true;
    }

    const auto it = std::search(
        haystack.begin(),
        haystack.end(),
        needle.begin(),
        needle.end(),
        [](char lhs, char rhs) {
            return TextEncoding::ascii_lower(static_cast<unsigned char>(lhs)) ==
                   TextEncoding::ascii_lower(static_cast<unsigned char>(rhs));
        });
    return it != haystack.end();
}

void load_status_ggml_backends_once()
{
    GgmlRuntimePaths::ensure_ggml_backends_loaded(Logger::get_logger("core_logger"));
}

bool status_backend_available(std::string_view backend_name)
{
    if (backend_name.empty()) {
        return false;
    }

    load_status_ggml_backends_once();
    const std::string backend_name_str(backend_name);
    ggml_backend_reg_t backend_reg = ggml_backend_reg_by_name(backend_name_str.c_str());
    if (!backend_reg) {
        return false;
    }

    return ggml_backend_reg_dev_count(backend_reg) > 0;
}

std::optional<std::string> detect_status_blas_backend_label()
{
    load_status_ggml_backends_once();

    const size_t device_count = ggml_backend_dev_count();
    for (size_t i = 0; i < device_count; ++i) {
        auto* device = ggml_backend_dev_get(i);
        if (!device) {
            continue;
        }

        const auto type = ggml_backend_dev_type(device);
        if (type != GGML_BACKEND_DEVICE_TYPE_ACCEL &&
            type != GGML_BACKEND_DEVICE_TYPE_CPU) {
            continue;
        }

        const char* dev_name = ggml_backend_dev_name(device);
        const char* dev_desc = ggml_backend_dev_description(device);
        auto* reg = ggml_backend_dev_backend_reg(device);
        const char* reg_name = reg ? ggml_backend_reg_name(reg) : nullptr;

        const auto matches = [&](std::string_view needle) {
            return case_insensitive_contains(dev_name ? dev_name : "", needle) ||
                   case_insensitive_contains(dev_desc ? dev_desc : "", needle) ||
                   case_insensitive_contains(reg_name ? reg_name : "", needle);
        };

        if (matches("openblas")) {
            return std::string("OpenBLAS");
        }
        if (matches("accelerate")) {
            return std::string("Accelerate");
        }
        if (matches("mkl")) {
            return std::string("MKL");
        }
        if (matches("blis")) {
            return std::string("BLIS");
        }
        if (matches("blas")) {
            return std::string("BLAS");
        }
    }

    return std::nullopt;
}

std::string detect_loaded_backend_key()
{
    if (const auto reason = GgmlRuntimePaths::sanitize_linux_backend_environment()) {
        if (auto logger = Logger::get_logger("core_logger")) {
            logger->warn("{}", *reason);
        }
    }

    const auto read_env = [](const char* name) -> std::string {
        const char* value = std::getenv(name);
        if (!value || !*value) {
            return {};
        }
        return to_lower_copy(trim_ws_copy(value));
    };

    if (std::string backend = read_env("AI_FILE_SORTER_GPU_BACKEND"); !backend.empty()) {
        return backend;
    }
    if (std::string device = read_env("LLAMA_ARG_DEVICE"); !device.empty()) {
        return device;
    }

    if (const char* ggml_dir = std::getenv("AI_FILE_SORTER_GGML_DIR");
        ggml_dir && *ggml_dir) {
        const std::string normalized = to_lower_copy(ggml_dir);
        if (normalized.find("vulkan") != std::string::npos) {
            return "vulkan";
        }
        if (normalized.find("cuda") != std::string::npos) {
            return "cuda";
        }
        if (normalized.find("metal") != std::string::npos ||
            normalized.find("mtl") != std::string::npos) {
            return "metal";
        }
        if (normalized.find("cpu") != std::string::npos ||
            normalized.find("wocuda") != std::string::npos) {
            return "cpu";
        }
    }

    const char* disable_cuda = std::getenv("GGML_DISABLE_CUDA");
    const bool cuda_forced_off =
        disable_cuda && disable_cuda[0] != '\0' && disable_cuda[0] != '0';

    if (!cuda_forced_off && status_backend_available("CUDA")) {
        return "cuda";
    }
    if (status_backend_available("Vulkan")) {
        return "vulkan";
    }
    if (status_backend_available("Metal") || status_backend_available("MTL")) {
        return "metal";
    }

    if (cuda_forced_off) {
        return "cpu";
    }

    return "cpu";
}

QString backend_display_name(std::string_view backend_key)
{
    if (backend_key == "cuda") {
        return QStringLiteral("CUDA");
    }
    if (backend_key == "vulkan") {
        return QStringLiteral("Vulkan");
    }
    if (backend_key == "metal" || backend_key == "mtl") {
        return QStringLiteral("Metal");
    }
    return QStringLiteral("CPU");
}

QString display_name_for_detection_source(const std::string& detection_source)
{
    if (detection_source == "windows_sync_root") {
        return QStringLiteral("Windows sync-root detection");
    }
    if (detection_source == "path_heuristic") {
        return QStringLiteral("path matching");
    }
    if (detection_source == "default_fallback") {
        return QStringLiteral("default fallback");
    }
    return QString::fromStdString(detection_source);
}

std::string resolve_runtime_data_dir(Settings& settings, std::string app_data_dir)
{
    std::string resolved = app_data_dir.empty() ? settings.get_config_dir() : std::move(app_data_dir);
    if (!resolved.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(Utils::utf8_to_path(resolved), ec);
        if (ec) {
            throw std::runtime_error(fmt::format(
                "Could not create app data directory '{}': {}",
                resolved,
                ec.message()));
        }
    }
    return resolved;
}

} // namespace

MainApp::MainApp(Settings& settings,
                 bool development_mode,
                 bool test_mode,
                 std::string app_data_dir,
                 QWidget* parent)
    : QMainWindow(parent),
      settings(settings),
      runtime_data_dir_(resolve_runtime_data_dir(settings, std::move(app_data_dir))),
      analysis_runtime_lock_(Utils::utf8_to_path(runtime_data_dir_) / "runtime"),
      db_manager(runtime_data_dir_),
      user_learning_store_(runtime_data_dir_),
      core_logger(resolve_app_logger("core_logger")),
      ui_logger(resolve_app_logger("ui_logger")),
      whitelist_store(runtime_data_dir_),
      folder_structure_plugin_manager_(std::make_shared<FolderStructurePluginManager>(runtime_data_dir_)),
      storage_plugin_manager_(std::make_shared<StoragePluginManager>(runtime_data_dir_)),
      storage_plugin_loader_(StoragePluginManager::manifest_directory_for_config_dir(runtime_data_dir_)),
      categorization_service(settings, db_manager, core_logger, &user_learning_store_),
      consistency_pass_service(db_manager, core_logger, &settings),
      storage_provider_registry_(),
      active_storage_provider_(std::make_shared<LocalFsProvider>()),
      results_coordinator(*active_storage_provider_),
      review_history_store_(runtime_data_dir_),
      undo_manager_(runtime_data_dir_ + "/undo", &storage_provider_registry_),
      progress_controller_(
          [this](std::function<void()> func) { run_on_ui(std::move(func)); },
          [this](std::function<void()> func) { run_on_ui_blocking(std::move(func)); }),
      development_mode_(development_mode),
      test_mode_(test_mode),
      development_prompt_logging_enabled_(development_mode ? settings.get_development_prompt_logging() : false),
      main_window_state_binder_(std::make_unique<MainWindowStateBinder>(*this))
{
    categorization_service.set_folder_structure_profile_provider(
        [manager = folder_structure_plugin_manager_]() {
            return manager ? manager->installed_profiles() : std::vector<FolderStructurePluginProfile>{};
        });
    rebuild_storage_provider_registry();
    progress_controller_.set_show_vision_diagnostics(is_development_mode() || is_test_mode());
    TranslationManager::instance().initialize_for_app(qApp, settings.get_language());
    initialize_whitelists();

    using_local_llm = !is_remote_choice(settings.get_llm_choice());

    MainAppUiBuilder ui_builder;
    ui_builder.build(*this);
    menu_mnemonic_controller_ = std::make_unique<MenuMnemonicController>(menuBar(), this);
    backend_status_label = new QLabel(this);
    backend_status_label->setObjectName(QStringLiteral("backendStatusLabel"));
    backend_status_label->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    statusBar()->addPermanentWidget(backend_status_label);
    ui_translator_ = std::make_unique<UiTranslator>(ui_builder.build_translator_dependencies(*this));
    retranslate_ui();
    update_settings_action_states();
    setup_file_explorer();
    apply_theme_styles();
    connect_signals();
    connect_edit_actions();
#if !defined(AI_FILE_SORTER_TEST_BUILD)
    if (!test_mode_) {
        start_updater();
    }
#endif
    load_settings();
    refresh_backend_status_label();
    set_app_icon();
    start_analysis_runtime_lock_polling();
    initialize_destination_depth_validation();
}


MainApp::~MainApp()
{
    if (destination_depth_cancel_) destination_depth_cancel_->store(true);
}


void MainApp::run()
{
    show();
#if defined(AI_FILE_SORTER_LIGHT) && !defined(AI_FILE_SORTER_TEST_BUILD)
    if (!test_mode_) {
        if (!qEnvironmentVariableIsEmpty("AI_FILE_SORTER_BACKEND_MAINTENANCE_ERROR"))
            QTimer::singleShot(0, this, [this] { offer_backend_management({}); });
        backend_hardware_monitor_ = std::make_unique<BackendHardwareMonitor>(Utils::utf8_to_path(QCoreApplication::applicationDirPath().toStdString()));
        backend_hardware_monitor_->start([this](auto support) { offer_backend_management(support); });
    }
#endif
    QTimer::singleShot(0, this, [this]() {
        schedule_backend_status_probe();
    });
#if !defined(AI_FILE_SORTER_TEST_BUILD)
    QTimer::singleShot(0, this, [this]() {
        maybe_show_whats_new_popup();
    });
    maybe_show_suitability_benchmark();
#endif
}


void MainApp::shutdown()
{
    backend_status_probe_thread_.request_stop();
    if (analysis_runtime_lock_timer_) {
        analysis_runtime_lock_timer_->stop();
    }
    stop_running_analysis();
    save_settings();
}

void MainApp::apply_theme_styles()
{
    if (applying_theme_styles_) {
        return;
    }

    QScopedValueRollback<bool> rollback(applying_theme_styles_, true);
    const QPalette current_palette = QApplication::palette();
    const auto apply_if_changed = [](QWidget* widget, const QString& style_sheet) {
        if (widget && widget->styleSheet() != style_sheet) {
            widget->setStyleSheet(style_sheet);
        }
    };

#if defined(Q_OS_WIN)
    apply_if_changed(file_explorer_container,
                     AppTheme::file_explorer_panel_style_sheet(current_palette));
#else
    apply_if_changed(file_explorer_view,
                     AppTheme::file_explorer_panel_style_sheet(current_palette));
#endif

    apply_if_changed(file_listing_panel,
                     AppTheme::file_listing_panel_style_sheet(current_palette));
    apply_if_changed(folder_structure_plugin_status_label,
                     AppTheme::folder_structure_plugin_status_style_sheet(current_palette));
}


void MainApp::setup_file_explorer()
{
    create_file_explorer_dock();
    setup_file_system_model();
    setup_file_explorer_view();
    connect_file_explorer_signals();
    apply_file_explorer_preferences();
}

void MainApp::create_file_explorer_dock()
{
    file_explorer_dock = new QDockWidget(tr("File Explorer"), this);
    file_explorer_dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    addDockWidget(Qt::LeftDockWidgetArea, file_explorer_dock);
}

void MainApp::setup_file_system_model()
{
    if (!file_explorer_dock) {
        return;
    }

    file_system_model = new QFileSystemModel(file_explorer_dock);
#if defined(Q_OS_WIN)
    // Start from the model's top level so the dock can expose every drive.
    file_system_model->setRootPath(QString());
#else
    file_system_model->setRootPath(QDir::rootPath());
#endif
    file_system_model->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Drives | QDir::AllDirs);
}

void MainApp::setup_file_explorer_view()
{
    if (!file_explorer_dock || !file_system_model) {
        return;
    }

#if defined(Q_OS_WIN)
    auto* explorer_frame = new QFrame(file_explorer_dock);
    explorer_frame->setObjectName(QStringLiteral("aifsFileExplorerPanel"));
    file_explorer_container = explorer_frame;
    auto* explorer_layout = new QVBoxLayout(file_explorer_container);
    explorer_layout->setContentsMargins(4, 4, 4, 4);
    explorer_layout->setSpacing(5);

    network_locations_view = new QTreeWidget(file_explorer_container);
    network_locations_view->setObjectName(QStringLiteral("aifsNetworkLocationsView"));
    network_locations_view->setHeaderHidden(true);
    network_locations_view->setColumnCount(1);
    network_locations_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    network_locations_view->setSelectionMode(QAbstractItemView::SingleSelection);
    network_locations_view->setExpandsOnDoubleClick(true);
    network_locations_view->setUniformRowHeights(true);
    populate_network_locations();
    explorer_layout->addWidget(network_locations_view, 0);
#endif

#if defined(Q_OS_WIN)
    file_explorer_view = new QTreeView(file_explorer_container);
#else
    file_explorer_view = new QTreeView(file_explorer_dock);
#endif
    file_explorer_view->setObjectName(QStringLiteral("aifsFileExplorerView"));
    file_explorer_view->setModel(file_system_model);
#if defined(Q_OS_WIN)
    file_explorer_view->setRootIndex(QModelIndex());
#else
    file_explorer_view->setRootIndex(file_system_model->index(file_system_model->rootPath()));
#endif

    const QModelIndex home_index = file_system_model->index(QDir::homePath());
    if (home_index.isValid()) {
        focus_file_explorer_on_path(QDir::homePath());
    }

    file_explorer_view->setHeaderHidden(false);
    file_explorer_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    file_explorer_view->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    file_explorer_view->setColumnHidden(1, true);
    file_explorer_view->setColumnHidden(2, true);
    file_explorer_view->setColumnHidden(3, true);
    file_explorer_view->setExpandsOnDoubleClick(true);

#if defined(Q_OS_WIN)
    explorer_layout->addWidget(file_explorer_view, 1);
    file_explorer_dock->setWidget(file_explorer_container);
#else
    file_explorer_dock->setWidget(file_explorer_view);
#endif
}

void MainApp::connect_file_explorer_signals()
{
    if (!file_explorer_view || !file_explorer_view->selectionModel()) {
        return;
    }

#if defined(Q_OS_WIN)
    if (network_locations_view) {
        connect(network_locations_view,
                &QTreeWidget::currentItemChanged,
                this,
                [this](QTreeWidgetItem* current, QTreeWidgetItem*) {
                    select_network_location(current);
                });
        connect(network_locations_view,
                &QTreeWidget::itemActivated,
                this,
                [this](QTreeWidgetItem* item, int) {
                    select_network_location(item);
                });
    }
#endif

    connect(file_explorer_view->selectionModel(), &QItemSelectionModel::currentChanged,
            this, [this](const QModelIndex& current, const QModelIndex&) {
                if (!file_system_model || suppress_explorer_sync_) {
                    return;
                }
                if (!current.isValid() || !file_system_model->isDir(current)) {
                    return;
                }
                const QString path = file_system_model->filePath(current);
                if (path_entry && path_entry->text() == path) {
                    update_folder_contents(path);
                } else {
                    on_directory_selected(path, true);
                }
            });

    if (file_explorer_dock) {
        connect(file_explorer_dock, &QDockWidget::visibilityChanged, this, [this](bool) {
            update_results_view_mode();
        });
    }
}

void MainApp::populate_network_locations()
{
#if defined(Q_OS_WIN)
    if (!network_locations_view) {
        return;
    }

    QSignalBlocker blocker(network_locations_view);
    network_locations_view->clear();

    auto* root = new QTreeWidgetItem(network_locations_view);
    root->setText(0, tr("Network Locations"));
    root->setIcon(0, style()->standardIcon(QStyle::SP_DriveNetIcon));

    const std::vector<WindowsNetworkLocation> locations = WindowsNetworkLocations::discover(settings);
    if (locations.empty()) {
        auto* placeholder = new QTreeWidgetItem(root);
        placeholder->setText(0, tr("No network locations found"));
        placeholder->setFlags(placeholder->flags() & ~Qt::ItemIsEnabled & ~Qt::ItemIsSelectable);
    } else {
        for (const WindowsNetworkLocation& location : locations) {
            const QString label = QString::fromStdString(location.label);
            const QString path = QString::fromStdString(location.path);
            auto* item = new QTreeWidgetItem(root);
            item->setText(0, label);
            item->setToolTip(0, path);
            item->setData(0, kNetworkLocationPathRole, path);
            item->setIcon(0, style()->standardIcon(WindowsNetworkLocations::is_remote_drive_root(location.path)
                                                       ? QStyle::SP_DriveNetIcon
                                                       : QStyle::SP_DirIcon));
        }
    }

    root->setExpanded(true);
    network_locations_view->resizeColumnToContents(0);

    const int visible_rows = std::clamp(static_cast<int>(locations.size()) + 1, 2, 7);
    const int row_height = std::max(network_locations_view->sizeHintForRow(0),
                                    network_locations_view->fontMetrics().height() + 8);
    network_locations_view->setMaximumHeight((visible_rows * row_height) +
                                             (network_locations_view->frameWidth() * 2) + 6);
#endif
}

void MainApp::select_network_location(QTreeWidgetItem* item)
{
#if defined(Q_OS_WIN)
    if (!item) {
        return;
    }

    const QString path = item->data(0, kNetworkLocationPathRole).toString();
    if (path.isEmpty()) {
        return;
    }

    if (!QDir(path).exists()) {
        statusBar()->showMessage(tr("Network location unavailable: %1").arg(path), 5000);
        return;
    }

    on_directory_selected(path);
#else
    Q_UNUSED(item);
#endif
}

void MainApp::remember_recent_network_location(const QString& path)
{
#if defined(Q_OS_WIN)
    const QString root = QString::fromStdString(WindowsNetworkLocations::unc_share_root(to_utf8(path)));
    if (root.isEmpty()) {
        return;
    }

    std::vector<std::string> updated;
    updated.push_back(to_utf8(root));
    for (const std::string& location : settings.get_recent_network_locations()) {
        const QString existing = QString::fromStdString(location);
        if (existing.compare(root, Qt::CaseInsensitive) != 0) {
            updated.push_back(location);
        }
        if (updated.size() >= 10) {
            break;
        }
    }

    const auto& current = settings.get_recent_network_locations();
    if (current == updated) {
        return;
    }

    settings.set_recent_network_locations(updated);
    populate_network_locations();
#else
    Q_UNUSED(path);
#endif
}

void MainApp::apply_file_explorer_preferences()
{
    if (!file_explorer_dock) {
        return;
    }

    const bool show_explorer = settings.get_show_file_explorer();
    if (file_explorer_menu_action) {
        file_explorer_menu_action->setChecked(show_explorer);
    }
    if (consistency_pass_action) {
        consistency_pass_action->setChecked(settings.get_consistency_pass_enabled());
    }

    file_explorer_dock->setVisible(show_explorer);
    update_results_view_mode();
}


void MainApp::connect_signals()
{
    connect(analyze_button, &QPushButton::clicked, this, &MainApp::on_analyze_clicked);
    connect(browse_button, &QPushButton::clicked, this, [this]() {
        const QString directory = QFileDialog::getExistingDirectory(this, tr("Select Directory"), path_entry->text());
        if (!directory.isEmpty()) {
            on_directory_selected(directory);
        }
    });
    if (destination_browse_button) {
        connect(destination_browse_button, &QPushButton::clicked, this, [this]() {
            const QString start_directory =
                destination_path_entry && !destination_path_entry->text().trimmed().isEmpty()
                    ? destination_path_entry->text()
                    : (path_entry ? path_entry->text() : QDir::homePath());
            const QString directory =
                QFileDialog::getExistingDirectory(this, tr("Select Destination Directory"), start_directory);
            if (!directory.isEmpty()) {
                on_destination_directory_selected(directory);
            }
        });
    }
    if (create_folder_structure_button) {
        connect(create_folder_structure_button,
                &QPushButton::clicked,
                this,
                &MainApp::show_folder_structure_initializer_dialog);
    }

    connect(path_entry, &QLineEdit::returnPressed, this, [this]() {
        const QString folder = path_entry->text();
        if (QDir(folder).exists()) {
            on_directory_selected(folder);
        } else {
            show_error_dialog(ERR_INVALID_PATH);
        }
    });
    if (destination_path_entry) {
        connect(destination_path_entry, &QLineEdit::returnPressed, this, [this]() {
            const QString folder = destination_path_entry->text();
            if (QDir(folder).exists()) {
                on_destination_directory_selected(folder);
            } else {
                show_error_dialog(ERR_INVALID_PATH);
            }
        });
    }

    connect_folder_contents_signals();
    connect_checkbox_signals();
    connect_whitelist_signals();
}

void MainApp::connect_folder_contents_signals()
{
    if (!folder_contents_view || !folder_contents_model || !folder_contents_view->selectionModel()) {
        return;
    }
    folder_contents_view->setExpandsOnDoubleClick(true);

    connect(folder_contents_view->selectionModel(), &QItemSelectionModel::currentChanged,
            this, [this](const QModelIndex& current, const QModelIndex&) {
                if (suppress_folder_view_sync_) {
                    return;
                }
                if (!folder_contents_model || !current.isValid()) {
                    return;
                }
                if (!folder_contents_model->isDir(current)) {
                    return;
                }
                on_directory_selected(folder_contents_model->filePath(current), true);
            });

    connect(folder_contents_model, &QFileSystemModel::directoryLoaded,
            this, [this](const QString& path) {
                if (!folder_contents_view || !folder_contents_model) {
                    return;
                }
                if (folder_contents_model->rootPath() == path) {
                    folder_contents_view->resizeColumnToContents(0);
                }
            });
}

void MainApp::connect_checkbox_signals()
{
    main_window_state_binder_->connect_checkbox_signals();
}

void MainApp::connect_whitelist_signals()
{
    main_window_state_binder_->connect_whitelist_signals();
}


void MainApp::connect_edit_actions()
{
    path_entry->setContextMenuPolicy(Qt::DefaultContextMenu);
}


void MainApp::start_updater()
{
    if (!UpdaterBuildConfig::update_checks_enabled()) {
        return;
    }
    auto* updater = new Updater(settings, development_mode_);
    updater->begin();
}


void MainApp::set_app_icon()
{
    QIcon icon = AppIconResources::build_window_icon();
    if (icon.isNull()) {
        icon = QIcon(QStringLiteral(":/dev/hfstudio/AIFileSorter/images/logo.png"));
    }
    if (!icon.isNull()) {
        QApplication::setWindowIcon(icon);
        setWindowIcon(icon);
    }
}


void MainApp::load_settings()
{
    if (!settings.load()) {
        core_logger->info("Failed to load settings, using defaults.");
    }
    using_local_llm = !is_remote_choice(settings.get_llm_choice());
    if (development_mode_) {
        development_prompt_logging_enabled_ = settings.get_development_prompt_logging();
    } else {
        development_prompt_logging_enabled_ = false;
    }
    apply_development_logging();
    TranslationManager::instance().set_language(settings.get_language());
    sync_settings_to_ui();
    retranslate_ui();
}


void MainApp::save_settings()
{
    if (test_mode_) {
        return;
    }
    sync_ui_to_settings();
    settings.save();
}


void MainApp::sync_settings_to_ui()
{
    main_window_state_binder_->sync_settings_to_ui();

    refresh_category_language_menu();
}

void MainApp::restore_tree_settings()
{
    main_window_state_binder_->restore_tree_settings();
}

void MainApp::restore_sort_folder_state()
{
    main_window_state_binder_->restore_sort_folder_state();
}

void MainApp::restore_file_scan_options()
{
    main_window_state_binder_->restore_file_scan_options();
}

void MainApp::restore_file_explorer_visibility()
{
    main_window_state_binder_->restore_file_explorer_visibility();
}

void MainApp::restore_development_preferences()
{
    main_window_state_binder_->restore_development_preferences();
}


void MainApp::sync_ui_to_settings()
{
    main_window_state_binder_->sync_ui_to_settings();
}

void MainApp::retranslate_ui()
{
    if (!ui_translator_) {
        return;
    }

    UiTranslator::State state{
        .analysis_in_progress = analysis_in_progress_,
        .stop_analysis_requested = stop_analysis.load(),
        .status_is_ready = status_is_ready_
    };
    ui_translator_->retranslate_all(state);
    if (manage_backends_action) manage_backends_action->setText(QCoreApplication::translate("BackendManagementDialog", "Manage local backends..."));
    if (menu_mnemonic_controller_) {
        menu_mnemonic_controller_->refresh_titles();
    }
    refresh_category_language_menu();
    refresh_windows_explorer_extension_actions();
    refresh_backend_status_label();
    populate_network_locations();
    apply_accessibility_metadata();
    update_destination_depth_status();
}

void MainApp::apply_accessibility_metadata()
{
    const auto apply_named_control = [](QWidget* widget,
                                        const QString& label_text,
                                        const QString& description = QString()) {
        if (!widget) {
            return;
        }

        const QString accessible_name = strip_mnemonic_markers(label_text).trimmed();
        if (!accessible_name.isEmpty()) {
            widget->setAccessibleName(accessible_name);
        }

        const QString accessible_description = description.trimmed();
        if (!accessible_description.isEmpty()) {
            widget->setAccessibleDescription(accessible_description);
        }
    };

    if (path_label && path_entry) {
        path_label->setBuddy(path_entry);
        apply_named_control(path_entry, path_label->text(), path_entry->toolTip());
    }
    if (destination_path_label && destination_path_entry) {
        destination_path_label->setBuddy(destination_path_entry);
        apply_named_control(destination_path_entry,
                            destination_path_label->text(),
                            destination_path_entry->toolTip());
    }

    apply_named_control(browse_button, browse_button ? browse_button->text() : QString());
    apply_named_control(destination_browse_button,
                        destination_browse_button ? destination_browse_button->text() : QString());
    apply_named_control(use_analyzed_folder_as_destination_checkbox,
                        use_analyzed_folder_as_destination_checkbox
                            ? use_analyzed_folder_as_destination_checkbox->text()
                            : QString(),
                        use_analyzed_folder_as_destination_checkbox
                            ? use_analyzed_folder_as_destination_checkbox->toolTip()
                            : QString());
    apply_named_control(use_subcategories_checkbox,
                        use_subcategories_checkbox ? use_subcategories_checkbox->text() : QString(),
                        use_subcategories_checkbox ? use_subcategories_checkbox->toolTip() : QString());
    apply_named_control(categorize_files_checkbox,
                        categorize_files_checkbox ? categorize_files_checkbox->text() : QString(),
                        categorize_files_checkbox ? categorize_files_checkbox->toolTip() : QString());
    apply_named_control(categorize_directories_checkbox,
                        categorize_directories_checkbox ? categorize_directories_checkbox->text() : QString(),
                        categorize_directories_checkbox ? categorize_directories_checkbox->toolTip() : QString());
    apply_named_control(include_subdirectories_checkbox,
                        include_subdirectories_checkbox ? include_subdirectories_checkbox->text() : QString(),
                        include_subdirectories_checkbox ? include_subdirectories_checkbox->toolTip() : QString());
    apply_named_control(categorization_style_refined_radio,
                        categorization_style_refined_radio ? categorization_style_refined_radio->text() : QString(),
                        categorization_style_refined_radio
                            ? categorization_style_refined_radio->toolTip()
                            : QString());
    apply_named_control(categorization_style_consistent_radio,
                        categorization_style_consistent_radio
                            ? categorization_style_consistent_radio->text()
                            : QString(),
                        categorization_style_consistent_radio
                            ? categorization_style_consistent_radio->toolTip()
                            : QString());
    apply_named_control(sorting_mode_selector,
                        sorting_mode_selector ? sorting_mode_selector->currentText() : QString(),
                        sorting_mode_selector ? sorting_mode_selector->toolTip() : QString());
    apply_named_control(suggest_new_folders_checkbox,
                        suggest_new_folders_checkbox ? suggest_new_folders_checkbox->text() : QString(),
                        suggest_new_folders_checkbox ? suggest_new_folders_checkbox->toolTip() : QString());
    apply_named_control(create_folder_structure_button,
                        create_folder_structure_button ? create_folder_structure_button->text() : QString(),
                        create_folder_structure_button ? create_folder_structure_button->toolTip() : QString());
    apply_named_control(use_whitelist_checkbox,
                        use_whitelist_checkbox ? use_whitelist_checkbox->text() : QString(),
                        use_whitelist_checkbox ? use_whitelist_checkbox->toolTip() : QString());
    apply_named_control(whitelist_selector,
                        use_whitelist_checkbox ? use_whitelist_checkbox->text() : QString(),
                        whitelist_selector ? whitelist_selector->toolTip() : QString());
    apply_named_control(analyze_images_checkbox,
                        analyze_images_checkbox ? analyze_images_checkbox->text() : QString(),
                        analyze_images_checkbox ? analyze_images_checkbox->toolTip() : QString());
    apply_named_control(process_images_only_checkbox,
                        process_images_only_checkbox ? process_images_only_checkbox->text() : QString(),
                        process_images_only_checkbox
                            ? process_images_only_checkbox->toolTip()
                            : QString());
    apply_named_control(add_image_date_to_category_checkbox,
                        add_image_date_to_category_checkbox
                            ? add_image_date_to_category_checkbox->text()
                            : QString(),
                        add_image_date_to_category_checkbox
                            ? add_image_date_to_category_checkbox->toolTip()
                            : QString());
    apply_named_control(add_image_date_place_to_filename_checkbox,
                        add_image_date_place_to_filename_checkbox
                            ? add_image_date_place_to_filename_checkbox->text()
                            : QString(),
                        add_image_date_place_to_filename_checkbox
                            ? add_image_date_place_to_filename_checkbox->toolTip()
                            : QString());
    apply_named_control(add_audio_video_metadata_to_filename_checkbox,
                        add_audio_video_metadata_to_filename_checkbox
                            ? add_audio_video_metadata_to_filename_checkbox->text()
                            : QString(),
                        add_audio_video_metadata_to_filename_checkbox
                            ? add_audio_video_metadata_to_filename_checkbox->toolTip()
                            : QString());
    apply_named_control(offer_rename_images_checkbox,
                        offer_rename_images_checkbox ? offer_rename_images_checkbox->text() : QString(),
                        offer_rename_images_checkbox
                            ? offer_rename_images_checkbox->toolTip()
                            : QString());
    apply_named_control(rename_images_only_checkbox,
                        rename_images_only_checkbox ? rename_images_only_checkbox->text() : QString(),
                        rename_images_only_checkbox
                            ? rename_images_only_checkbox->toolTip()
                            : QString());
    apply_named_control(image_options_toggle_button,
                        image_options_toggle_button ? image_options_toggle_button->toolTip() : QString(),
                        image_options_toggle_button ? image_options_toggle_button->toolTip() : QString());
    apply_named_control(analyze_documents_checkbox,
                        analyze_documents_checkbox ? analyze_documents_checkbox->text() : QString(),
                        analyze_documents_checkbox ? analyze_documents_checkbox->toolTip() : QString());
    apply_named_control(process_documents_only_checkbox,
                        process_documents_only_checkbox
                            ? process_documents_only_checkbox->text()
                            : QString(),
                        process_documents_only_checkbox
                            ? process_documents_only_checkbox->toolTip()
                            : QString());
    apply_named_control(offer_rename_documents_checkbox,
                        offer_rename_documents_checkbox
                            ? offer_rename_documents_checkbox->text()
                            : QString(),
                        offer_rename_documents_checkbox
                            ? offer_rename_documents_checkbox->toolTip()
                            : QString());
    apply_named_control(rename_documents_only_checkbox,
                        rename_documents_only_checkbox
                            ? rename_documents_only_checkbox->text()
                            : QString(),
                        rename_documents_only_checkbox
                            ? rename_documents_only_checkbox->toolTip()
                            : QString());
    apply_named_control(add_document_date_to_category_checkbox,
                        add_document_date_to_category_checkbox
                            ? add_document_date_to_category_checkbox->text()
                            : QString(),
                        add_document_date_to_category_checkbox
                            ? add_document_date_to_category_checkbox->toolTip()
                            : QString());
    apply_named_control(document_options_toggle_button,
                        document_options_toggle_button
                            ? document_options_toggle_button->toolTip()
                            : QString(),
                        document_options_toggle_button
                            ? document_options_toggle_button->toolTip()
                            : QString());
    apply_named_control(analyze_button, analyze_button ? analyze_button->text() : QString());
}

void MainApp::update_settings_action_states()
{
    if (manage_backends_action) manage_backends_action->setEnabled(!analysis_in_progress_);
    if (sorting_rules_action) {
        sorting_rules_action->setEnabled(!analysis_in_progress_);
    }
    if (sorting_rules_button) {
        sorting_rules_button->setEnabled(!analysis_in_progress_);
    }
    if (sorting_rules_dialog) {
        sorting_rules_dialog->setEnabled(!analysis_in_progress_);
    }
    if (create_folder_structure_action) {
        create_folder_structure_action->setEnabled(!analysis_in_progress_);
    }
    if (create_folder_structure_button) {
        const bool existing_folder_mode =
            settings.get_sorting_mode() == SortingMode::ExistingFolderTree;
        create_folder_structure_button->setVisible(existing_folder_mode);
        create_folder_structure_button->setEnabled(!analysis_in_progress_ && existing_folder_mode);
    }
    if (reset_learning_action) {
        reset_learning_action->setEnabled(!analysis_in_progress_);
    }
    if (clear_cache_action) {
        clear_cache_action->setEnabled(!analysis_in_progress_);
    }
    if (run_large_whitelist_llm_test_action) {
        run_large_whitelist_llm_test_action->setEnabled(!analysis_in_progress_);
    }
}

QString MainApp::current_backend_status_text() const
{
#ifdef AI_FILE_SORTER_LIGHT
    if (using_local_llm && !LocalBackendRuntime::available()) {
        const auto app_directory = Utils::utf8_to_path(QCoreApplication::applicationDirPath().toStdString());
        if (LocalBackendRuntime::installed(app_directory)) {
            return QCoreApplication::translate("BackendSetupDialog", "Backend installed. Restart AI File Sorter to use local models.");
        }
        return QCoreApplication::translate("LLMSelectionDialog", "Local backends are not installed.");
    }
#endif
    const LLMChoice choice = settings.get_llm_choice();
    switch (choice) {
        case LLMChoice::Remote_OpenAI:
            return tr("Loaded backend: OpenAI API");
        case LLMChoice::Remote_Gemini:
            return tr("Loaded backend: Gemini API");
        case LLMChoice::Remote_Custom:
            return tr("Loaded backend: Custom API");
        default:
            break;
    }

    if (!using_local_llm) {
        return tr("Loaded backend: Remote API");
    }

    if (!backend_status_probe_completed_) {
        return tr("Checking local backend...");
    }

    const QString cpu_backend = QString::fromStdString(
        backend_status_probe_cpu_backend_label_.value_or(std::string("CPU")));
    const std::string backend_key = backend_status_probe_backend_key_.value_or(std::string("cpu"));
    const QString backend_name = backend_display_name(backend_key);

    if (backend_key == "cuda" || backend_key == "vulkan" ||
        backend_key == "metal" || backend_key == "mtl") {
        return tr("Loaded GPU backend: %1 with %2").arg(backend_name, cpu_backend);
    }

    if (cpu_backend.compare(QStringLiteral("CPU"), Qt::CaseInsensitive) == 0) {
        return tr("Loaded CPU backend: CPU");
    }
    return tr("Loaded CPU backend: CPU with %1").arg(cpu_backend);
}

void MainApp::schedule_backend_status_probe()
{
    if (!using_local_llm || backend_status_probe_started_) {
        return;
    }
#ifdef AI_FILE_SORTER_LIGHT
    if (!LocalBackendRuntime::available()) {
        return;
    }
#endif

    backend_status_probe_started_ = true;
    backend_status_probe_thread_ = std::jthread([this](std::stop_token stop_token) {
        const std::string backend_key = detect_loaded_backend_key();

        if (stop_token.stop_requested()) {
            return;
        }

        const std::optional<std::string> cpu_backend_label = detect_status_blas_backend_label();

        if (stop_token.stop_requested()) {
            return;
        }

        QMetaObject::invokeMethod(
            this,
            [this, backend_key, cpu_backend_label]() {
                backend_status_probe_backend_key_ = backend_key;
                backend_status_probe_cpu_backend_label_ = cpu_backend_label;
                backend_status_probe_completed_ = true;
                refresh_backend_status_label();
            },
            Qt::QueuedConnection);
    });
}

void MainApp::refresh_backend_status_label()
{
    if (!backend_status_label) {
        return;
    }
    const QString status_text = current_backend_status_text();
    backend_status_label->setText(status_text);
    backend_status_label->setToolTip(status_text);
    backend_status_label->setAccessibleName(status_text);
    backend_status_label->setAccessibleDescription(status_text);
}

void MainApp::schedule_backend_status_label_refresh()
{
    run_on_ui([this]() {
        refresh_backend_status_label();
    });
}

void MainApp::on_language_selected(Language language)
{
    settings.set_language(language);
    TranslationManager::instance().set_language(language);
    if (ui_translator_) {
        ui_translator_->update_language_checks();
    }
    retranslate_ui();

    if (categorization_dialog) {
        QCoreApplication::postEvent(
            categorization_dialog.get(),
            new QEvent(QEvent::LanguageChange));
    }
    if (progress_dialog) {
        QCoreApplication::postEvent(
            progress_dialog.get(),
            new QEvent(QEvent::LanguageChange));
    }
}

void MainApp::on_category_language_selected(CategoryLanguage language)
{
    settings.set_category_language(language);
    schedule_category_language_menu_refresh();
}

void MainApp::schedule_category_language_menu_refresh()
{
    if (category_language_refresh_pending_) {
        return;
    }

    category_language_refresh_pending_ = true;
    QTimer::singleShot(0, this, [this]() {
        if (!category_language_refresh_pending_) {
            return;
        }

        refresh_category_language_menu();
    });
}

QAction* MainApp::category_language_action(CategoryLanguage language) const
{
    const std::size_t index = categoryLanguageIndex(language);
    if (index >= category_language_actions_.size()) {
        return nullptr;
    }
    return category_language_actions_[index];
}

void MainApp::refresh_category_language_menu()
{
    category_language_refresh_pending_ = false;

    const LLMChoice choice = settings.get_llm_choice();
    const auto& supported_languages = supported_category_languages_for_llm_choice(choice);
    std::vector<CategoryLanguage> ordered_languages = supported_languages;

    for (const CategoryLanguage language : all_category_languages()) {
        QAction* const action = category_language_action(language);
        if (!action) {
            continue;
        }
        const bool supported = is_category_language_supported_for_llm_choice(choice, language);
        action->setVisible(supported);
        action->setEnabled(supported);
    }

    std::sort(ordered_languages.begin(),
              ordered_languages.end(),
              [this](CategoryLanguage lhs, CategoryLanguage rhs) {
                  const QString lhs_key =
                      category_language_sort_key(category_language_action(lhs), lhs);
                  const QString rhs_key =
                      category_language_sort_key(category_language_action(rhs), rhs);
                  const int compare = QString::localeAwareCompare(lhs_key, rhs_key);
                  if (compare != 0) {
                      return compare < 0;
                  }
                  return categoryLanguageIndex(lhs) < categoryLanguageIndex(rhs);
              });

    if (category_language_menu) {
        category_language_submenus_.clear();
        category_language_menu->clear();

        constexpr std::size_t kGroupedMenuThreshold = 18;
        if (ordered_languages.size() > kGroupedMenuThreshold) {
            QString active_bucket;
            QMenu* active_submenu = nullptr;
            for (const CategoryLanguage language : ordered_languages) {
                QAction* const action = category_language_action(language);
                if (!action) {
                    continue;
                }

                const QString bucket = category_language_bucket_label(
                    category_language_sort_key(action, language));
                if (!active_submenu || bucket != active_bucket) {
                    active_bucket = bucket;
                    active_submenu = category_language_menu->addMenu(bucket);
                    category_language_submenus_.push_back(active_submenu);
                }
                active_submenu->addAction(action);
            }
        } else {
            for (const CategoryLanguage language : ordered_languages) {
                QAction* const action = category_language_action(language);
                if (action) {
                    category_language_menu->addAction(action);
                }
            }
        }
    }

    const CategoryLanguage current = settings.get_category_language();
    if (!is_category_language_supported_for_llm_choice(choice, current)) {
        if (current != CategoryLanguage::English && core_logger) {
            core_logger->info("Resetting unsupported category language '{}' for LLM choice #{}.",
                              categoryLanguageDisplay(current),
                              static_cast<int>(choice));
        }
        settings.set_category_language(CategoryLanguage::English);
    }

    if (ui_translator_) {
        ui_translator_->update_language_checks();
    }
}


std::optional<std::string> MainApp::analysis_connection_error(
    const std::function<bool()>& network_available) const
{
    const LLMChoice choice = settings.get_llm_choice();
    if (!is_remote_choice(choice)) {
        return std::nullopt;
    }

    // Custom endpoints may be local or private; their requests determine reachability.
    if (choice != LLMChoice::Remote_Custom && !network_available()) {
        return ERR_NO_INTERNET_CONNECTION;
    }

    std::string credential_error;
    if (!categorization_service.ensure_remote_credentials(&credential_error)) {
        return credential_error.empty()
            ? "Remote model credentials are missing or invalid. Please configure your API key and try again."
            : credential_error;
    }
    return std::nullopt;
}


void MainApp::on_analyze_clicked()
{
    if (analyze_thread.joinable()) {
        stop_running_analysis();
        update_analyze_button_state(false);
        statusBar()->showMessage(tr("Analysis cancelled"), 4000);
        status_is_ready_ = false;
        return;
    }

#ifdef AI_FILE_SORTER_LIGHT
    const bool local_visual = settings.get_analyze_images_by_content()
        && !is_http_visual_model_id(settings.get_visual_model_id());
    if (!ensure_local_backend_ready(using_local_llm || local_visual)) return;
#endif

    const std::string folder_path = get_folder_path();
    if (!Utils::is_valid_directory(folder_path.c_str())) {
        show_error_dialog(ERR_INVALID_PATH);
        core_logger->warn("User supplied invalid directory '{}'", folder_path);
        return;
    }
    settings.set_sort_folder(folder_path);
    const std::string destination_folder = get_destination_folder_path();
    if (!Utils::is_valid_directory(destination_folder.c_str())) {
        show_error_dialog(ERR_INVALID_PATH);
        core_logger->warn("User supplied invalid destination directory '{}'", destination_folder);
        return;
    }
    settings.set_destination_folder(destination_folder == folder_path
                                        ? std::string()
                                        : destination_folder);

    if (destination_depth_blocks_analysis()) return;

    if (const auto error = analysis_connection_error(Utils::is_network_available)) {
        show_error_dialog(*error);
        if (core_logger) {
            core_logger->warn("Cannot start analysis for '{}': {}", folder_path, *error);
        }
        return;
    }

    if (!ensure_folder_categorization_style(folder_path)) {
        return;
    }

    if (!acquire_analysis_runtime_lock(folder_path)) {
        return;
    }

    stop_analysis = false;
    {
        std::lock_guard<std::mutex> lock(text_cpu_fallback_mutex_);
        text_cpu_fallback_choice_.reset();
    }
    visual_cpu_fallback_choice_.reset();
    continue_without_visual_analysis_choice_.reset();
    if (core_logger) {
        core_logger->info("Starting GUI analysis UI for '{}'.", folder_path);
    }
    update_analyze_button_state(true);
    if (core_logger) {
        core_logger->info("GUI analysis button state updated for '{}'.", folder_path);
    }

    try {
        const bool show_subcategory = use_subcategories_checkbox->isChecked();
        progress_dialog = std::make_unique<CategorizationProgressDialog>(this, this, show_subcategory);
        progress_controller_.set_dialog(progress_dialog.get());
        progress_dialog->show();
        if (core_logger) {
            core_logger->info("GUI analysis progress dialog shown for '{}'.", folder_path);
        }

        analyze_thread = std::thread([this]() {
            try {
                perform_analysis();
            } catch (const std::exception& ex) {
                core_logger->error("Exception during analysis: {}", ex.what());
                post_analysis_failure(std::string("Analysis error: ") + ex.what());
            }
        });
        if (core_logger) {
            core_logger->info("GUI analysis worker thread started for '{}'.", folder_path);
        }
    } catch (const std::exception& ex) {
        release_analysis_runtime_lock();
        update_analyze_button_state(false);
        close_progress_dialog();
        core_logger->error("Could not start analysis: {}", ex.what());
        show_error_dialog(std::string("Could not start analysis: ") + ex.what());
    }
}


void MainApp::on_directory_selected(const QString& path, bool user_initiated)
{
#if defined(Q_OS_WIN)
    remember_recent_network_location(path);
#endif
    path_entry->setText(path);
    settings.set_sort_folder(to_utf8(path));
    if (use_analyzed_folder_as_destination_checkbox &&
        use_analyzed_folder_as_destination_checkbox->isChecked()) {
        settings.set_destination_folder(std::string());
    }
    update_destination_folder_controls();
    statusBar()->showMessage(tr("Folder selected: %1").arg(path), 3000);
    status_is_ready_ = false;
    refresh_active_storage_provider(to_utf8(path), user_initiated);

    if (!user_initiated) {
        focus_file_explorer_on_path(path);
    }

    update_folder_contents(path);
    maybe_suggest_johnny_decimal_plugin_for_current_folder_tree();
}

void MainApp::on_destination_directory_selected(const QString& path)
{
    if (use_analyzed_folder_as_destination_checkbox) {
        use_analyzed_folder_as_destination_checkbox->setChecked(false);
    }
    if (destination_path_entry) {
        destination_path_entry->setText(path);
    }
    const std::string destination_folder = get_destination_folder_path();
    const std::string analysis_folder = get_folder_path();
    settings.set_destination_folder(destination_folder == analysis_folder
                                        ? std::string()
                                        : destination_folder);
    update_destination_folder_controls();
    update_folder_structure_plugin_status(path_entry ? path_entry->text() : QString());
    statusBar()->showMessage(tr("Destination selected: %1").arg(path), 3000);
    status_is_ready_ = false;
    maybe_suggest_johnny_decimal_plugin_for_current_folder_tree();
    schedule_destination_depth_validation();
}

void MainApp::update_destination_folder_controls()
{
    const bool has_legacy_default_toggle = use_analyzed_folder_as_destination_checkbox != nullptr;
    const bool use_analyzed_folder = has_legacy_default_toggle
                                         ? use_analyzed_folder_as_destination_checkbox->isChecked()
                                         : settings.get_destination_folder().empty();
    const bool destination_controls_enabled = !has_legacy_default_toggle || !use_analyzed_folder;
    if (destination_path_entry) {
        if (use_analyzed_folder && path_entry) {
            destination_path_entry->setText(path_entry->text());
        }
        destination_path_entry->setEnabled(destination_controls_enabled);
    }
    if (destination_path_label) {
        destination_path_label->setEnabled(destination_controls_enabled);
    }
    if (destination_browse_button) {
        destination_browse_button->setEnabled(destination_controls_enabled);
    }
}

void MainApp::set_categorization_style(bool use_consistency)
{
    if (!categorization_style_refined_radio || !categorization_style_consistent_radio) {
        return;
    }

    QSignalBlocker blocker_refined(categorization_style_refined_radio);
    QSignalBlocker blocker_consistent(categorization_style_consistent_radio);
    categorization_style_refined_radio->setChecked(!use_consistency);
    categorization_style_consistent_radio->setChecked(use_consistency);
}

void MainApp::apply_whitelist_to_selector()
{
    if (!whitelist_selector) {
        return;
    }
    auto names = whitelist_store.list_names();
    if (names.empty()) {
        whitelist_store.ensure_default_from_legacy(settings.get_allowed_categories(),
                                                   settings.get_allowed_subcategories());
        whitelist_store.save();
        names = whitelist_store.list_names();
    }
    const QString current_active = QString::fromStdString(settings.get_active_whitelist());
    whitelist_selector->blockSignals(true);
    whitelist_selector->clear();
    for (const auto& name : names) {
        whitelist_selector->addItem(QString::fromStdString(name));
    }
    whitelist_selector->setEnabled(use_whitelist_checkbox && use_whitelist_checkbox->isChecked());
    int idx = whitelist_selector->findText(current_active);
    if (idx < 0 && !names.empty()) {
        const QString def = QString::fromStdString(whitelist_store.default_name());
        idx = whitelist_selector->findText(def);
        if (idx < 0) {
            idx = 0;
        }
    }
    if (idx >= 0) {
        whitelist_selector->setCurrentIndex(idx);
        const QString chosen = whitelist_selector->itemText(idx);
        settings.set_active_whitelist(chosen.toStdString());
        if (auto entry = whitelist_store.get(chosen.toStdString())) {
            settings.set_allowed_categories(entry->categories);
            settings.set_allowed_subcategories(entry->subcategories);
            settings.set_allowed_subcategories_by_category(entry->subcategories_by_category);
        }
    }
    whitelist_selector->blockSignals(false);
}

void MainApp::show_whitelist_manager()
{
    if (!whitelist_dialog) {
        whitelist_dialog = std::make_unique<WhitelistManagerDialog>(whitelist_store, this);
        whitelist_dialog->set_on_lists_changed([this]() {
            whitelist_store.load();
            whitelist_store.save();
            apply_whitelist_to_selector();
            sync_whitelists_to_learning_store();
        });
    }
    whitelist_dialog->show();
    whitelist_dialog->raise();
    whitelist_dialog->activateWindow();
}

void MainApp::initialize_whitelists()
{
    whitelist_store.initialize_from_settings(settings);
    sync_whitelists_to_learning_store();
}

void MainApp::sync_whitelists_to_learning_store()
{
    if (!user_learning_store_.is_open()) {
        return;
    }

    std::string error;
    if (!user_learning_store_.remove_taxonomy_candidates_with_source_prefix("whitelist:", &error)) {
        if (core_logger) {
            core_logger->warn("Failed to clear whitelist taxonomy from user learning store: {}", error);
        }
        return;
    }

    std::vector<UserLearningStore::TaxonomyCandidate> candidates;
    for (const auto& name : whitelist_store.list_names()) {
        const auto entry = whitelist_store.get(name);
        if (!entry) {
            continue;
        }
        std::size_t mapped_pair_count = 0;
        for (const auto& [category, subcategories] : entry->subcategories_by_category) {
            mapped_pair_count += subcategories.size();
        }
        candidates.reserve(candidates.size() + entry->categories.size() + mapped_pair_count);
        const std::string source = "whitelist:" + name;
        for (const auto& category : entry->categories) {
            candidates.push_back(UserLearningStore::TaxonomyCandidate{
                category,
                std::string(),
                source
            });
        }
        for (const auto& [category, subcategories] : entry->subcategories_by_category) {
            for (const auto& subcategory : subcategories) {
                candidates.push_back(UserLearningStore::TaxonomyCandidate{
                    category,
                    subcategory,
                    source
                });
            }
        }
    }

    if (candidates.empty()) {
        return;
    }

    if (!user_learning_store_.import_taxonomy_candidates(candidates, &error)) {
        if (core_logger) {
            core_logger->warn("Failed to import whitelist taxonomy into user learning store: {}", error);
        }
    }
}

bool MainApp::ensure_folder_categorization_style(const std::string& folder_path)
{
    const bool desired = settings.get_use_consistency_hints();
    const bool recursive = settings.get_include_subdirectories();
    if (!db_manager.has_categorization_style_conflict(folder_path, desired, recursive)) {
        return true;
    }

    const auto style_label = [](bool value) -> QString {
        return value ? tr("More consistent") : tr("More refined");
    };

    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Recategorize folder?"));
    box.setText(tr("This folder was categorized using the %1 mode. Do you want to recategorize it now using the %2 mode?")
                    .arg(style_label(!desired), style_label(desired)));
    QPushButton* recategorize_button = box.addButton(tr("Recategorize"), QMessageBox::AcceptRole);
    box.addButton(tr("Keep existing"), QMessageBox::RejectRole);
    QPushButton* cancel_button = box.addButton(QMessageBox::Cancel);
    box.exec();

    if (box.clickedButton() == cancel_button) {
        return false;
    }

    if (box.clickedButton() == recategorize_button) {
        if (!db_manager.clear_directory_categorizations(folder_path, recursive)) {
            show_error_dialog(tr("Failed to reset cached categorization for this folder.").toStdString());
            return false;
        }
    }

    return true;
}


void MainApp::ensure_one_checkbox_active(QCheckBox* changed_checkbox)
{
    main_window_state_binder_->ensure_one_checkbox_active(changed_checkbox);
}


void MainApp::update_file_scan_option(FileScanOptions option, bool enabled)
{
    main_window_state_binder_->update_file_scan_option(option, enabled);
}

FileScanOptions MainApp::effective_scan_options() const
{
    return main_window_state_binder_->effective_scan_options();
}

bool MainApp::visual_llm_files_available() const
{
    return main_window_state_binder_->visual_llm_files_available();
}

void MainApp::update_image_analysis_controls()
{
    main_window_state_binder_->update_image_analysis_controls();
}

void MainApp::update_image_only_controls()
{
    main_window_state_binder_->update_image_only_controls();
}

void MainApp::update_document_analysis_controls()
{
    main_window_state_binder_->update_document_analysis_controls();
}

void MainApp::run_llm_selection_dialog_for_visual()
{
    main_window_state_binder_->run_llm_selection_dialog_for_visual();
}

void MainApp::handle_image_analysis_toggle(bool checked)
{
    main_window_state_binder_->handle_image_analysis_toggle(checked);
}


void MainApp::update_analyze_button_state(bool analyzing)
{
    analysis_in_progress_ = analyzing;
    if (analyzing) {
        analyze_button->setText(tr("Stop analyzing"));
        statusBar()->showMessage(tr("Analyzing…"));
        status_is_ready_ = false;
    } else {
        analyze_button->setText(tr("Analyze folder"));
        statusBar()->showMessage(tr("Ready"));
        status_is_ready_ = true;
    }
    if (analyze_button) {
        const bool blocked_by_external_lock = !analyzing && external_analysis_lock_active_;
        analyze_button->setEnabled(!blocked_by_external_lock &&
                                  (analyzing || !destination_depth_blocks_analysis()));
        if (blocked_by_external_lock) {
            statusBar()->showMessage(tr("Analyzing…"));
            status_is_ready_ = false;
        }
    }
    apply_accessibility_metadata();
    if (analyze_button && should_emit_manual_accessibility_events()) {
        QAccessibleEvent button_name_changed(analyze_button, QAccessible::NameChanged);
        QAccessible::updateAccessibility(&button_name_changed);
    }
    update_settings_action_states();
}

void MainApp::start_analysis_runtime_lock_polling()
{
    if (analysis_runtime_lock_timer_) {
        return;
    }
    analysis_runtime_lock_timer_ = new QTimer(this);
    analysis_runtime_lock_timer_->setInterval(2000);
    connect(analysis_runtime_lock_timer_,
            &QTimer::timeout,
            this,
            &MainApp::refresh_analysis_runtime_lock_state);
    analysis_runtime_lock_timer_->start();
    refresh_analysis_runtime_lock_state();
}

void MainApp::refresh_analysis_runtime_lock_state()
{
    if (!analyze_button) {
        return;
    }
    if (analysis_runtime_lease_ || analysis_in_progress_) {
        if (external_analysis_lock_active_) {
            external_analysis_lock_active_ = false;
            update_analyze_button_state(analysis_in_progress_);
        }
        analyze_button->setEnabled(true);
        return;
    }

    AnalysisRuntimeLock::Metadata metadata;
    const bool locked = analysis_runtime_lock_.is_locked(&metadata);
    if (locked == external_analysis_lock_active_) {
        if (locked) {
            analyze_button->setEnabled(false);
            statusBar()->showMessage(tr("Analyzing…"));
            status_is_ready_ = false;
        }
        return;
    }

    external_analysis_lock_active_ = locked;
    if (ui_logger) {
        if (locked) {
            ui_logger->info("Analyze button disabled by shared analysis runtime lock from owner '{}' pid {}.",
                            AnalysisRuntimeLock::owner_to_string(metadata.owner),
                            metadata.pid);
        } else {
            ui_logger->info("Analyze button re-enabled after shared analysis runtime lock was released.");
        }
    }
    update_analyze_button_state(false);
}

bool MainApp::acquire_analysis_runtime_lock(const std::string& folder_path)
{
    refresh_analysis_runtime_lock_state();
    if (external_analysis_lock_active_) {
        return false;
    }

    AnalysisRuntimeLock::Metadata metadata;
    metadata.owner = AnalysisRuntimeLock::Owner::Gui;
    metadata.description = "GUI analysis";

    std::string error;
    auto lease = analysis_runtime_lock_.try_acquire(metadata, &error);
    if (!lease) {
        if (core_logger) {
            core_logger->warn("Could not acquire shared analysis runtime lock for '{}': {}",
                              folder_path,
                              error.empty() ? "unknown error" : error);
        }
        refresh_analysis_runtime_lock_state();
        return false;
    }

    analysis_runtime_lease_.emplace(std::move(*lease));
    external_analysis_lock_active_ = false;
    if (core_logger) {
        core_logger->info("Acquired shared analysis runtime lock for GUI analysis of '{}'.", folder_path);
    }
    return true;
}

void MainApp::release_analysis_runtime_lock()
{
    if (!analysis_runtime_lease_) {
        return;
    }
    analysis_runtime_lease_->release();
    analysis_runtime_lease_.reset();
    if (core_logger) {
        core_logger->info("Released shared analysis runtime lock.");
    }
}

void MainApp::update_results_view_mode()
{
    if (!results_stack) {
        update_folder_structure_plugin_status({});
        return;
    }

    const bool explorer_visible = file_explorer_dock && file_explorer_dock->isVisible();
    const int target_index = explorer_visible ? folder_view_page_index_ : tree_view_page_index_;
    if (target_index >= 0 && target_index < results_stack->count()) {
        results_stack->setCurrentIndex(target_index);
    }

    if (explorer_visible && path_entry) {
        update_folder_contents(path_entry->text());
    } else {
        update_folder_structure_plugin_status({});
    }
}

void MainApp::update_folder_contents(const QString& directory)
{
    if (!folder_contents_model || !folder_contents_view || directory.isEmpty()) {
        update_folder_structure_plugin_status({});
        return;
    }

    QDir dir(directory);
    if (!dir.exists()) {
        update_folder_structure_plugin_status({});
        return;
    }

    update_folder_structure_plugin_status(directory);
    refresh_active_storage_provider(to_utf8(directory), false);

    const bool previous_flag = suppress_folder_view_sync_;
    suppress_folder_view_sync_ = true;

    const QModelIndex new_root = folder_contents_model->setRootPath(directory);
    folder_contents_view->setRootIndex(new_root);
    folder_contents_view->scrollTo(new_root, QAbstractItemView::PositionAtTop);

    folder_contents_view->resizeColumnToContents(0);

    suppress_folder_view_sync_ = previous_flag;
}

void MainApp::update_folder_structure_plugin_status(const QString& directory)
{
    if (!folder_structure_plugin_status_label) {
        return;
    }

    folder_structure_plugin_status_label->clear();
    folder_structure_plugin_status_label->setVisible(false);

    if (settings.get_sorting_mode() != SortingMode::ExistingFolderTree ||
        !folder_structure_plugin_manager_ ||
        !results_stack ||
        results_stack->currentIndex() != folder_view_page_index_) {
        return;
    }

    const auto plugin_profiles = folder_structure_plugin_manager_->installed_profiles();
    if (plugin_profiles.empty()) {
        return;
    }

    const QString normalized_destination =
        normalized_existing_directory_path(QString::fromStdString(get_destination_folder_path()));
    if (normalized_destination.isEmpty()) {
        return;
    }

    try {
        const auto catalog =
            FolderTreeCatalog::Catalog::scan(Utils::utf8_to_path(to_utf8(normalized_destination)));
        const auto inferred_profile =
            FolderStructurePattern::infer_profile(catalog, plugin_profiles);
        if (inferred_profile.matched_plugin_profile_ids.empty()) {
            return;
        }

        QStringList matched_profile_names;
        for (const auto& matched_id : inferred_profile.matched_plugin_profile_ids) {
            const auto match =
                std::find_if(plugin_profiles.begin(), plugin_profiles.end(), [&](const auto& plugin_profile) {
                    return plugin_profile.id == matched_id;
                });
            if (match == plugin_profiles.end()) {
                continue;
            }

            const QString display_name = display_name_for_folder_structure_profile(*match);
            if (!display_name.isEmpty() && !matched_profile_names.contains(display_name)) {
                matched_profile_names.push_back(display_name);
            }
        }

        if (matched_profile_names.empty()) {
            return;
        }

        folder_structure_plugin_status_label->setText(
            tr("Plugin used: %1").arg(matched_profile_names.join(QStringLiteral(", "))));
        folder_structure_plugin_status_label->setToolTip(
            tr("Folder-structure guidance is active for the destination folder."));
        folder_structure_plugin_status_label->setVisible(true);
    } catch (const std::exception& ex) {
        if (core_logger) {
            core_logger->warn("Failed to inspect folder-structure plugin status for destination '{}': {}",
                              to_utf8(normalized_destination),
                              ex.what());
        }
    }
}

void MainApp::rebuild_storage_provider_registry()
{
    storage_provider_registry_.clear();

    auto local_provider = std::make_shared<LocalFsProvider>();
    storage_provider_registry_.register_builtin(local_provider);
    for (auto& provider : storage_plugin_loader_.create_detection_providers()) {
        storage_provider_registry_.register_builtin(std::move(provider));
    }

    if (storage_plugin_manager_) {
        for (auto& provider : storage_plugin_loader_.create_providers_for_installed_plugins(
                 storage_plugin_manager_->installed_plugin_manifests())) {
            storage_provider_registry_.register_builtin(std::move(provider));
        }
    }

    active_storage_provider_ = local_provider;
    results_coordinator.set_storage_provider(*active_storage_provider_);
    db_manager.set_storage_provider(*active_storage_provider_);
}

void MainApp::refresh_active_storage_provider(const std::string& directory_path,
                                              bool allow_support_prompt)
{
    auto detection = storage_provider_registry_.detect(directory_path);
    const auto support = resolve_storage_support(detection);
    if (allow_support_prompt) {
        if (support.state == StorageSupportState::DetectedButPluginNotInstalled) {
            if (maybe_install_storage_support(detection, directory_path)) {
                detection = storage_provider_registry_.detect(directory_path);
            }
        } else if (support.state == StorageSupportState::DetectedButNoPluginExists) {
            maybe_warn_about_storage_detection(detection, directory_path);
        }
    }

    const auto resolved = storage_provider_registry_.resolve_for(directory_path);
    if (!resolved || resolved == active_storage_provider_) {
        if (allow_support_prompt) {
            maybe_notify_storage_provider_switch(detection, directory_path);
        }
        return;
    }

    active_storage_provider_ = resolved;
    results_coordinator.set_storage_provider(*active_storage_provider_);
    db_manager.set_storage_provider(*active_storage_provider_);

    if (core_logger) {
        if (!detection.detection_source.empty()) {
            core_logger->info("Selected storage provider '{}' for '{}' using {}",
                              active_storage_provider_->id(),
                              directory_path,
                              detection.detection_source);
        } else {
            core_logger->info("Selected storage provider '{}' for '{}'",
                              active_storage_provider_->id(),
                              directory_path);
        }
    }

    if (allow_support_prompt) {
        maybe_notify_storage_provider_switch(detection, directory_path);
    }
}

MainApp::StorageSupportResolution MainApp::resolve_storage_support(
    const StorageProviderDetection& detection) const
{
    StorageSupportResolution resolution;
    if (!detection.matched || detection.provider_id.empty() || detection.provider_id == "local_fs") {
        return resolution;
    }

    std::optional<StoragePluginManifest> plugin;
    if (storage_plugin_manager_) {
        plugin = storage_plugin_manager_->find_plugin_for_provider(detection.provider_id);
    }
    if (!plugin.has_value()) {
        plugin = storage_plugin_loader_.find_plugin_for_provider(detection.provider_id);
    }
    resolution.plugin = plugin;

    if (plugin.has_value()) {
        resolution.plugin_supported =
            storage_plugin_manager_ ? storage_plugin_manager_->supports_plugin(plugin->id)
                                    : storage_plugin_loader_.supports_plugin(*plugin);
        resolution.plugin_installed =
            storage_plugin_manager_ && resolution.plugin_supported &&
            storage_plugin_manager_->is_installed(plugin->id);
    }

    if (resolution.plugin_supported && resolution.plugin_installed) {
        resolution.state = StorageSupportState::DetectedAndSupportedViaPlugin;
    } else if (detection.needs_additional_support && resolution.plugin_supported) {
        resolution.state = StorageSupportState::DetectedButPluginNotInstalled;
    } else if (detection.needs_additional_support) {
        resolution.state = StorageSupportState::DetectedButNoPluginExists;
    }

    return resolution;
}

bool MainApp::maybe_install_storage_support(const StorageProviderDetection& detection,
                                            const std::string& directory_path)
{
    if (!storage_plugin_manager_ || !detection.matched || !detection.needs_additional_support) {
        return false;
    }

    const auto support = resolve_storage_support(detection);
    if (support.state != StorageSupportState::DetectedButPluginNotInstalled ||
        !support.plugin.has_value()) {
        return false;
    }
    const auto& plugin = *support.plugin;

    const std::string prompt_key = plugin.id + "|" + directory_path;
    if (prompt_key == last_storage_support_warning_key_) {
        return false;
    }
    last_storage_support_warning_key_ = prompt_key;

    QMessageBox box(this);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(tr("Install Compatibility Support"));
    box.setText(
        tr("Detected a %1 folder.")
            .arg(display_name_for_provider_id(detection.provider_id)));
    box.setInformativeText(
        tr("Install the \"%1\" plugin mode now to enable provider-specific compatibility mode for this folder.")
            .arg(QString::fromStdString(plugin.name)));
    if (!detection.detection_source.empty()) {
        box.setDetailedText(
            tr("Detection source: %1")
                .arg(display_name_for_detection_source(detection.detection_source)));
    }

    auto* install_button = box.addButton(
        tr("Install the %1 plugin mode").arg(QString::fromStdString(plugin.name)),
        QMessageBox::AcceptRole);
    box.setDefaultButton(install_button);
    box.exec();

    if (box.clickedButton() != install_button) {
        return false;
    }

    std::string error;
    if (!storage_plugin_manager_->install(plugin.id, &error)) {
        QMessageBox::warning(this,
                             tr("Install failed"),
                             error.empty()
                                 ? tr("Failed to install compatibility support.")
                                 : QString::fromStdString(error));
        return false;
    }

    rebuild_storage_provider_registry();
    QMessageBox::information(
        this,
        tr("Compatibility Support Installed"),
        tr("Installed \"%1\". The app will now switch to compatibility mode for detected cloud folders.")
            .arg(QString::fromStdString(plugin.name)));
    return true;
}

void MainApp::maybe_warn_about_storage_detection(const StorageProviderDetection& detection,
                                                 const std::string& directory_path)
{
    if (!detection.matched || !detection.needs_additional_support) {
        return;
    }

    const auto support = resolve_storage_support(detection);
    if (support.state != StorageSupportState::DetectedButNoPluginExists) {
        return;
    }

    const std::string warning_key = detection.provider_id + "|" + directory_path;
    if (warning_key == last_storage_support_warning_key_) {
        return;
    }
    last_storage_support_warning_key_ = warning_key;

    const QString provider_name = display_name_for_provider_id(detection.provider_id);
    const QString title = tr("Native Plugin Support Unavailable");
    QString message;
    if (support.plugin.has_value() && !support.plugin_supported) {
        message = tr("A %1 folder has been detected, but the \"%2\" plugin mode is not available on this build. The app will continue in local filesystem mode.")
                      .arg(provider_name, QString::fromStdString(support.plugin->name));
    } else {
        message = tr("A %1 folder has been detected. Sorting on it is not currently supported in native mode via a plugin. The app will continue in local filesystem mode.")
                      .arg(provider_name);
    }
    if (!detection.message.empty()) {
        message += tr("\n\n%1").arg(QString::fromStdString(detection.message));
    }

    if (!detection.detection_source.empty()) {
        QMessageBox box(QMessageBox::Warning,
                        title,
                        message,
                        QMessageBox::Ok,
                        this);
        box.setDetailedText(
            tr("Detection source: %1")
                .arg(display_name_for_detection_source(detection.detection_source)));
        box.exec();
        return;
    }

    QMessageBox::warning(this, title, message);
}

void MainApp::maybe_notify_storage_provider_switch(const StorageProviderDetection& detection,
                                                   const std::string& directory_path)
{
    const auto support = resolve_storage_support(detection);
    if (support.state != StorageSupportState::DetectedAndSupportedViaPlugin ||
        !active_storage_provider_ || active_storage_provider_->id() == "local_fs" ||
        active_storage_provider_->id() != detection.provider_id) {
        return;
    }

    const std::string notice_key = detection.provider_id + "|" + directory_path;
    if (notice_key == last_storage_provider_notice_key_) {
        return;
    }
    last_storage_provider_notice_key_ = notice_key;

    QMessageBox::information(
        this,
        tr("Compatibility Mode Active"),
        detection.detection_source.empty()
            ? tr("Detected a supported cloud folder. The app switched to %1 compatibility mode.")
                  .arg(display_name_for_provider_id(detection.provider_id))
            : tr("Detected a supported cloud folder using %1. The app switched to %2 compatibility mode.")
                  .arg(display_name_for_detection_source(detection.detection_source),
                       display_name_for_provider_id(detection.provider_id)));
}

void MainApp::focus_file_explorer_on_path(const QString& path)
{
    if (!file_system_model || !file_explorer_view || path.isEmpty()) {
        return;
    }

    const QModelIndex index = file_system_model->index(path);
    if (!index.isValid()) {
        return;
    }

    const bool previous_suppress = suppress_explorer_sync_;
    suppress_explorer_sync_ = true;

    std::vector<QModelIndex> parents;
    for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        parents.push_back(parent);
    }
    for (auto it = parents.rbegin(); it != parents.rend(); ++it) {
        file_explorer_view->expand(*it);
    }

    file_explorer_view->setCurrentIndex(index);
    file_explorer_view->expand(index);
    file_explorer_view->scrollTo(index, QAbstractItemView::PositionAtCenter);

    suppress_explorer_sync_ = previous_suppress;
}

void MainApp::show_plugins_dialog()
{
    PluginsDialog dialog(folder_structure_plugin_manager_, storage_plugin_manager_, this);
    dialog.exec();

    update_folder_structure_plugin_status(path_entry ? path_entry->text() : QString());
    rebuild_storage_provider_registry();

    const std::string folder_path = get_folder_path();
    if (!folder_path.empty()) {
        refresh_active_storage_provider(folder_path, false);
    }
}

QString MainApp::johnny_decimal_plugin_page_url()
{
    if (!PluginBuildConfig::commercial_plugin_actions_enabled()) {
        return {};
    }

    if (!folder_structure_plugin_manager_) {
        return QString::fromLatin1(kJohnnyDecimalPluginFallbackUrl);
    }

    if (const auto plugin = folder_structure_plugin_manager_->find_plugin(kJohnnyDecimalPluginId);
        plugin && !plugin->purchase_url.empty()) {
        return QString::fromStdString(plugin->purchase_url);
    }

    return QString::fromLatin1(kJohnnyDecimalPluginFallbackUrl);
}

bool MainApp::refresh_johnny_decimal_plugin_catalog_for_suggestion()
{
    if (!PluginBuildConfig::remote_catalogs_enabled()) {
        return false;
    }

    if (!folder_structure_plugin_manager_) {
        return false;
    }

    std::string refresh_error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool refreshed = folder_structure_plugin_manager_->remote_catalog_configured() &&
                           folder_structure_plugin_manager_->refresh_remote_catalog(&refresh_error);
    QApplication::restoreOverrideCursor();

    if (!refreshed && !refresh_error.empty() && core_logger) {
        core_logger->warn("Failed to refresh Johnny.Decimal plugin catalog for suggestion action: {}", refresh_error);
    }
    return refreshed;
}

bool MainApp::install_johnny_decimal_plugin_from_suggestion()
{
    if (!PluginBuildConfig::commercial_plugin_actions_enabled()) {
        return false;
    }

    if (!folder_structure_plugin_manager_) {
        return false;
    }

    refresh_johnny_decimal_plugin_catalog_for_suggestion();

    const auto plugin = folder_structure_plugin_manager_->find_plugin(kJohnnyDecimalPluginId);
    if (!plugin || !plugin->has_remote_package()) {
        QMessageBox package_unavailable(this);
        package_unavailable.setIcon(QMessageBox::Information);
        package_unavailable.setWindowTitle(tr("Plugin package unavailable"));
        package_unavailable.setText(
            tr("The %1 plugin package is not available from the plugin catalog yet.")
                .arg(FolderStructureUiText::numbered_folder_tools_name()));
        package_unavailable.setInformativeText(tr("Open the plugin page instead?"));
        auto* open_page_button = package_unavailable.addButton(tr("Open Plugin Page"), QMessageBox::AcceptRole);
        package_unavailable.addButton(QMessageBox::Cancel);
        package_unavailable.exec();
        if (package_unavailable.clickedButton() == open_page_button) {
            QDesktopServices::openUrl(QUrl(johnny_decimal_plugin_page_url()));
            return true;
        }
        return false;
    }

    const auto result =
        install_folder_structure_plugin_from_catalog(this, folder_structure_plugin_manager_, kJohnnyDecimalPluginId);
    if (result != FolderStructurePluginInstallFlowResult::Installed) {
        return false;
    }

    QMessageBox::information(
        this,
        tr("Plugin installed"),
        tr("%1 is installed. Run the analysis again to use the new folder guidance.")
            .arg(FolderStructureUiText::numbered_folder_tools_name()));
    return true;
}

bool MainApp::enable_johnny_decimal_plugin_from_suggestion()
{
    if (!folder_structure_plugin_manager_) {
        return false;
    }

    std::string error;
    if (!folder_structure_plugin_manager_->set_enabled(kJohnnyDecimalPluginId, true, &error)) {
        QMessageBox::warning(this,
                             tr("Enable failed"),
                             error.empty()
                                 ? tr("Failed to enable %1.").arg(FolderStructureUiText::numbered_folder_tools_name())
                                 : QString::fromStdString(error));
        return false;
    }

    QMessageBox::information(
        this,
        tr("Plugin enabled"),
        tr("%1 is enabled. Run the analysis again to use the folder guidance.")
            .arg(FolderStructureUiText::numbered_folder_tools_name()));
    return true;
}

bool MainApp::should_offer_johnny_decimal_plugin_for_root(const QString& root) const
{
    if (settings.get_sorting_mode() != SortingMode::ExistingFolderTree ||
        settings.get_hide_johnny_decimal_plugin_suggestion()) {
        return false;
    }

    bool johnny_decimal_installed = false;
    if (folder_structure_plugin_manager_) {
        johnny_decimal_installed =
            folder_structure_plugin_manager_->is_installed(kJohnnyDecimalPluginId);
        if (johnny_decimal_installed &&
            folder_structure_plugin_manager_->is_enabled(kJohnnyDecimalPluginId)) {
            return false;
        }
    }

    if (!johnny_decimal_installed &&
        !PluginBuildConfig::commercial_plugin_actions_enabled()) {
        return false;
    }

    const QString normalized_root = normalized_existing_directory_path(root);
    if (normalized_root.isEmpty()) {
        return false;
    }

    const auto catalog =
        FolderTreeCatalog::Catalog::scan(Utils::utf8_to_path(to_utf8(normalized_root)));
    const auto profile = FolderStructurePattern::infer_profile(catalog);
    return profile.has_johnny_decimal_like_ranges;
}

void MainApp::maybe_recommend_existing_folder_llm()
{
    const auto choice = settings.get_llm_choice();
    if (settings.get_sorting_mode() != SortingMode::ExistingFolderTree
        || choice == LLMChoice::Unset
        || is_recommended_for_existing_folder_sorting(choice)) {
        return;
    }

    QMessageBox dialog(QMessageBox::Information,
                       tr("Recommended model for existing folders"),
                       tr("Not all LLMs handle existing folder structures equally well. "
                          "We recommend Qwen3.5 4B for the best results when choosing destination folders.\n\n"
                          "Gemma 1.1 7B and LLMs accessed through an API are also suitable options.\n\n"
                          "You can continue with your current model or change it in Select LLM."),
                       QMessageBox::Ok,
                       this);
    dialog.setObjectName(QStringLiteral("existingFolderLlmRecommendation"));
    dialog.exec();
}

void MainApp::maybe_suggest_johnny_decimal_plugin_for_current_folder_tree()
{
    if (settings.get_sorting_mode() != SortingMode::ExistingFolderTree) {
        return;
    }

    const QString normalized_destination =
        normalized_existing_directory_path(QString::fromStdString(get_destination_folder_path()));
    if (normalized_destination.isEmpty()) {
        return;
    }

    const std::string root_key = to_utf8(normalized_destination);
    if (root_key == last_johnny_decimal_plugin_suggestion_root_) {
        return;
    }
    last_johnny_decimal_plugin_suggestion_root_ = root_key;

    if (!should_offer_johnny_decimal_plugin_for_root(normalized_destination)) {
        return;
    }

    if (core_logger) {
        core_logger->info("Offering Johnny.Decimal folder-structure plugin for destination '{}'", root_key);
    }
    maybe_show_johnny_decimal_plugin_suggestion(tr("destination folder"));
}

bool MainApp::maybe_show_johnny_decimal_plugin_suggestion(const QString& matched_folder_description)
{
    if (settings.get_hide_johnny_decimal_plugin_suggestion()) {
        return false;
    }

    const bool johnny_decimal_installed =
        folder_structure_plugin_manager_ &&
        folder_structure_plugin_manager_->is_installed(kJohnnyDecimalPluginId);
    if (!johnny_decimal_installed &&
        !PluginBuildConfig::commercial_plugin_actions_enabled()) {
        return false;
    }

    if (johnny_decimal_installed &&
        folder_structure_plugin_manager_->is_enabled(kJohnnyDecimalPluginId)) {
        return false;
    }

    bool handled = false;
    run_on_ui_blocking([this, &handled, matched_folder_description]() {
        if (settings.get_hide_johnny_decimal_plugin_suggestion()) {
            return;
        }

        const bool installed =
            folder_structure_plugin_manager_ &&
            folder_structure_plugin_manager_->is_installed(kJohnnyDecimalPluginId);
        const bool enabled =
            installed && folder_structure_plugin_manager_->is_enabled(kJohnnyDecimalPluginId);
        if (!installed && !PluginBuildConfig::commercial_plugin_actions_enabled()) {
            return;
        }
        if (enabled) {
            return;
        }

        QMessageBox dialog(this);
        const auto plugin_name = FolderStructureUiText::numbered_folder_tools_name();
        dialog.setWindowTitle((installed ? tr("%1: disabled") : tr("%1: available")).arg(plugin_name));
        dialog.setIcon(QMessageBox::Information);
        dialog.setText(matched_folder_description.isEmpty()
                           ? tr("This folder looks like a Johnny.Decimal archive.")
                           : tr("The %1 looks like a Johnny.Decimal archive.")
                                 .arg(matched_folder_description));

        QPushButton* primary_button = nullptr;
        QPushButton* obtain_button = nullptr;
        QPushButton* suppress_button = nullptr;
        if (installed) {
            dialog.setInformativeText(
                tr("%1 is installed but disabled. Enable it to load its folder guidance.").arg(plugin_name));
            primary_button = dialog.addButton(tr("Enable"), QMessageBox::AcceptRole);
            dialog.addButton(tr("Ignore"), QMessageBox::RejectRole);
            suppress_button = dialog.addButton(tr("Do not suggest"), QMessageBox::DestructiveRole);
        } else {
            dialog.setInformativeText(
                tr("%1 can add dedicated starter folders and routing guidance.").arg(plugin_name));
            primary_button = dialog.addButton(tr("Activate / Install..."), QMessageBox::AcceptRole);
            if (PluginBuildConfig::commercial_plugin_actions_enabled()) {
                obtain_button = dialog.addButton(tr("Read More"), QMessageBox::ActionRole);
            }
            dialog.addButton(tr("Later"), QMessageBox::RejectRole);
            suppress_button = dialog.addButton(tr("Not interested"), QMessageBox::DestructiveRole);
        }
        dialog.setDefaultButton(primary_button);

        dialog.exec();

        if (dialog.clickedButton() == primary_button) {
            handled = installed
                          ? enable_johnny_decimal_plugin_from_suggestion()
                          : install_johnny_decimal_plugin_from_suggestion();
            return;
        }

        if (obtain_button && dialog.clickedButton() == obtain_button) {
            refresh_johnny_decimal_plugin_catalog_for_suggestion();
            QDesktopServices::openUrl(QUrl(johnny_decimal_plugin_page_url()));
            handled = true;
            return;
        }

        if (dialog.clickedButton() == suppress_button) {
            settings.set_hide_johnny_decimal_plugin_suggestion(true);
            if (!settings.save() && core_logger) {
                core_logger->warn("Failed to save Johnny.Decimal plugin suggestion suppression setting");
            }
        }
    });
    return handled;
}

void MainApp::open_windows_explorer_extension_install_page()
{
    std::string error;
    if (!explorer_extension_manager_.open_install_page(&error)) {
        QMessageBox::warning(this,
                             tr("Windows Explorer Extension"),
                             error.empty()
                                 ? tr("Could not open the Windows Explorer Extension download page.")
                                 : QString::fromStdString(error));
        return;
    }
    refresh_windows_explorer_extension_actions();
}

void MainApp::open_windows_explorer_extension_settings()
{
    std::string error;
    if (!explorer_extension_manager_.open_settings(&error)) {
        QMessageBox::warning(this,
                             tr("Windows Explorer Extension"),
                             error.empty()
                                 ? tr("Could not open the Windows Explorer Extension settings.")
                                 : QString::fromStdString(error));
        return;
    }
    refresh_windows_explorer_extension_actions();
}

void MainApp::open_windows_explorer_extension_activity_window()
{
    std::string error;
    if (!explorer_extension_manager_.open_activity_window(&error)) {
        QMessageBox::warning(this,
                             tr("Windows Explorer Extension"),
                             error.empty()
                                 ? tr("Could not open the Windows Explorer Extension activity window.")
                                 : QString::fromStdString(error));
        return;
    }
    refresh_windows_explorer_extension_actions();
}

void MainApp::refresh_windows_explorer_extension_actions()
{
    const ExplorerExtensionManager::Status status = explorer_extension_manager_.inspect();
    const bool installed = status.state == ExplorerExtensionManager::State::Installed;
    const bool repair_needed = status.state == ExplorerExtensionManager::State::InstalledNeedsRepair;
    const bool show_install = status.state == ExplorerExtensionManager::State::NotInstalled ||
                              repair_needed;

    if (windows_explorer_extension_install_action) {
        windows_explorer_extension_install_action->setVisible(show_install);
        windows_explorer_extension_install_action->setEnabled(show_install);
        windows_explorer_extension_install_action->setText(
            repair_needed
                ? tr("Install or Repair Windows Explorer Extension...")
                : tr("Install Windows Explorer Extension..."));
    }
    if (windows_explorer_extension_settings_action) {
        windows_explorer_extension_settings_action->setVisible(installed);
        windows_explorer_extension_settings_action->setEnabled(installed);
    }
    if (windows_explorer_extension_activity_action) {
        windows_explorer_extension_activity_action->setVisible(installed);
        windows_explorer_extension_activity_action->setEnabled(installed);
    }
    if (windows_explorer_extension_menu && windows_explorer_extension_menu->menuAction()) {
        windows_explorer_extension_menu->menuAction()->setVisible(installed);
        windows_explorer_extension_menu->menuAction()->setEnabled(installed);
    }
}

void MainApp::record_categorized_metrics(int count)
{
    if (test_mode_) {
        return;
    }
    record_categorized_metrics_impl(
        settings,
        donation_prompt_active_,
        count,
        [this](int total) { return show_support_prompt_dialog(total); });
}

void MainApp::undo_last_run()
{
    const auto latest = undo_manager_.latest_plan_path();
    if (!latest) {
        show_error_dialog("No undo plans available.");
        return;
    }

    QMessageBox box(this);
    box.setWindowTitle(tr("Undo last run"));
    box.setText(tr("This will attempt to move files back to their original locations based on the last run.\n\nPlan file: %1")
                    .arg(*latest));
    box.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Ok) {
        return;
    }

    const auto res = undo_manager_.undo_plan(*latest);
    QString summary = tr("Restored %1 file(s). Skipped %2.").arg(res.restored).arg(res.skipped);
    if (!res.details.isEmpty()) {
        summary.append("\n");
        summary.append(res.details.join("\n"));
    }

    QMessageBox::information(this, tr("Undo complete"), summary);
    if (ui_logger) {
        ui_logger->info(summary.toStdString());
    }
    if (res.restored > 0) {
        QFile::remove(*latest);
    }
}

void MainApp::show_review_history_dialog()
{
    if (!active_storage_provider_) {
        show_error_dialog("No storage provider is available for history undo.");
        return;
    }
    if (!review_history_store_.is_open()) {
        show_error_dialog("The review history database is not available.");
        return;
    }

    ReviewHistoryDialog dialog(review_history_store_, *active_storage_provider_, this);
    dialog.exec();
}

void MainApp::open_review_history_dialog()
{
    show_review_history_dialog();
}

void MainApp::open_cache_cleanup_dialog()
{
    show_cache_cleanup_dialog();
}

bool MainApp::perform_undo_from_plan(const QString& plan_path)
{
    const auto res = undo_manager_.undo_plan(plan_path);
    QString summary = tr("Restored %1 file(s). Skipped %2.").arg(res.restored).arg(res.skipped);
    if (!res.details.isEmpty()) {
        summary.append("\n");
        summary.append(res.details.join("\n"));
    }
    QMessageBox::information(this, tr("Undo complete"), summary);
    return res.restored > 0;
}

MainApp::SupportPromptResult MainApp::show_support_prompt_dialog(int total_files)
{
    QMessageBox box(this);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(QObject::tr("Support %1").arg(app_display_name()));

#ifdef _WIN32
    const QString headline = tr("You have categorized %1 files with AI File Sorter.")
                                 .arg(total_files);
    const QString details = tr("You can support continued development by buying the File Explorer extension, or by making a donation. "
                               "The extension adds AI File Sorter actions to File Explorer's right-click menu.");
    const QString code_note = tr("Already donated? Click \"I have already donated\" to enter your donation code. "
                                 "This reminder will not be shown again after you donate or while the File Explorer extension is installed.");
#else
    const QString headline = tr("Thank you for using AI File Sorter! You have categorized %1 files thus far. I, the author, really hope this app has been useful for you.")
                                 .arg(total_files);
    const QString details = tr("AI File Sorter takes hundreds of hours of development, feature work, support replies, and ongoing costs. "
                               "If the app saves you time or brings value, please consider supporting it so it can keep improving.");
    const QString code_note = tr("Already donated? Click \"I have already donated\" to enter your donation code and permanently disable this reminder.");
#endif

    box.setText(headline);
    box.setInformativeText(details + QStringLiteral("\n\n") + code_note);

#ifdef _WIN32
    auto* extension_btn = box.addButton(tr("Buy File Explorer Extension"), QMessageBox::ActionRole);
    auto* donate_btn = box.addButton(tr("Donate instead"), QMessageBox::ActionRole);
#else
    auto* donate_btn = box.addButton(tr("Donate to permanently hide the donation dialog"), QMessageBox::ActionRole);
#endif
    auto* later_btn = box.addButton(tr("I'm not yet sure"), QMessageBox::ActionRole);
    auto* donated_btn = box.addButton(tr("I have already donated"), QMessageBox::ActionRole);

    const auto apply_button_style = [](QAbstractButton* button,
                                       const QString& background,
                                       const QString& hover,
                                       const QString& text_color,
                                       int font_weight,
                                       const QString& border) {
        if (!button) {
            return;
        }
        button->setStyleSheet(QStringLiteral(
            "QPushButton {"
            "  background-color: %1;"
            "  color: %2;"
            "  padding: 6px 18px;"
            "  border: %5;"
            "  border-radius: 14px;"
            "  font-weight: %3;"
            "}"
            "QPushButton:hover {"
            "  background-color: %4;"
            "}"
            "QPushButton:pressed {"
            "  background-color: %4;"
            "  opacity: 0.9;"
            "}"
        ).arg(background,
              text_color,
              QString::number(font_weight),
              hover,
              border));
    };

#ifdef _WIN32
    apply_button_style(extension_btn,
                       QStringLiteral("#007aff"),
                       QStringLiteral("#005ec7"),
                       QStringLiteral("white"),
                       800,
                       QStringLiteral("2px solid #005ec7"));
    const QString neutral_bg = QStringLiteral("#bdc3c7");
    const QString neutral_hover = QStringLiteral("#95a5a6");
    apply_button_style(donate_btn,
                       neutral_bg,
                       neutral_hover,
                       QStringLiteral("#1f1f1f"),
                       500,
                       QStringLiteral("none"));
#else
    apply_button_style(donate_btn,
                       QStringLiteral("#007aff"),
                       QStringLiteral("#005ec7"),
                       QStringLiteral("white"),
                       800,
                       QStringLiteral("2px solid #005ec7"));
    const QString neutral_bg = QStringLiteral("#bdc3c7");
    const QString neutral_hover = QStringLiteral("#95a5a6");
#endif
    apply_button_style(later_btn,
                       neutral_bg,
                       neutral_hover,
                       QStringLiteral("#1f1f1f"),
                       500,
                       QStringLiteral("none"));
    apply_button_style(donated_btn,
                       neutral_bg,
                       neutral_hover,
                       QStringLiteral("#1f1f1f"),
                       500,
                       QStringLiteral("none"));

    if (auto* button_box = box.findChild<QDialogButtonBox*>()) {
        button_box->setCenterButtons(true);
        button_box->setLayoutDirection(Qt::LeftToRight);
        if (auto* layout = qobject_cast<QBoxLayout*>(button_box->layout())) {
            int insert_index = layout->count();
            for (int i = 0; i < layout->count(); ++i) {
                if (auto* item = layout->itemAt(i); item && item->widget() &&
                    qobject_cast<QAbstractButton*>(item->widget())) {
                    insert_index = i;
                    break;
                }
            }

#ifdef _WIN32
            layout->removeWidget(extension_btn);
#endif
            layout->removeWidget(donate_btn);
            layout->removeWidget(later_btn);
            layout->removeWidget(donated_btn);

#ifdef _WIN32
            layout->insertWidget(insert_index++, extension_btn);
#endif
            layout->insertWidget(insert_index++, donate_btn);
            layout->insertWidget(insert_index++, donated_btn);
            layout->insertWidget(insert_index, later_btn);
        }
    }

#ifdef _WIN32
    extension_btn->setAutoDefault(true);
    extension_btn->setDefault(true);
    donate_btn->setAutoDefault(false);
    extension_btn->setFocus();
    box.setDefaultButton(extension_btn);
#else
    donate_btn->setAutoDefault(true);
    donate_btn->setDefault(true);
    donate_btn->setFocus();
    box.setDefaultButton(donate_btn);
#endif
    later_btn->setAutoDefault(false);
    donated_btn->setAutoDefault(false);
    box.exec();

    const QAbstractButton* clicked = box.clickedButton();
    auto prompt_for_donation_code = [this]() -> SupportPromptResult {
        SupportCodeManager support_codes(Utils::utf8_to_path(settings.get_config_dir()));
        while (true) {
            bool accepted = false;
            const QString code = QInputDialog::getText(
                this,
                tr("Donation code"),
                tr("Enter the donation code generated after your donation.\n"
                   "A valid code will permanently hide this support reminder."),
                QLineEdit::Normal,
                QString(),
                &accepted);
            if (!accepted) {
                return SupportPromptResult::NotSure;
            }

            if (support_codes.redeem_code(to_utf8(code))) {
                return SupportPromptResult::Support;
            }

            QMessageBox::warning(
                this,
                tr("Invalid donation code"),
                tr("The donation code is invalid. Please try again or press Cancel."));
        }
    };

#ifdef _WIN32
    if (clicked == extension_btn) {
        open_windows_explorer_extension_install_page();
        return SupportPromptResult::NotSure;
    }
#endif
    if (clicked == donate_btn) {
        if (!MainAppHelpActions::open_support_page()) {
            QMessageBox::information(
                this,
                tr("Open donation page"),
                tr("Could not open your browser automatically.\nPlease open this link manually:\n%1")
                    .arg(MainAppHelpActions::support_page_url()));
        }
        return prompt_for_donation_code();
    }
    if (clicked == donated_btn) {
        return prompt_for_donation_code();
    }
    return SupportPromptResult::NotSure;
}


void MainApp::handle_analysis_finished()
{
    update_analyze_button_state(false);

    if (analyze_thread.joinable()) {
        analyze_thread.join();
    }
    release_analysis_runtime_lock();

    close_progress_dialog();

    stop_analysis = false;

    if (new_files_to_sort.empty()) {
        handle_no_files_to_sort();
        return;
    }

    populate_tree_view(new_files_to_sort);
    show_results_dialog(new_files_to_sort);
}

void MainApp::handle_analysis_cancelled()
{
    update_analyze_button_state(false);

    if (analyze_thread.joinable()) {
        analyze_thread.join();
    }
    release_analysis_runtime_lock();

    close_progress_dialog();

    stop_analysis = false;
    statusBar()->showMessage(tr("Analysis cancelled"), 4000);
}


void MainApp::handle_analysis_failure(const std::string& message)
{
    update_analyze_button_state(false);
    if (analyze_thread.joinable()) {
        analyze_thread.join();
    }
    release_analysis_runtime_lock();

    schedule_destination_depth_validation();
    close_progress_dialog();
    stop_analysis = false;
    show_error_dialog(message);
}


void MainApp::handle_no_files_to_sort()
{
    show_error_dialog(ERR_NO_FILES_TO_CATEGORIZE);
}


void MainApp::populate_tree_view(const std::vector<CategorizedFile>& files)
{
    tree_model->removeRows(0, tree_model->rowCount());

    for (const auto& file : files) {
        QList<QStandardItem*> row;
        auto* file_item = new QStandardItem(QString::fromStdString(file.file_name));
        auto* type_item = new QStandardItem(file.type == FileType::Directory ? tr("Directory") : tr("File"));
        type_item->setData(file.type == FileType::Directory ? QStringLiteral("D") : QStringLiteral("F"), Qt::UserRole);
        auto* category_item = new QStandardItem(QString::fromStdString(file.category));
        auto* subcategory_item = new QStandardItem(QString::fromStdString(file.subcategory));
        auto* status_item = new QStandardItem(tr("Ready"));
        status_item->setData(QStringLiteral("ready"), Qt::UserRole);
        row << file_item << type_item << category_item << subcategory_item << status_item;
        tree_model->appendRow(row);
    }
}



void MainApp::close_progress_dialog()
{
    progress_controller_.set_dialog(nullptr);
    if (!progress_dialog) {
        return;
    }

    progress_dialog->hide();
    progress_dialog.reset();
}

void MainApp::append_progress(const std::string& message)
{
    progress_controller_.append_message(message);
}

bool MainApp::should_show_progress_message_in_dialog(const std::string& message) const
{
    return progress_controller_.should_show_message_in_dialog(message);
}

void MainApp::configure_progress_stages(const std::vector<CategorizationProgressDialog::StagePlan>& stages)
{
    progress_controller_.configure_stages(stages);
}

void MainApp::set_progress_stage_items(CategorizationProgressDialog::StageId stage_id,
                                       const std::vector<FileEntry>& items)
{
    progress_controller_.set_stage_items(stage_id, items);
}

void MainApp::set_progress_active_stage(CategorizationProgressDialog::StageId stage_id)
{
    progress_controller_.set_active_stage(stage_id);
}

void MainApp::mark_progress_stage_item_in_progress(CategorizationProgressDialog::StageId stage_id,
                                                   const FileEntry& entry)
{
    progress_controller_.mark_stage_item_in_progress(stage_id, entry);
}

void MainApp::mark_progress_stage_item_completed(CategorizationProgressDialog::StageId stage_id,
                                                 const FileEntry& entry)
{
    progress_controller_.mark_stage_item_completed(stage_id, entry);
}

void MainApp::mark_progress_stage_item_skipped(CategorizationProgressDialog::StageId stage_id,
                                               const FileEntry& entry)
{
    progress_controller_.mark_stage_item_skipped(stage_id, entry);
}

bool MainApp::should_abort_analysis() const
{
    return stop_analysis.load();
}

void MainApp::prune_empty_cached_entries_for(const std::string& directory_path)
{
    const std::vector<CategorizedFile> cleared =
        categorization_service.prune_empty_cached_entries(directory_path);
    if (cleared.empty()) {
        return;
    }

    if (core_logger) {
        core_logger->warn("Cleared {} cached categorization entr{} with empty values for '{}'",
                          cleared.size(),
                          cleared.size() == 1 ? "y" : "ies",
                          directory_path);
        for (const auto& entry : cleared) {
            core_logger->warn("  - {}", entry.file_name);
        }
    }
    std::string reason = "Cached category was empty. The item will be analyzed again.";
    if (!using_local_llm) {
        reason += " Configure your remote API key before analyzing.";
    }
    notify_recategorization_reset(cleared, reason);
}

void MainApp::log_cached_highlights()
{
    if (already_categorized_files.empty()) {
        return;
    }
    append_progress(to_utf8(tr("[ARCHIVE] Already categorized highlights:")));
    for (const auto& file_entry : already_categorized_files) {
        const QString type_label = file_entry.type == FileType::Directory ? tr("Directory") : tr("File");
        const QString sub = file_entry.subcategory.empty()
            ? QStringLiteral("-")
            : QString::fromStdString(file_entry.subcategory);
        append_progress(to_utf8(QStringLiteral("  - [%1] %2 -> %3 / %4")
                                    .arg(type_label,
                                         QString::fromStdString(file_entry.file_name),
                                         QString::fromStdString(file_entry.category),
                                         sub)));
    }
}

void MainApp::log_pending_queue()
{
    if (!progress_dialog) {
        return;
    }

    if (files_to_categorize.empty()) {
        append_progress(to_utf8(tr("[DONE] No files to categorize.")));
        return;
    }

    append_progress(to_utf8(tr("[QUEUE] Items waiting for categorization:")));
    for (const auto& file_entry : files_to_categorize) {
        const QString type_label = file_entry.type == FileType::Directory ? tr("Directory") : tr("File");
        append_progress(to_utf8(QStringLiteral("  - [%1] %2")
                                    .arg(type_label, QString::fromStdString(file_entry.file_name))));
    }
}

AnalysisWorkflowContext MainApp::make_analysis_workflow_context()
{
    return AnalysisWorkflowContext{
        settings,
        db_manager,
        categorization_service,
        results_coordinator,
        core_logger,
        using_local_llm,
        already_categorized_files,
        new_files_with_categories,
        files_to_categorize,
        new_files_to_sort,
        stop_analysis,
        text_cpu_fallback_choice_,
        [this]() { return get_folder_path(); },
        [](const char* text) { return AnalysisProgressTranslation::translate(text); },
        [this]() { return should_abort_analysis(); },
        [this](const std::string& message) { append_progress(message); },
        [this](const std::string& directory_path) { prune_empty_cached_entries_for(directory_path); },
        [this]() { log_cached_highlights(); },
        [this]() { log_pending_queue(); },
        [this]() { return effective_scan_options(); },
        [](std::vector<FileEntry>&) {},
        []() {},
        [this]() { return maybe_show_johnny_decimal_plugin_suggestion(); },
        [this](const std::vector<AnalysisWorkflowContext::StagePlan>& stages) {
            configure_progress_stages(stages);
        },
        [this](AnalysisWorkflowContext::StageId stage_id, const std::vector<FileEntry>& items) {
            set_progress_stage_items(stage_id, items);
        },
        [this](AnalysisWorkflowContext::StageId stage_id) { set_progress_active_stage(stage_id); },
        [this](AnalysisWorkflowContext::StageId stage_id, const FileEntry& entry) {
            mark_progress_stage_item_in_progress(stage_id, entry);
        },
        [this](AnalysisWorkflowContext::StageId stage_id, const FileEntry& entry) {
            mark_progress_stage_item_completed(stage_id, entry);
        },
        [this](AnalysisWorkflowContext::StageId stage_id, const FileEntry& entry) {
            mark_progress_stage_item_skipped(stage_id, entry);
        },
        [this]() { return make_llm_client(); },
        [this]() { return should_log_prompts(); },
        true,
        [this](const std::string& reason) { return prompt_visual_cpu_fallback(reason); },
        [this](const std::string& reason) { return prompt_continue_without_visual_analysis(reason); },
        [this](const CategorizedFile& entry, const std::string& reason) {
            notify_recategorization_reset(entry, reason);
        }};
}

void MainApp::perform_analysis()
{
    const AnalysisRunResult result =
        AnalysisCoordinator(make_analysis_workflow_context()).execute();
    const QPointer<MainApp> app(this);

    QMetaObject::invokeMethod(
        this,
        [app, result]() {
            if (!app) {
                return;
            }

            switch (result.status) {
            case AnalysisRunStatus::Completed:
                app->handle_analysis_finished();
                break;
            case AnalysisRunStatus::Cancelled:
                app->handle_analysis_cancelled();
                break;
            case AnalysisRunStatus::Failed:
                app->handle_analysis_failure(result.error_message);
                break;
            }
        },
        Qt::QueuedConnection);
}


void MainApp::run_consistency_pass()
{
    if (stop_analysis.load() || already_categorized_files.empty()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(text_cpu_fallback_mutex_);
        text_cpu_fallback_choice_.reset();
    }

    auto progress_sink = [this](const std::string& message) { append_progress(message); };

    consistency_pass_service.run(
        already_categorized_files,
        new_files_with_categories,
        [this]() { return make_llm_client(); },
        stop_analysis,
        settings.get_category_language(),
        progress_sink);
}

void MainApp::handle_development_prompt_logging(bool checked)
{
    if (!development_mode_) {
        if (development_prompt_logging_action) {
            QSignalBlocker blocker(development_prompt_logging_action);
            development_prompt_logging_action->setChecked(false);
        }
        development_prompt_logging_enabled_ = false;
        apply_development_logging();
        return;
    }

    development_prompt_logging_enabled_ = checked;
    settings.set_development_prompt_logging(checked);
    apply_development_logging();
}

void MainApp::run_large_whitelist_llm_test()
{
    if (!test_mode_) {
        return;
    }
    if (analysis_in_progress_ || analyze_thread.joinable()) {
        QMessageBox::information(this,
                                 tr("Test mode"),
                                 tr("An analysis is already running. Stop it before starting a test preset."));
        return;
    }

    const auto preset = WhitelistTestFixtures::large_whitelist_preset();
    const auto sample_dir = Utils::utf8_to_path(runtime_data_dir_) /
                            "large_whitelist_llm_samples";

    try {
        WhitelistTestFixtures::write_sample_files(sample_dir, preset);
    } catch (const std::exception& ex) {
        show_error_dialog(fmt::format("Could not prepare the large whitelist test preset: {}", ex.what()));
        return;
    }

    QString expected;
    for (const auto& sample : preset.files) {
        expected += QStringLiteral("- %1 -> %2\n")
                        .arg(QString::fromStdString(sample.file_name),
                             QString::fromStdString(sample.expected_category));
    }

    QMessageBox confirm(this);
    confirm.setIcon(QMessageBox::Question);
    confirm.setWindowTitle(tr("Run large whitelist LLM test?"));
    confirm.setText(tr("This will configure a temporary large whitelist, create sample files, "
                       "and run the normal analysis flow with the currently selected real LLM."));
    confirm.setInformativeText(tr("Previous cached results for this sample folder will be cleared so the "
                                  "LLM is called again.\n\nThe sample folder is:\n%1\n\nExpected broad categories:\n%2")
                                   .arg(QString::fromStdString(Utils::path_to_utf8(sample_dir)),
                                        expected.trimmed()));
    QPushButton* run_button = confirm.addButton(tr("Run test"), QMessageBox::AcceptRole);
    confirm.addButton(QMessageBox::Cancel);
    confirm.exec();
    if (confirm.clickedButton() != run_button) {
        return;
    }

    whitelist_store.set(preset.whitelist_name,
                        WhitelistEntry{
                            preset.categories,
                            preset.subcategories,
                            preset.subcategories_by_category
                        });
    settings.set_active_whitelist(preset.whitelist_name);
    settings.set_allowed_categories(preset.categories);
    settings.set_allowed_subcategories(preset.subcategories);
    settings.set_allowed_subcategories_by_category(preset.subcategories_by_category);
    settings.set_use_whitelist(true);
    settings.set_use_subcategories(true);
    settings.set_use_consistency_hints(false);
    settings.set_categorize_files(true);
    settings.set_categorize_directories(false);
    settings.set_include_subdirectories(false);
    settings.set_analyze_images_by_content(false);
    settings.set_process_images_only(false);
    settings.set_offer_rename_images(false);
    settings.set_rename_images_only(false);
    settings.set_analyze_documents_by_content(false);
    settings.set_process_documents_only(false);
    settings.set_offer_rename_documents(false);
    settings.set_rename_documents_only(false);
    settings.set_sort_folder(Utils::path_to_utf8(sample_dir));
    settings.set_destination_folder(std::string());

    const std::string sample_dir_text = Utils::path_to_utf8(sample_dir);
    if (!db_manager.clear_directory_categorizations(sample_dir_text, true)) {
        show_error_dialog("Could not clear previous cached results for the large whitelist test preset.");
        return;
    }

    sync_settings_to_ui();
    on_directory_selected(QString::fromStdString(sample_dir_text), false);
    statusBar()->showMessage(tr("Running large whitelist LLM test…"), 4000);
    on_analyze_clicked();
}

void MainApp::request_stop_analysis()
{
    stop_analysis = true;
    statusBar()->showMessage(tr("Cancelling analysis…"), 4000);
    status_is_ready_ = false;
}

bool MainApp::prompt_text_cpu_fallback(const std::string& reason)
{
    std::lock_guard<std::mutex> lock(text_cpu_fallback_mutex_);
    if (text_cpu_fallback_choice_.has_value()) {
        return text_cpu_fallback_choice_.value();
    }

    auto show_dialog = [this]() -> bool {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(tr("Switch local AI to CPU?"));
        box.setText(tr("The local model encountered a GPU error or ran out of memory."));
        box.setInformativeText(tr("Retry on CPU instead? Cancel will stop this analysis."));
        box.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Ok);
        return box.exec() == QMessageBox::Ok;
    };

    bool decision = false;
    if (QThread::currentThread() == thread()) {
        decision = show_dialog();
    } else {
        QMetaObject::invokeMethod(
            this,
            [&decision, show_dialog]() mutable { decision = show_dialog(); },
            Qt::BlockingQueuedConnection);
    }

    text_cpu_fallback_choice_ = decision;

    if (!decision) {
        stop_analysis = true;
        append_progress(to_utf8(tr("[WARN] GPU fallback to CPU declined. Cancelling analysis.")));
        run_on_ui([this]() { request_stop_analysis(); });
        if (core_logger && !reason.empty()) {
            core_logger->warn("GPU fallback declined: {}", reason);
        }
        return false;
    }

    if (core_logger && !reason.empty()) {
        core_logger->warn("GPU fallback accepted: {}", reason);
    }
    return true;
}

bool MainApp::prompt_visual_cpu_fallback(const std::string& reason)
{
    if (visual_cpu_fallback_choice_.has_value()) {
        return visual_cpu_fallback_choice_.value();
    }

    auto show_dialog = [this]() -> bool {
#if defined(AI_FILE_SORTER_TEST_BUILD)
        if (visual_cpu_fallback_prompt_override_) {
            return visual_cpu_fallback_prompt_override_();
        }
#endif
        QMessageBox box(this);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(tr("Switch image analysis to CPU?"));
        box.setText(tr("Image analysis failed to start with the GPU backend."));
        box.setInformativeText(tr("Retry on CPU instead? Cancel will stop this analysis."));
        box.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Ok);
        return box.exec() == QMessageBox::Ok;
    };

    bool decision = false;
    if (QThread::currentThread() == thread()) {
        decision = show_dialog();
    } else {
        QMetaObject::invokeMethod(
            this,
            [&decision, show_dialog]() mutable { decision = show_dialog(); },
            Qt::BlockingQueuedConnection);
    }

    visual_cpu_fallback_choice_ = decision;

    if (!decision) {
        stop_analysis = true;
        append_progress(to_utf8(tr("[WARN] GPU fallback to CPU declined. Cancelling analysis.")));
        if (core_logger && !reason.empty()) {
            core_logger->warn("Visual GPU fallback declined: {}", reason);
        }
        return false;
    }

    if (core_logger && !reason.empty()) {
        core_logger->warn("Visual GPU fallback accepted: {}", reason);
    }
    return true;
}

bool MainApp::prompt_continue_without_visual_analysis(const std::string& reason)
{
    if (continue_without_visual_analysis_choice_.has_value()) {
        return continue_without_visual_analysis_choice_.value();
    }

    auto show_dialog = [this, &reason]() -> bool {
#if defined(AI_FILE_SORTER_TEST_BUILD)
        if (continue_without_visual_analysis_prompt_override_) {
            return continue_without_visual_analysis_prompt_override_();
        }
#endif
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(tr("Continue without visual analysis?"));
        box.setText(tr("Image analysis is unavailable."));
        box.setInformativeText(
            tr("Continue this analysis using filenames only? Cancel will stop this analysis."));
        if (!reason.empty()) {
            box.setDetailedText(QString::fromStdString(reason));
        }
        box.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Ok);
        return box.exec() == QMessageBox::Ok;
    };

    bool decision = false;
    if (QThread::currentThread() == thread()) {
        decision = show_dialog();
    } else {
        QMetaObject::invokeMethod(
            this,
            [&decision, show_dialog]() mutable { decision = show_dialog(); },
            Qt::BlockingQueuedConnection);
    }

    continue_without_visual_analysis_choice_ = decision;

    if (!decision) {
        stop_analysis = true;
        append_progress(
            to_utf8(tr("[WARN] Continue without visual analysis declined. Cancelling analysis.")));
        if (core_logger && !reason.empty()) {
            core_logger->warn("Continuation without visual analysis declined: {}", reason);
        }
        return false;
    }

    if (core_logger && !reason.empty()) {
        core_logger->warn("Continuing without visual analysis after failure: {}", reason);
    }
    return true;
}


void MainApp::stop_running_analysis()
{
    stop_analysis = true;
    if (analyze_thread.joinable()) {
        analyze_thread.join();
    }
    close_progress_dialog();
    release_analysis_runtime_lock();
}


void MainApp::show_llm_selection_dialog()
{
    try {
        auto dialog = std::make_unique<LLMSelectionDialog>(settings, this);
        if (dialog->exec() == QDialog::Accepted) {
            settings.set_openai_api_key(dialog->get_openai_api_key());
            settings.set_openai_model(dialog->get_openai_model());
            settings.set_gemini_api_key(dialog->get_gemini_api_key());
            settings.set_gemini_model(dialog->get_gemini_model());
            settings.set_llm_choice(dialog->get_selected_llm_choice());
            settings.set_llm_downloads_expanded(dialog->get_llm_downloads_expanded());
            settings.set_llm_storage_dir(dialog->get_llm_storage_dir());
            settings.set_visual_model_id(dialog->get_selected_visual_model_id());
            settings.set_visual_concurrent_workers(dialog->get_visual_concurrent_workers());
            settings.set_llm_concurrent_requests(dialog->get_llm_concurrent_requests());
            if (dialog->get_selected_llm_choice() == LLMChoice::Custom) {
                settings.set_active_custom_llm_id(dialog->get_selected_custom_llm_id());
            } else {
                settings.set_active_custom_llm_id("");
            }
            if (dialog->get_selected_llm_choice() == LLMChoice::Remote_Custom) {
                settings.set_active_custom_api_id(dialog->get_selected_custom_api_id());
            } else {
                settings.set_active_custom_api_id("");
            }
            using_local_llm = !is_remote_choice(settings.get_llm_choice());
            refresh_category_language_menu();
            const bool saved = settings.save();
            if (dialog->restart_requested() && ApplicationRestart::request(this, saved)) return;
            refresh_backend_status_label();
            schedule_backend_status_probe();
            maybe_recommend_existing_folder_llm();
        }
    } catch (const std::exception& ex) {
        show_error_dialog(fmt::format("LLM selection error: {}", ex.what()));
    }
}

void MainApp::show_cache_cleanup_dialog()
{
    CacheMaintenanceService service(
        settings.get_config_dir(),
        CacheMaintenanceService::Callbacks{
            .clear_categorization_cache = [this](std::string& error) {
                if (!db_manager.clear_all_categorizations(true)) {
                    error = tr("Failed to clear the categorization cache.").toStdString();
                    return false;
                }
                return true;
            },
            .clear_logs = [](std::string& error) {
                return Logger::clear_logs(&error);
            }});

    CacheMaintenanceDialog dialog(service, analysis_in_progress_, this);
    dialog.exec();
}

void MainApp::reset_learned_behavior()
{
    if (analysis_in_progress_) {
        return;
    }

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Reset learned behavior?"));
    box.setText(tr("This removes category examples learned from your approved reviews. "
                   "It does not clear ordinary caches or touch your files."));
    box.setInformativeText(tr("Current whitelists will be re-imported afterwards so selected whitelists still work."));
    QPushButton* reset_button = box.addButton(tr("Reset"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != reset_button) {
        return;
    }

    std::string error;
    if (!user_learning_store_.clear_all(&error)) {
        QMessageBox::warning(this,
                             tr("Reset learned behavior?"),
                             tr("Failed to reset learned behavior: %1")
                                 .arg(QString::fromStdString(error)));
        return;
    }

    sync_whitelists_to_learning_store();
    QMessageBox::information(this,
                             tr("Reset learned behavior?"),
                             tr("Learned behavior reset. Current whitelists remain configured."));
}

void MainApp::show_suitability_benchmark_dialog(bool /*auto_start*/)
{
    if (!ensure_local_backend_ready(true)) return;
    if (benchmark_dialog) {
        benchmark_dialog->raise();
        benchmark_dialog->activateWindow();
        return;
    }

    benchmark_dialog = std::make_unique<SuitabilityBenchmarkDialog>(
        settings, this, Utils::utf8_to_path(runtime_data_dir_) / "runtime");
    QObject::connect(benchmark_dialog.get(), &QDialog::finished, this, [this]() {
        benchmark_dialog.reset();
    });
    benchmark_dialog->show();
}

void MainApp::show_folder_structure_initializer_dialog()
{
    if (analysis_in_progress_) {
        return;
    }

    QString start_directory = QDir::homePath();
    if (destination_path_entry && !destination_path_entry->text().trimmed().isEmpty()) {
        start_directory = destination_path_entry->text().trimmed();
    } else if (path_entry && !path_entry->text().trimmed().isEmpty()) {
        start_directory = path_entry->text().trimmed();
    }

    const auto plugin_profiles = folder_structure_plugin_manager_
        ? folder_structure_plugin_manager_->installed_profiles()
        : std::vector<FolderStructurePluginProfile>{};
    FolderStructureInitializerDialog::LanguageOptions language_options;
    language_options.initial_language = settings.get_category_language();
    language_options.supported_languages = supported_category_languages_for_llm_choice(settings.get_llm_choice());
    language_options.llm_factory = [this]() { return make_llm_client(); };
    language_options.runtime_directory = Utils::utf8_to_path(runtime_data_dir_) / "runtime";
    FolderStructureInitializerDialog dialog(Utils::utf8_to_path(to_utf8(start_directory)),
                                            plugin_profiles, std::move(language_options), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const std::string destination_text = Utils::path_to_utf8(dialog.destination_root());
    const QString destination = QString::fromUtf8(destination_text.c_str(),
                                                  static_cast<int>(destination_text.size()));
    if (destination_path_entry) {
        on_destination_directory_selected(destination);
    }
    statusBar()->showMessage(
        tr("Folder structure created: %1 new, %2 already existed.")
            .arg(static_cast<qulonglong>(dialog.created_count()))
            .arg(static_cast<qulonglong>(dialog.existing_count())),
        5000);
    if (path_entry && QDir(path_entry->text()).absolutePath() == QDir(destination).absolutePath()) {
        update_folder_contents(destination);
    }
}

void MainApp::maybe_show_suitability_benchmark()
{
#ifdef AI_FILE_SORTER_LIGHT
    if (!LocalBackendRuntime::available()) return;
#endif
    if (settings.get_suitability_benchmark_completed()) {
        return;
    }
    if (settings.get_suitability_benchmark_suppressed()) {
        return;
    }
    if (!SuitabilityBenchmarkDialog::models_available(settings)) {
        return;
    }

    QTimer::singleShot(0, this, [this]() {
        show_suitability_benchmark_dialog(false);
    });
}

void MainApp::show_backend_management_dialog()
{
#ifdef AI_FILE_SORTER_LIGHT
    if (analysis_in_progress_) return;
    try {
        BackendSetupDialog::Options options;
        options.application_directory = Utils::utf8_to_path(QCoreApplication::applicationDirPath().toStdString());
        options.cache_directory = Utils::utf8_to_path(settings.get_config_dir()) / "backend-downloads";
        BackendManagementDialog dialog(std::move(options), this);
        dialog.exec();
        if (dialog.restart_requested()) ApplicationRestart::request(this, settings.save());
    } catch (const std::exception& error) { show_error_dialog(error.what()); }
#endif
}

void MainApp::offer_backend_management(BackendHardwareSupport hardware)
{
#ifdef AI_FILE_SORTER_LIGHT
    if (analysis_in_progress_ || QApplication::activeModalWidget()) {
        constexpr int kOfferRetryMilliseconds = 1000;
        QTimer::singleShot(kOfferRetryMilliseconds, this, [this, hardware] { offer_backend_management(hardware); });
        return;
    }
    QMessageBox offer(QMessageBox::Information,
        QCoreApplication::translate("BackendManagementDialog", "Manage local backends..."),
        qEnvironmentVariableIsEmpty("AI_FILE_SORTER_BACKEND_MAINTENANCE_ERROR")
            ? QCoreApplication::translate("BackendManagementDialog", "Hardware support has changed. Review the local backends for this computer.")
            : QCoreApplication::translate("BackendManagementDialog", "Backend changes could not be applied. Review pending changes in backend management."),
        QMessageBox::NoButton, this);
    offer.setDetailedText(qEnvironmentVariable("AI_FILE_SORTER_BACKEND_MAINTENANCE_ERROR"));
    auto* manage = offer.addButton(QCoreApplication::translate("BackendManagementDialog", "Manage local backends..."), QMessageBox::AcceptRole);
    offer.addButton(QCoreApplication::translate("BackendManagementDialog", "Not now"), QMessageBox::RejectRole);
    offer.exec();
    if (offer.clickedButton() == manage) show_backend_management_dialog();
#else
    (void)hardware;
#endif
}

bool MainApp::ensure_local_backend_ready(bool local_required)
{
#ifdef AI_FILE_SORTER_LIGHT
    if (local_required && !LocalBackendRuntime::available()) {
        const auto directory = Utils::utf8_to_path(QCoreApplication::applicationDirPath().toStdString());
        if (LocalBackendRuntime::installed(directory)) {
            QMessageBox prompt(QMessageBox::Information,
                QCoreApplication::translate("BackendSetupDialog", "Local model backends"),
                QCoreApplication::translate("BackendSetupDialog", "Backend installed. Restart AI File Sorter to use local models."),
                QMessageBox::NoButton, this);
            auto* restart = prompt.addButton(QCoreApplication::translate("BackendSetupDialog", "Restart AI File Sorter"), QMessageBox::AcceptRole);
            prompt.addButton(QCoreApplication::translate("BackendSetupDialog", "Restart later"), QMessageBox::RejectRole);
            prompt.exec();
            if (prompt.clickedButton() == restart) ApplicationRestart::request(this, settings.save());
        } else {
            show_llm_selection_dialog();
        }
        return false;
    }
#else
    (void)local_required;
#endif
    return true;
}

void MainApp::maybe_show_whats_new_popup()
{
    if (test_mode_) {
        return;
    }

    const std::string current_version = APP_VERSION.to_numeric_string();
    if (settings.get_whats_new_version_shown() == current_version) {
        return;
    }

    const QString version_text = QString::fromStdString(current_version);
    const QString markdown = WhatsNewContent::markdown_for_version(version_text, settings.get_language());
    if (markdown.isEmpty()) {
        settings.set_whats_new_version_shown(current_version);
        settings.save();
        return;
    }

    const QString heading =
        QCoreApplication::translate("QObject", "What's new in version %1:").arg(version_text);

    QDialog dialog(this);
    dialog.setWindowTitle(heading);
    dialog.resize(680, 520);

    auto* layout = new QVBoxLayout(&dialog);
    auto* heading_label = new QLabel(QStringLiteral("<b>%1</b>").arg(heading.toHtmlEscaped()), &dialog);
    heading_label->setWordWrap(true);
    layout->addWidget(heading_label);

    auto* browser = new QTextBrowser(&dialog);
    browser->setOpenExternalLinks(true);
    browser->setReadOnly(true);
    browser->setMarkdown(markdown);
    layout->addWidget(browser);

    auto* button_box = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    QObject::connect(button_box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(button_box);

    dialog.exec();

    settings.set_whats_new_version_shown(current_version);
    settings.save();
}


void MainApp::on_about_activate()
{
    MainAppHelpActions::show_about(this);
}

bool MainApp::should_log_prompts() const
{
    return development_mode_ && development_prompt_logging_enabled_;
}

void MainApp::apply_development_logging()
{
    consistency_pass_service.set_prompt_logging_enabled(should_log_prompts());
}


std::unique_ptr<ILLMClient> MainApp::make_llm_client()
{
    const LLMChoice choice = settings.get_llm_choice();
    const auto handle_local_llm_status = [this](LocalLLMClient::Status status) {
        schedule_backend_status_label_refresh();
        switch (status) {
            case LocalLLMClient::Status::GpuLowMemoryFallbackToCpu:
                report_progress(to_utf8(
                    tr("[WARN] Available GPU memory is too low for GPU acceleration. Continuing on CPU (slower).")));
                return;
            case LocalLLMClient::Status::GpuFallbackToCpu:
                report_progress(to_utf8(
                    tr("[WARN] GPU acceleration failed to initialize. Continuing on CPU (slower).")));
                return;
        }
    };

    if (choice == LLMChoice::Remote_OpenAI) {
        const std::string api_key = settings.get_openai_api_key();
        const std::string model = settings.get_openai_model();
        if (api_key.empty()) {
            throw std::runtime_error("OpenAI API key is missing. Please add it from Select LLM.");
        }
        CategorizationSession session(api_key, model);
        auto client = std::make_unique<LLMClient>(session.create_llm_client());
        client->set_prompt_logging_enabled(should_log_prompts());
        schedule_backend_status_label_refresh();
        return client;
    }

    if (choice == LLMChoice::Remote_Gemini) {
        const std::string api_key = settings.get_gemini_api_key();
        const std::string model = settings.get_gemini_model();
        if (api_key.empty()) {
            throw std::runtime_error("Gemini API key is missing. Please add it from Select LLM.");
        }
        auto client = std::make_unique<GeminiClient>(api_key, model);
        client->set_prompt_logging_enabled(should_log_prompts());
        schedule_backend_status_label_refresh();
        return client;
    }

    if (choice == LLMChoice::Remote_Custom) {
        const auto id = settings.get_active_custom_api_id();
        const CustomApiEndpoint endpoint = settings.find_custom_api_endpoint(id);
        if (endpoint.id.empty() || endpoint.base_url.empty() || endpoint.model.empty()) {
            throw std::runtime_error("Selected custom API endpoint is missing or invalid. Please re-select it.");
        }
        auto client = std::make_unique<LLMClient>(endpoint.api_key, endpoint.model, endpoint.base_url);
        client->set_prompt_logging_enabled(should_log_prompts());
        schedule_backend_status_label_refresh();
        return client;
    }

    if (choice == LLMChoice::Custom) {
        const auto id = settings.get_active_custom_llm_id();
        const CustomLLM custom = settings.find_custom_llm(id);
        if (custom.id.empty() || custom.path.empty()) {
            throw std::runtime_error("Selected custom LLM is missing or invalid. Please re-select it.");
        }
        auto client = std::make_unique<LocalLLMClient>(
            custom.path,
            [this](const std::string& reason) { return prompt_text_cpu_fallback(reason); });
        client->set_status_callback([handle_local_llm_status](LocalLLMClient::Status status) {
            handle_local_llm_status(status);
        });
        client->set_prompt_logging_enabled(should_log_prompts());
        schedule_backend_status_label_refresh();
        return client;
    }

    const std::filesystem::path model_path =
        resolve_downloaded_builtin_llm_path(choice).value_or(preferred_builtin_llm_path(choice));
    if (model_path.empty()) {
        throw std::runtime_error("Required environment variable for selected model is not set");
    }

    auto client = std::make_unique<LocalLLMClient>(
        Utils::path_to_utf8(model_path),
        [this](const std::string& reason) { return prompt_text_cpu_fallback(reason); });
    client->set_status_callback([handle_local_llm_status](LocalLLMClient::Status status) {
        handle_local_llm_status(status);
    });
    client->set_prompt_logging_enabled(should_log_prompts());
    schedule_backend_status_label_refresh();
    return client;
}

void MainApp::notify_recategorization_reset(const std::vector<CategorizedFile>& entries,
                                            const std::string& reason)
{
    if (entries.empty()) {
        return;
    }

    auto shared_entries = std::make_shared<std::vector<CategorizedFile>>(entries);
    auto shared_reason = std::make_shared<std::string>(reason);

    run_on_ui([this, shared_entries, shared_reason]() {
        if (!progress_dialog) {
            return;
        }
        for (const auto& entry : *shared_entries) {
            const QString message = tr("[WARN] %1 will be re-categorized: %2")
                                        .arg(QString::fromStdString(entry.file_name),
                                             QString::fromStdString(*shared_reason));
            progress_dialog->append_text(to_utf8(message));
        }
    });
}

void MainApp::notify_recategorization_reset(const CategorizedFile& entry,
                                            const std::string& reason)
{
    notify_recategorization_reset(std::vector<CategorizedFile>{entry}, reason);
}




void MainApp::show_results_dialog(const std::vector<CategorizedFile>& results)
{
    try {
        const bool show_subcategory = use_subcategories_checkbox->isChecked();
        const std::string undo_dir = runtime_data_dir_ + "/undo";
        categorization_dialog = std::make_unique<CategorizationDialog>(&db_manager,
                                                                       *active_storage_provider_,
                                                                       show_subcategory,
                                                                       undo_dir,
                                                                       settings.get_category_language(),
                                                                       this,
                                                                       &user_learning_store_,
                                                                       &review_history_store_);
        categorization_dialog->show_results(results,
                                            get_destination_folder_path(),
                                            settings.get_include_subdirectories(),
                                            settings.get_offer_rename_images(),
                                            settings.get_offer_rename_documents(),
                                            settings.get_review_auto_approve_filename_changes(),
                                            settings.get_review_auto_approve_categorization());
        settings.set_review_auto_approve_filename_changes(
            categorization_dialog->review_auto_approve_filename_changes_enabled());
        settings.set_review_auto_approve_categorization(
            categorization_dialog->review_auto_approve_categorization_enabled());

        const int newly_analyzed = static_cast<int>(std::count_if(
            results.begin(),
            results.end(),
            [](const CategorizedFile& file) { return !file.from_cache; }));
        if (newly_analyzed > 0) {
            record_categorized_metrics(newly_analyzed);
        }
    } catch (const std::exception& ex) {
        if (ui_logger) {
            ui_logger->error("Error showing results dialog: {}", ex.what());
        }
        show_error_dialog(fmt::format("Failed to show results dialog: {}", ex.what()));
    }
}


void MainApp::show_error_dialog(const std::string& message)
{
    DialogUtils::show_error_dialog(this, message);
}


void MainApp::report_progress(const std::string& message)
{
    append_progress(message);
}


std::string MainApp::get_folder_path() const
{
    const QByteArray bytes = path_entry->text().toUtf8();
    return normalize_directory_path(
        std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())));
}

std::string MainApp::get_destination_folder_path() const
{
    if (use_analyzed_folder_as_destination_checkbox &&
        use_analyzed_folder_as_destination_checkbox->isChecked()) {
        return get_folder_path();
    }
    if (!destination_path_entry) {
        return normalize_directory_path(
            settings.get_effective_destination_folder(get_folder_path()));
    }
    const QByteArray bytes = destination_path_entry->text().toUtf8();
    const std::string destination =
        normalize_directory_path(
            std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    return destination.empty() ? get_folder_path() : destination;
}


void MainApp::run_on_ui(std::function<void()> func)
{
    QMetaObject::invokeMethod(
        this,
        [fn = std::move(func)]() mutable {
            if (fn) {
                fn();
            }
        },
        Qt::QueuedConnection);
}

void MainApp::run_on_ui_blocking(std::function<void()> func)
{
    if (QThread::currentThread() == thread()) {
        if (func) {
            func();
        }
        return;
    }

    QMetaObject::invokeMethod(
        this,
        [fn = std::move(func)]() mutable {
            if (fn) {
                fn();
            }
        },
        Qt::BlockingQueuedConnection);
}

void MainApp::post_analysis_failure(std::string message)
{
    QCoreApplication::postEvent(
        this,
        new AnalysisFailureEvent(std::move(message)),
        Qt::HighEventPriority);
}

void MainApp::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (!event) {
        return;
    }

    if (event->type() == QEvent::LanguageChange) {
        retranslate_ui();
        return;
    }

    if (event->type() == QEvent::PaletteChange ||
        event->type() == QEvent::ApplicationPaletteChange) {
        apply_theme_styles();
    }
}

bool MainApp::event(QEvent* event)
{
    if (event && event->type() == kAnalysisFailureEventType) {
        const auto* failure_event = static_cast<const AnalysisFailureEvent*>(event);
        handle_analysis_failure(failure_event->message());
        return true;
    }

    return QMainWindow::event(event);
}


void MainApp::closeEvent(QCloseEvent* event)
{
    stop_running_analysis();
    save_settings();
    QMainWindow::closeEvent(event);
}
