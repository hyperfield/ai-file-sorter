#ifndef MAINAPP_HPP
#define MAINAPP_HPP

#include "CategorizationDialog.hpp"
#include "CategorizationProgressDialog.hpp"
#include "AnalysisRuntimeLock.hpp"
#include "DatabaseManager.hpp"
#include "FolderTreeCatalog.hpp"
#include "CategorizationService.hpp"
#include "ConsistencyPassService.hpp"
#include "ExplorerExtensionManager.hpp"
#include "ResultsCoordinator.hpp"
#include "ReviewHistoryStore.hpp"
#include "ILLMClient.hpp"
#include "MainAppProgressController.hpp"
#include "Settings.hpp"
#include "StoragePluginLoader.hpp"
#include "StorageProviderRegistry.hpp"
#include "WhitelistStore.hpp"
#include "UiTranslator.hpp"
#include "UndoManager.hpp"
#include "UserLearningStore.hpp"

#include <QCoreApplication>
#include <QMainWindow>
#include <QPointer>
#include <QStandardItemModel>
#include <QMenu>
#include <QAction>
#include <QActionGroup>

#include "Language.hpp"

#include <atomic>
#include <array>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <unordered_map>
#include <vector>

class QAction;
class QCheckBox;
class QDialog;
class QRadioButton;
class QComboBox;
class QLabel;
class QDockWidget;
class QFileSystemModel;
class QFrame;
class QLineEdit;
class QString;
class QPushButton;
class QTimer;
class QToolButton;
class QTreeView;
class QTreeWidget;
class QTreeWidgetItem;
class QStackedWidget;
class QWidget;
class QLabel;
class QEvent;
class MainAppUiBuilder;
class MainWindowStateBinder;
class MenuMnemonicController;
class BackendHardwareMonitor;
struct BackendHardwareSupport;
class WhitelistManagerDialog;
class SuitabilityBenchmarkDialog;
struct AnalysisWorkflowContext;
class FolderStructurePluginManager;
class StoragePluginManager;

struct CategorizedFile;
struct FileEntry;

#ifdef AI_FILE_SORTER_TEST_BUILD
class MainAppTestAccess;
#endif

/**
 * @brief Main Qt window coordinating scanning, categorization, and review flows.
 */
class MainApp : public QMainWindow
{
    Q_DECLARE_TR_FUNCTIONS(MainApp)
public:
    /**
     * @brief Outcome returned from the optional support prompt flow.
     */
    enum class SupportPromptResult { Support, NotSure };
    enum class StorageSupportState {
        None,
        DetectedAndSupportedViaPlugin,
        DetectedButPluginNotInstalled,
        DetectedButNoPluginExists
    };

    struct StorageSupportResolution {
        StorageSupportState state{StorageSupportState::None};
        std::optional<StoragePluginManifest> plugin;
        bool plugin_supported{false};
        bool plugin_installed{false};
    };
    /**
     * @brief Constructs the main application window.
     * @param settings Persistent settings store used by the window.
     * @param development_mode True to enable development-only UI features.
     * @param test_mode True to expose developer test-runner UI features.
     * @param app_data_dir Optional runtime data directory for app-owned databases and test fixtures.
     * @param parent Optional parent widget.
     */
    explicit MainApp(Settings& settings,
                     bool development_mode,
                     bool test_mode = false,
                     std::string app_data_dir = {},
                     QWidget* parent = nullptr);
    /**
     * @brief Destroys the main window and releases owned resources.
     */
    ~MainApp() override;

    /**
     * @brief Shows the main window and starts normal interactive use.
     */
    void run();
    /**
     * @brief Requests application shutdown and stops any active analysis work.
     */
    void shutdown();

    /**
     * @brief Opens the results review dialog for a completed categorization batch.
     * @param categorized_files Files to display in the review dialog.
     */
    void show_results_dialog(const std::vector<CategorizedFile>& categorized_files);
    /**
     * @brief Shows a user-facing error dialog.
     * @param message Error text to display.
     */
    void show_error_dialog(const std::string& message);
    /**
     * @brief Opens the searchable rename/categorization history dialog.
     */
    void open_review_history_dialog();
    /**
     * @brief Opens the LLM selection dialog and persists accepted model settings.
     */
    void show_llm_selection_dialog();
    /**
     * @brief Opens the cache and log maintenance dialog.
     */
    void open_cache_cleanup_dialog();
    /**
     * @brief Appends a progress message to the active progress UI.
     * @param message Progress text to report.
     */
    void report_progress(const std::string& message);
    /**
     * @brief Requests cancellation of the currently running analysis, if any.
     */
    void request_stop_analysis();

