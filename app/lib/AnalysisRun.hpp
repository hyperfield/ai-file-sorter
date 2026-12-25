#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "AnalysisRunResult.hpp"
#include "AnalysisWorkflowContext.hpp"
#include "CategoryDateSuffix.hpp"
#include "DatabaseManager.hpp"
#include "ImageRenameMetadataService.hpp"
#include "Settings.hpp"

namespace analysis_detail {
/**
 * @brief Fold ASCII filename bytes for case-insensitive comparisons.
 * @param value Original name.
 * @return Lowercase comparison value.
 */
std::string to_lower(std::string value);

/**
 * @brief Check media rename support for a cached source.
 * @param entry Cached file or directory.
 * @return True if metadata-based naming is supported.
 */
bool cached_entry_is_supported_media(const CategorizedFile& entry);

/**
 * @brief Read an optional GPU override.
 * @param key Environment variable.
 * @return Explicit choice if recognized.
 */
std::optional<bool> read_env_bool(const char* key);
using ProgressStageId = AnalysisProgressStageId;
using Entries = std::vector<FileEntry>;
using Results = std::vector<CategorizedFile>;
using Index = std::unordered_map<std::string, std::size_t>;
using Dates = std::unordered_map<std::string, std::string>;
/**
 * @brief Signals cancellation from an analysis stage to the coordinator.
 */
class AnalysisCancelled : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
/**
 * @brief A content-derived prompt and its independently localizable rename suggestion.
 */
struct ContentInfo {
    std::string suggested_name;
    std::optional<std::string> localized_suggested_name;
    std::string prompt_name;
    std::string prompt_path;
    bool suggestion_is_localizable{false};
};
/** @brief Queued content, existing review positions and outputs for one analyzer. */
struct ContentBatch {
    Entries entries;
    Index cached_indices;
    Entries analyzed;
    Entries for_llm;
    std::unordered_map<std::string, ContentInfo> info;
    Dates dates;
    bool rename_only{};
    bool has_work{};  ///< Progress items remain after excluding completed renames.
    bool add_date{};
};
/**
 * @brief Encode translated progress text.
 * @param value Qt string.
 * @return UTF-8 text.
 */
std::string to_utf8(const QString& value);
/**
 * @brief Identify the content backend and prompt version.
 * @param settings Active preferences.
 * @param image Whether this is an image.
 * @param path Document path for type-specific settings.
 * @return Stable evidence identity.
 */
std::string content_analyzer_id(const Settings& settings, bool image, const std::filesystem::path& path = {});
/**
 * @brief Decorate a category once while retaining the undated routing label.
 * @param entry Review row.
 * @param date Extracted date.
 * @param kind Source metadata type.
 */
void apply_category_date(CategorizedFile& entry, const std::string& date, CategoryDateSuffix::Kind kind);
/**
 * @brief Owns the queues and cancellation state for one invocation, shared by both hosts.
 */
class Run {
public:
    /**
     * @brief Snapshot workflow options before scanning.
     * @param app Borrowed host services and result buffers.
     */
    explicit Run(AnalysisWorkflowContext& app);

    /**
     * @brief Latch a cancellation request across stages.
     * @return True once the host has requested cancellation.
     */
    bool update_stop();
    /**
     * @brief Normalize a review key using the scan scope.
     * @param entry Cached or newly categorized item.
     * @return Normalized lookup key.
     */
    std::string file_key(const CategorizedFile& entry) const;
    /**
     * @brief Normalize a scan key using the same scope as the review.
     * @param entry Scanned item.
     * @return Normalized lookup key.
     */
    std::string entry_key(const FileEntry& entry) const;
    /**
     * @brief Retire a stale route only after successful content analysis.
     * @param entry Source with new evidence.
     * @param rename_only Whether to retain its original route.
     * @return True if the item needs recategorization.
     */
    bool complete_content_refresh(const FileEntry& entry, bool rename_only);
    /**
     * @brief Synchronize the review row and its stored suggestion.
     * @param indices Key to existing review position.
     * @param entry Analyzed file.
     * @param suggested_name New filename.
     * @param force Persist even when reusing identical visual evidence.
     */
    void update_cached_suggestion(const Index& indices, const FileEntry& entry, const std::string& suggested_name,
                                  bool force = false);
    /**
     * @brief Save a suggestion with its resolved category and routing metadata.
     * @param entry Existing review row.
     * @param suggested_name Filename to store.
     */
    void persist_cached_suggestion(const CategorizedFile& entry, const std::string& suggested_name);
    /**
     * @brief Save intermediate progress while retaining prior routing and consistency hints.
     * @param entry Analyzed source.
     * @param suggested_name Current proposed filename.
     * @param rename_only Whether this is a standalone rename.
     */
    void persist_progress(const FileEntry& entry, const std::string& suggested_name, bool rename_only);
    /**
     * @brief Run scan, content processing and review in dependency order.
     * @param directory_path Selected source.
     * @return Terminal result for the host.
     */
    AnalysisRunResult analyze(const std::string& directory_path);