    /**
     * @brief Returns the currently selected folder path from the UI.
     * @return Folder path as UTF-8 text.
     */
    std::string get_folder_path() const;
    /**
     * @brief Returns the destination root selected for categorization moves.
     * @return Destination folder path as UTF-8 text.
     */
    std::string get_destination_folder_path() const;
    /**
     * @brief Returns whether the window is running in development mode.
     * @return True when development-only features are enabled.
     */
    bool is_development_mode() const { return development_mode_; }
    /**
     * @brief Returns whether the window is running in developer test mode.
     * @return True when test-runner UI features are enabled.
     */
    bool is_test_mode() const { return test_mode_; }

protected:
    /**
     * @brief Persists window state and handles shutdown when the window closes.
     * @param event Qt close event being processed.
     */
    void closeEvent(QCloseEvent* event) override;
    /**
     * @brief Handles custom window events such as high-priority analysis failures.
     * @param event Event being dispatched to the window.
     * @return True when the event was handled.
     */
    bool event(QEvent* event) override;

private:
    void setup_file_explorer();
    void create_file_explorer_dock();
    void setup_file_system_model();
    void setup_file_explorer_view();
    void connect_file_explorer_signals();
    void apply_file_explorer_preferences();
    /**
     * @brief Rebuilds the Windows-only list of mapped and remembered network locations.
     */
    void populate_network_locations();
    /**
     * @brief Selects a Windows network location from the file explorer network section.
     * @param item Tree item that may carry a filesystem path.
     */
    void select_network_location(QTreeWidgetItem* item);
    /**
     * @brief Records a UNC share root for future display in the network section.
     * @param path Directory path selected by the user.
     */
    void remember_recent_network_location(const QString& path);
    void restore_tree_settings();
    void restore_sort_folder_state();
    void restore_file_scan_options();
    void restore_file_explorer_visibility();
    void restore_development_preferences();
    void connect_signals();
    void connect_folder_contents_signals();
    void connect_checkbox_signals();
    void connect_whitelist_signals();
    void connect_edit_actions();
    /**
     * @brief Reapplies palette-aware styles to the main window panels.
     */
    void apply_theme_styles();
    void start_updater();
    void set_app_icon();

    void load_settings();
    void save_settings();
    void sync_settings_to_ui();
    void sync_ui_to_settings();
    void retranslate_ui();
    /**
     * @brief Applies accessible names, descriptions, and label associations to the main window UI.
     */
    void apply_accessibility_metadata();
    void on_language_selected(Language language);
    void on_category_language_selected(CategoryLanguage language);
    /**
     * @brief Defers category-language menu rebuilding until the current UI event completes.
     */
    void schedule_category_language_menu_refresh();
    void initialize_whitelists();
    /**
     * @brief Imports current whitelist labels into the separate user-learning database.
     */
    void sync_whitelists_to_learning_store();

    void on_analyze_clicked();
    /**
     * @brief Validates the selected analysis connection before starting work.
     * @param network_available Probe for the built-in providers' internet requirement.
     * @return A user-facing validation error, or no value when analysis may start.
     */
    std::optional<std::string> analysis_connection_error(
        const std::function<bool()>& network_available) const;
    void on_directory_selected(const QString& path,
        bool user_initiated = false);
    /**
     * @brief Selects a custom destination root from the UI.
     * @param path Destination folder selected by the user.
     */
    void on_destination_directory_selected(const QString& path);
    /**
     * @brief Enables and synchronizes destination-folder controls.
     */
    void update_destination_folder_controls();
    /** @brief Connect destination edits to the asynchronous folder-depth check. */
    void initialize_destination_depth_validation();
    /** @brief Cancel outdated validation and schedule a check of the current destination. */
    void schedule_destination_depth_validation();
    /** @brief Collect a completed background check and start the latest queued check. */
    void poll_destination_depth_validation();
    /** @brief Refresh the destination validation message and Analyze button. */
    void update_destination_depth_status();
    /** @brief Return whether the current destination is pending validation or unsupported. */
    bool destination_depth_blocks_analysis() const;
    void ensure_one_checkbox_active(QCheckBox* changed_checkbox);
    void update_file_scan_option(FileScanOptions option, bool enabled);
    bool visual_llm_files_available() const;
    /**
     * @brief Enables/disables image analysis-related UI controls based on settings/state.
     */
    void update_image_analysis_controls();
    /**
     * @brief Updates the "process images only" toggle behavior and dependent controls.
     */
    void update_image_only_controls();
    /**
     * @brief Enables/disables document analysis-related UI controls based on settings/state.
     */
    void update_document_analysis_controls();
    /**
     * @brief Handles the main image-analysis checkbox toggling.
     * @param checked True when image analysis is enabled.
     */
    void handle_image_analysis_toggle(bool checked);
    /**
     * @brief Opens the LLM selection dialog focused on visual model downloads.
     */
    void run_llm_selection_dialog_for_visual();
    void update_analyze_button_state(bool analyzing);
    /**
     * @brief Starts polling for analysis jobs owned by other app entry points.
     */
    void start_analysis_runtime_lock_polling();
    /**
     * @brief Refreshes the Analyze button state from the shared runtime lock.
     */
    void refresh_analysis_runtime_lock_state();
    /**
     * @brief Attempts to acquire the shared analysis runtime lock for the GUI.
     * @param folder_path Folder path about to be analyzed.
     * @return True when the GUI owns the lock and analysis may begin.
     */
    bool acquire_analysis_runtime_lock(const std::string& folder_path);
    /**
     * @brief Releases any shared analysis runtime lock owned by the GUI.
     */
    void release_analysis_runtime_lock();
    void update_results_view_mode();
    void update_folder_contents(const QString& directory);
    void update_folder_structure_plugin_status(const QString& directory);
    void focus_file_explorer_on_path(const QString& path);
    void rebuild_storage_provider_registry();
    void refresh_active_storage_provider(const std::string& directory_path,
                                         bool allow_support_prompt = false);
    bool maybe_install_storage_support(const StorageProviderDetection& detection,
                                       const std::string& directory_path);
    void maybe_warn_about_storage_detection(const StorageProviderDetection& detection,
                                           const std::string& directory_path);
    void maybe_notify_storage_provider_switch(const StorageProviderDetection& detection,
                                              const std::string& directory_path);
    void show_storage_plugin_dialog();
    /**
     * @brief Opens the Windows Explorer extension install/download page.
     */
    void open_windows_explorer_extension_install_page();
    /**
     * @brief Opens the Windows Explorer extension settings window.
     */
    void open_windows_explorer_extension_settings();
    /**
     * @brief Opens the Windows Explorer extension activity window.
     */
    void open_windows_explorer_extension_activity_window();
    /**
     * @brief Refreshes Windows Explorer extension menu action visibility and enabled state.
     */
    void refresh_windows_explorer_extension_actions();

    void handle_analysis_finished();
    void handle_analysis_cancelled();
    void handle_analysis_failure(const std::string& message);
    void handle_no_files_to_sort();
    void populate_tree_view(const std::vector<CategorizedFile>& files);