    // The stages borrow these services and share only the active run's queues and results.
    AnalysisWorkflowContext& app_;
    const bool analyze_images = app_.settings.get_analyze_images_by_content();
    const bool analyze_documents = app_.settings.get_analyze_documents_by_content();
    const bool process_images_only =
        (analyze_images || app_.independent_file_type_filters) && app_.settings.get_process_images_only();
    const bool process_documents_only =
        (analyze_documents || app_.independent_file_type_filters) && app_.settings.get_process_documents_only();
    const bool rename_images_only = analyze_images && app_.settings.get_rename_images_only();
    const bool rename_documents_only = analyze_documents && app_.settings.get_rename_documents_only();
    const bool offer_image_renames = analyze_images && app_.settings.get_offer_rename_images();
    const bool offer_document_renames = analyze_documents && app_.settings.get_offer_rename_documents();
    const bool allow_cached_image_renames = app_.settings.get_offer_rename_images() &&
                                            (analyze_images || app_.reuse_cached_content_renames_without_analysis);
    const bool allow_cached_document_renames =
        app_.settings.get_offer_rename_documents() &&
        (analyze_documents || app_.reuse_cached_content_renames_without_analysis);
    const bool wants_visual_rename = offer_image_renames && !rename_images_only;
    const bool wants_document_rename = offer_document_renames && !rename_documents_only;
    const bool add_image_date_place_prefixes = offer_image_renames && app_.settings.get_add_image_date_place_to_filename();
    const bool add_image_date_to_category = analyze_images && app_.settings.get_add_image_date_to_category();
    const bool add_audio_video_metadata_to_filename = app_.settings.get_add_audio_video_metadata_to_filename();
    const bool add_document_date = analyze_documents && app_.settings.get_add_document_date_to_category();
    const bool use_full_path_keys = app_.settings.get_include_subdirectories();

    const bool folder_tree_sorting = app_.settings.get_sorting_mode() == SortingMode::ExistingFolderTree;
    std::unordered_set<std::string> renamed_files;
    std::unordered_set<std::string> pending_content_refresh;
    std::unordered_set<std::string> content_refresh_keys;
    std::unordered_set<std::string> completed_content_refresh;
    Results pending_renames;
    Entries other_entries;
    ContentBatch images;
    ContentBatch documents;
    std::unique_ptr<ImageRenameMetadataService> image_metadata_service;
    FileScanOptions scan_options;
    bool stop_requested = false;

    /**
     * @brief Store completed review rows with usable labels or names.
     * @param entries Final results in review order.
     */
    void persist_analysis_results(const Results& entries);

private:
    /**
     * @brief Resolve canonical labels and attach existing folder routing.
     * @param entry Review row to store.
     * @return Database-ready category.
     */
    DatabaseManager::ResolvedCategory resolve_entry_for_storage(const CategorizedFile& entry);

    /**
     * @brief Offer the detected folder plugin and abort if the host accepts.
     */
    void suggest_plugin();
    /**
     * @brief Filter cached types before scheduling refreshes and resolving folder routes.
     * @param directory_path Source directory.
     * @return Eligible rows in scan order.
     */
    Results load_cache(const std::string& directory_path);
    /**
     * @brief Schedule a cached file while retaining its review position.
     * @param batch Destination analysis queue.
     * @param entry Cached row.
     * @param refresh_content Whether its category needs refreshing.
     */
    void queue_cached(ContentBatch& batch, const CategorizedFile& entry, bool refresh_content);
    /**
     * @brief Evaluate cached rename policy by file type.
     * @param entry Cached row.
     * @param image Image support.
     * @param document Document support.
     * @return True for enabled rename sources.
     */
    bool allow_rename(const CategorizedFile& entry, bool image, bool document) const;
    /**
     * @brief Route a cached result to review, rename or content analysis.
     * @param entry Owned copy of the stored row.
     */
    void route_cached(CategorizedFile entry);
    /**
     * @brief Keep valid cached categories visible until replacement evidence succeeds.
     * @param entry Normalized row.
     * @param image Image support.
     * @param document Document support.
     * @param already_renamed Applied or matching suggestion.
     * @param rename_only Effective rename mode.
     */
    void route_categorized(CategorizedFile& entry, bool image, bool document, bool already_renamed, bool rename_only);
    /**
     * @brief Prepare review rows and cache indices for the scan.
     * @param directory_path Directory to scan.
     */
    void prepare_cache(const std::string& directory_path);
    /**
     * @brief Discover uncached files and apply the host selection.
     * @param directory_path Scan root.
     */
    void scan(const std::string& directory_path);
    /**
     * @brief Route newly scanned files ahead of queued refreshes.
     */
    void split_entries();
    /**
     * @brief Exclude completed renames from the content progress plan.
     * @param batch Content queue.
     * @return Ordered progress items.
     */
    Entries stage_entries(const ContentBatch& batch) const;
    /**
     * @brief Configure initial progress including anticipated categorization work.
     */
    void plan_progress();
    /**
     * @brief Check existing-folder depth before any cache changes.
     * @param directory_path Source directory.
     * @return Validation status and user-facing error.
     */
    AnalysisRunResult validate_destination(const std::string& directory_path);
    /**
     * @brief Reconcile persisted results with the current directory contents.
     * @return Final status including any usable partial results.
     */
    AnalysisRunResult prepare_review();
};
}  // namespace analysis_detail