    void perform_analysis();
    /**
     * @brief Builds the host context used by the analysis workflow.
     * @return Context containing workflow services, state, and callbacks.
     */
    AnalysisWorkflowContext make_analysis_workflow_context();
    void stop_running_analysis();
    void on_about_activate();
    /**
     * @brief Hides and releases the active progress dialog.
     */
    void close_progress_dialog();
    void append_progress(const std::string& message);
    /**
     * @brief Returns whether a progress message should be shown in the progress dialog.
     * @param message Progress text to evaluate.
     * @return True when the message should be visible in the dialog.
     */
    bool should_show_progress_message_in_dialog(const std::string& message) const;
    void configure_progress_stages(const std::vector<CategorizationProgressDialog::StagePlan>& stages);
    void set_progress_stage_items(CategorizationProgressDialog::StageId stage_id,
                                  const std::vector<FileEntry>& items);
    void set_progress_active_stage(CategorizationProgressDialog::StageId stage_id);
    void mark_progress_stage_item_in_progress(CategorizationProgressDialog::StageId stage_id,
                                              const FileEntry& entry);
    void mark_progress_stage_item_completed(CategorizationProgressDialog::StageId stage_id,
                                            const FileEntry& entry);
    void mark_progress_stage_item_skipped(CategorizationProgressDialog::StageId stage_id,
                                          const FileEntry& entry);
    bool should_abort_analysis() const;
    void prune_empty_cached_entries_for(const std::string& directory_path);
    void log_cached_highlights();
    void log_pending_queue();
    void run_consistency_pass();
    void handle_development_prompt_logging(bool checked);
    /**
     * @brief Creates sample files and starts the large-whitelist real-LLM test.
     */
    void run_large_whitelist_llm_test();
    void record_categorized_metrics(int count);
    SupportPromptResult show_support_prompt_dialog(int categorized_files);
    void undo_last_run();
    /**
     * @brief Opens the searchable rename/categorization history dialog.
     */
    void show_review_history_dialog();
    bool perform_undo_from_plan(const QString& plan_path);
    void show_suitability_benchmark_dialog(bool auto_start);
    /**
     * @brief Opens the built-in starter folder structure creation dialog.
     */
    void show_folder_structure_initializer_dialog();
    /**
     * @brief Opens the signed folder-structure plugin management dialog.
     */
    void show_folder_structure_plugin_dialog();
    /**
     * @brief Offers the Johnny.Decimal folder-structure plugin for compatible folder trees.
     * @param matched_folder_description Optional user-facing folder role that triggered the offer.
     * @return True when the user chose a flow that should stop the current analysis.
     */
    bool maybe_show_johnny_decimal_plugin_suggestion(const QString& matched_folder_description = {});
    /**
     * @brief Attempts to install Johnny.Decimal support from the configured plugin catalog.
     * @return True when the plugin was installed and the current analysis should restart.
     */
    bool install_johnny_decimal_plugin_from_suggestion();
    /**
     * @brief Enables the installed Johnny.Decimal plugin after a disabled-plugin suggestion.
     * @return True when the plugin was enabled and the current analysis should restart.
     */
    bool enable_johnny_decimal_plugin_from_suggestion();
    /**
     * @brief Refreshes the folder-structure plugin catalog for suggestion actions.
     * @return True when the catalog refresh succeeded.
     */
    bool refresh_johnny_decimal_plugin_catalog_for_suggestion();
    /**
     * @brief Returns the best known Johnny.Decimal plugin page URL.
     * @return Catalog-provided purchase/info URL, or the production fallback URL.
     */
    QString johnny_decimal_plugin_page_url();
    /**
     * @brief Checks the selected/destination folder tree and offers Johnny.Decimal support when relevant.
     */
    void maybe_suggest_johnny_decimal_plugin_for_current_folder_tree();
    /** @brief Recommend Qwen when the selected local model may be less suitable for existing folders. */
    void maybe_recommend_existing_folder_llm();
    /**
     * @brief Returns whether a folder tree should trigger the Johnny.Decimal plugin offer.
     * @param root Folder tree root to inspect.
     * @return True when the root looks Johnny.Decimal-like and no suppression applies.
     */
    bool should_offer_johnny_decimal_plugin_for_root(const QString& root) const;
    void maybe_show_suitability_benchmark();
    /**
     * @brief Offers setup or restart guidance when a GUI action requires unloaded local backends.
     * @param local_required Whether the requested action uses a local runtime.
     * @return True when the action can proceed.
     */
    bool ensure_local_backend_ready(bool local_required);
    /** @brief Opens optional backend inventory, hardware detection and deferred maintenance. */
    void show_backend_management_dialog();
    /** @brief Offers management once when the startup monitor finds useful hardware changes.
     * @param hardware Detected driver/device support.
     */
    void offer_backend_management(BackendHardwareSupport hardware);
    /**
     * @brief Shows the What's New popup once per app version when packaged notes exist.
     */
    void maybe_show_whats_new_popup();
    /**
     * @brief Starts a background local-backend probe after the window is shown.
     */
    void schedule_backend_status_probe();
    void refresh_backend_status_label();
    void schedule_backend_status_label_refresh();
    QString current_backend_status_text() const;
    /**
     * @brief Opens the Settings dialog for clearing cache and log data.
     */
    void show_cache_cleanup_dialog();
    /**
     * @brief Confirms and resets locally learned categorization behavior.
     */
    void reset_learned_behavior();
    /**
     * @brief Enables or disables Settings actions that should not run during analysis.
     */
    void update_settings_action_states();

    std::unique_ptr<ILLMClient> make_llm_client();
    void notify_recategorization_reset(const std::vector<CategorizedFile>& entries,
                                       const std::string& reason);
    void notify_recategorization_reset(const CategorizedFile& entry,
                                       const std::string& reason);
    void set_categorization_style(bool use_consistency);
    bool ensure_folder_categorization_style(const std::string& folder_path);
    void show_whitelist_manager();
    void apply_whitelist_to_selector();
    /**
     * @brief Returns the menu action corresponding to a category language.
     * @param language Category language to resolve.
     * @return Matching action, or nullptr when the action is unavailable.
     */
    QAction* category_language_action(CategoryLanguage language) const;
    /**
     * @brief Refreshes category-language visibility based on the active LLM choice.
     *
     * If the current category language is no longer supported by the selected
     * local model, the setting is reset to English before the checks are
     * synchronized back into the menu.
     */
    void refresh_category_language_menu();

    void run_on_ui(std::function<void()> func);
    void run_on_ui_blocking(std::function<void()> func);
    void changeEvent(QEvent* event) override;
    FileScanOptions effective_scan_options() const;
    /**
     * @brief Posts an analysis failure to the UI thread with high priority.
     * @param message Error text to show once the UI handles the failure.
     */
    void post_analysis_failure(std::string message);
    bool prompt_text_cpu_fallback(const std::string& reason);
    bool prompt_visual_cpu_fallback(const std::string& reason);
    /**
     * @brief Ask whether analysis should continue without visual content analysis.
     * @param reason Failure reason shown in the dialog details and logs.
     * @return True to continue with filename-only handling, false to cancel.
     */
    bool prompt_continue_without_visual_analysis(const std::string& reason);
    StorageSupportResolution resolve_storage_support(const StorageProviderDetection& detection) const;

    friend class MainAppUiBuilder;
    friend class MainWindowStateBinder;
#ifdef AI_FILE_SORTER_TEST_BUILD
    friend class MainAppTestAccess;
#endif

    Settings& settings;
    std::string runtime_data_dir_;
    AnalysisRuntimeLock analysis_runtime_lock_;
    DatabaseManager db_manager;
    UserLearningStore user_learning_store_;
    bool using_local_llm{false};

    std::vector<CategorizedFile> already_categorized_files;
    std::vector<CategorizedFile> new_files_with_categories;
    std::vector<FileEntry> files_to_categorize;
    std::vector<CategorizedFile> new_files_to_sort;

    QPointer<QDialog> sorting_rules_dialog;
    QPointer<QPushButton> sorting_rules_button;
    QAction* sorting_rules_action{nullptr};
    QPointer<QLineEdit> path_entry;
    QPointer<QPushButton> analyze_button;
    QPointer<QPushButton> browse_button;
    QPointer<QLabel> backend_status_label;
    QPointer<QLabel> folder_structure_plugin_status_label;
    QPointer<QLabel> path_label;
    QPointer<QLabel> destination_path_label;
    QPointer<QLineEdit> destination_path_entry;
    QPointer<QLabel> destination_depth_status_label;
    QPointer<QPushButton> destination_browse_button;
    QPointer<QCheckBox> use_analyzed_folder_as_destination_checkbox;
    QPointer<QCheckBox> use_subcategories_checkbox;
    QPointer<QLabel> categorization_style_heading;
    QPointer<QRadioButton> categorization_style_refined_radio;
    QPointer<QRadioButton> categorization_style_consistent_radio;
    QPointer<QComboBox> sorting_mode_selector;
    QPointer<QCheckBox> suggest_new_folders_checkbox;
    QPointer<QPushButton> create_folder_structure_button;
    QPointer<QCheckBox> use_whitelist_checkbox;
    QPointer<QComboBox> whitelist_selector;
    QPointer<QCheckBox> categorize_files_checkbox;
    QPointer<QCheckBox> categorize_directories_checkbox;
    QPointer<QCheckBox> include_subdirectories_checkbox;
    QPointer<QCheckBox> analyze_images_checkbox;
    QPointer<QCheckBox> process_images_only_checkbox;
    QPointer<QCheckBox> add_image_date_to_category_checkbox;
    QPointer<QCheckBox> add_image_date_place_to_filename_checkbox;
    QPointer<QCheckBox> add_audio_video_metadata_to_filename_checkbox;
    QPointer<QCheckBox> offer_rename_images_checkbox;
    QPointer<QCheckBox> rename_images_only_checkbox;
    QPointer<QToolButton> image_options_toggle_button;
    QPointer<QWidget> image_options_container;
    QPointer<QCheckBox> analyze_documents_checkbox;
    QPointer<QCheckBox> process_documents_only_checkbox;
    QPointer<QCheckBox> offer_rename_documents_checkbox;
    QPointer<QCheckBox> rename_documents_only_checkbox;
    QPointer<QCheckBox> add_document_date_to_category_checkbox;
    QPointer<QToolButton> document_options_toggle_button;
    QPointer<QWidget> document_options_container;
    QPointer<QTreeView> tree_view;
    QPointer<QStandardItemModel> tree_model;
    QPointer<QStackedWidget> results_stack;
    QPointer<QTreeView> folder_contents_view;
    QPointer<QFileSystemModel> folder_contents_model;
    QPointer<QFrame> file_listing_panel;
    int tree_view_page_index_{-1};
    int folder_view_page_index_{-1};

    QPointer<QDockWidget> file_explorer_dock;
    QPointer<QWidget> file_explorer_container;
    QPointer<QTreeWidget> network_locations_view;
    QPointer<QTreeView> file_explorer_view;
    QPointer<QFileSystemModel> file_system_model;
    QAction* file_explorer_menu_action{nullptr};
    QMenu* file_menu{nullptr};
    QMenu* edit_menu{nullptr};
    QMenu* view_menu{nullptr};
    QMenu* settings_menu{nullptr};
    QMenu* extensions_menu{nullptr};
    QMenu* windows_explorer_extension_menu{nullptr};
    QMenu* plugins_menu{nullptr};
    QMenu* development_menu{nullptr};
    QMenu* development_settings_menu{nullptr};
    QMenu* test_menu{nullptr};
    QMenu* language_menu{nullptr};
    QMenu* category_language_menu{nullptr};
    QMenu* help_menu{nullptr};
    QAction* file_quit_action{nullptr};
    QAction* run_benchmark_action{nullptr};
    QAction* create_folder_structure_action{nullptr};
    QAction* copy_action{nullptr};
    QAction* cut_action{nullptr};
    QAction* paste_action{nullptr};
    QAction* delete_action{nullptr};
    QAction* undo_last_run_action{nullptr};
    QAction* review_history_action{nullptr};
    QAction* toggle_explorer_action{nullptr};
    QAction* toggle_llm_action{nullptr};
    QAction* manage_backends_action{nullptr};
    QAction* manage_folder_structure_plugins_action{nullptr};
    QAction* manage_storage_plugins_action{nullptr};
    QAction* windows_explorer_extension_install_action{nullptr};
    QAction* windows_explorer_extension_settings_action{nullptr};
    QAction* windows_explorer_extension_activity_action{nullptr};
    QAction* manage_whitelists_action{nullptr};
    QAction* reset_learning_action{nullptr};
    QAction* clear_cache_action{nullptr};
    QAction* development_prompt_logging_action{nullptr};
    QAction* run_large_whitelist_llm_test_action{nullptr};
    QAction* consistency_pass_action{nullptr};
    QActionGroup* language_group{nullptr};
    QAction* english_action{nullptr};
    QAction* dutch_action{nullptr};
    QAction* french_action{nullptr};
    QAction* german_action{nullptr};
    QAction* hindi_action{nullptr};
    QAction* italian_action{nullptr};
    QAction* simplified_chinese_action{nullptr};
    QAction* swedish_action{nullptr};
    QAction* icelandic_action{nullptr};
    QAction* norwegian_action{nullptr};
    QAction* finnish_action{nullptr};
    QAction* danish_action{nullptr};
    QAction* portuguese_action{nullptr};
    QAction* polish_action{nullptr};
    QAction* russian_action{nullptr};
    QAction* ukrainian_action{nullptr};
    QAction* spanish_action{nullptr};
    QAction* turkish_action{nullptr};
    QAction* korean_action{nullptr};
    QActionGroup* category_language_group{nullptr};
    std::array<QAction*, kCategoryLanguageCount> category_language_actions_{};
    std::vector<QMenu*> category_language_submenus_;
    QAction* about_action{nullptr};
    QAction* quick_start_action{nullptr};
    QAction* faq_action{nullptr};
    QAction* about_qt_action{nullptr};
    QAction* about_agpl_action{nullptr};
    QAction* support_project_action{nullptr};

    std::unique_ptr<CategorizationDialog> categorization_dialog;
    std::unique_ptr<CategorizationProgressDialog> progress_dialog;
    std::unique_ptr<SuitabilityBenchmarkDialog> benchmark_dialog;

    std::shared_ptr<spdlog::logger> core_logger;
    std::shared_ptr<spdlog::logger> ui_logger;
    WhitelistStore whitelist_store;
    std::unique_ptr<WhitelistManagerDialog> whitelist_dialog;
    std::shared_ptr<FolderStructurePluginManager> folder_structure_plugin_manager_;
    std::shared_ptr<StoragePluginManager> storage_plugin_manager_;
    StoragePluginLoader storage_plugin_loader_;
    ExplorerExtensionManager explorer_extension_manager_;
    CategorizationService categorization_service;
    ConsistencyPassService consistency_pass_service;
    StorageProviderRegistry storage_provider_registry_;
    std::shared_ptr<IStorageProvider> active_storage_provider_;
    ResultsCoordinator results_coordinator;
    ReviewHistoryStore review_history_store_;
    UndoManager undo_manager_;
    MainAppProgressController progress_controller_;
    bool development_mode_{false};
    bool test_mode_{false};
    bool development_prompt_logging_enabled_{false};

    FileScanOptions file_scan_options{FileScanOptions::None};
    std::thread analyze_thread;
    std::future<FolderTreeCatalog::DepthValidationResult> destination_depth_future_;
    std::shared_ptr<std::atomic<bool>> destination_depth_cancel_;
    std::optional<FolderTreeCatalog::DepthValidationResult> destination_depth_result_;
    std::string destination_depth_requested_root_;
    std::string destination_depth_running_root_;
    QTimer* destination_depth_timer_{nullptr};
    std::jthread backend_status_probe_thread_;
    std::unique_ptr<BackendHardwareMonitor> backend_hardware_monitor_;
    std::atomic<bool> stop_analysis{false};
    std::optional<AnalysisRuntimeLock::Lease> analysis_runtime_lease_;
    QTimer* analysis_runtime_lock_timer_{nullptr};
    bool analysis_in_progress_{false};
    bool external_analysis_lock_active_{false};
    bool status_is_ready_{true};
    bool suppress_explorer_sync_{false};
    bool suppress_folder_view_sync_{false};
    bool backend_status_probe_started_{false};
    bool backend_status_probe_completed_{false};
    bool category_language_refresh_pending_{false};
    bool donation_prompt_active_{false};
    bool applying_theme_styles_{false};
    std::string last_johnny_decimal_plugin_suggestion_root_;
    std::string last_storage_support_warning_key_;
    std::string last_storage_provider_notice_key_;
    std::optional<std::string> backend_status_probe_backend_key_;
    std::optional<std::string> backend_status_probe_cpu_backend_label_;
    std::optional<bool> text_cpu_fallback_choice_;
    std::optional<bool> visual_cpu_fallback_choice_;
    std::optional<bool> continue_without_visual_analysis_choice_;
    bool should_log_prompts() const;
    void apply_development_logging();

    std::unique_ptr<UiTranslator> ui_translator_;
    std::unique_ptr<MenuMnemonicController> menu_mnemonic_controller_;
    std::unique_ptr<MainWindowStateBinder> main_window_state_binder_;

#if defined(AI_FILE_SORTER_TEST_BUILD)
    std::function<bool()> visual_llm_available_probe_;
    std::function<void()> llm_selection_runner_override_;
    std::function<bool()> image_analysis_prompt_override_;
    std::function<bool()> visual_cpu_fallback_prompt_override_;
    std::function<bool()> continue_without_visual_analysis_prompt_override_;
#endif
};

#endif // MAINAPP_HPP
