#pragma once

#include "CategoryLanguage.hpp"
#include "ReviewHistoryStore.hpp"
#include "Types.hpp"

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

class DatabaseManager;
class IStorageProvider;
struct StorageEntryMetadata;
namespace spdlog { class logger; }

/**
 * @brief Builds and applies headless categorization review plans.
 */
class HeadlessReviewApplyService {
public:
    /**
     * @brief Options controlling how review entries are applied.
     */
    struct Options {
        /** @brief Folder selected by the caller and used as the destination root. */
        std::string base_dir;
        /** @brief Directory used to save undo plans for successful moves. */
        std::string undo_dir;
        /** @brief Whether subcategory folders should be created. */
        bool use_subcategories{true};
        /** @brief Whether entries may come from recursive child folders. */
        bool include_subdirectories{false};
        /** @brief Whether suggested filenames should be applied. */
        bool apply_suggested_names{false};
        /** @brief Whether categorized entries should be moved into category folders. */
        bool move_categorized_entries{true};
        /** @brief Whether existing-folder sorting may create approved new target folders. */
        bool allow_new_folder_targets{false};
        /** @brief Language used by display labels when canonical labels are absent. */
        CategoryLanguage category_language{CategoryLanguage::English};
        /** @brief Whether planned changes should be committed to storage and cache. */
        bool apply_changes{true};
    };

    /**
     * @brief Per-entry review/apply outcome.
     */
    struct EntryResult {
        std::string source;
        std::string destination;
        std::string file_name;
        std::string destination_name;
        std::string category;
        std::string subcategory;
        std::string target_folder;
        /** @brief App-generated explanation of the chosen folder-tree route; display metadata only. */
        std::string folder_tree_routing_explanation;
        /** @brief Whether the analyzed entry uses a relative folder-tree destination. */
        bool folder_tree_mode{false};
        bool target_folder_suggested_new{false};
        bool target_folder_exists{false};
        std::string message;
        bool rename_only{false};
        bool moved{false};
        bool renamed{false};
        bool skipped{false};
    };

    /**
     * @brief Aggregate review/apply outcome.
     */
    struct Result {
        std::vector<EntryResult> entries;
        std::size_t planned_count{0};
        std::size_t moved_count{0};
        std::size_t renamed_count{0};
        std::size_t skipped_count{0};
        bool undo_plan_saved{false};
    };

    /**
     * @brief Construct a review/apply service.
     * @param db_manager Cache database to update after moves. May be null.
     * @param storage_provider Storage provider used for move operations.
     * @param logger Logger for diagnostics.
     * @param history_store Optional persistent history store for successful moves.
     */
    HeadlessReviewApplyService(DatabaseManager* db_manager,
                               IStorageProvider& storage_provider,
                               std::shared_ptr<spdlog::logger> logger,
                               ReviewHistoryStore* history_store = nullptr);

    /**
     * @brief Build review records and optionally apply their moves.
     * @param entries Categorized review entries.
     * @param options Apply options.
     * @return Review/apply result.
     */
    Result apply(const std::vector<CategorizedFile>& entries, const Options& options) const;

private:
    struct MoveRecord {
        std::string source;
        std::string destination;
        std::uintmax_t size_bytes{0};
        std::time_t mtime{0};
        std::string stable_identity;
        std::string revision_token;
        std::vector<std::string> created_directories;
        long long history_id{0};
    };

    /**
     * @brief Apply one categorized entry.
     * @param entry Entry to apply.
     * @param options Apply options.
     * @param result Aggregate result to update.
     * @param move_history Successful move records for undo.
     * @param session_id Unique identifier shared by successful moves in this apply.
     * @param run_created_directories Directories created earlier in this apply run.
     */
    void apply_entry(const CategorizedFile& entry,
                     const Options& options,
                     Result& result,
                     std::vector<MoveRecord>& move_history,
                     std::vector<std::string>& run_created_directories,
                     const std::string& session_id) const;

    /**
     * @brief Persist an undo plan for successful moves.
     * @param options Apply options.
     * @param move_history Successful move records.
     * @return True when an undo plan was saved.
     */
    bool persist_undo_plan(const Options& options,
                           const std::vector<MoveRecord>& move_history) const;

    /**
     * @brief Records a successful headless apply mutation in review history.
     * @param session_id Identifier for this apply.
     * @return Persistent operation id or zero if recording failed.
     * @param entry Original categorized entry.
     * @param operation Operation type stored in history.
     * @param source Original path before the move.
     * @param destination Final path after the move.
     * @param destination_name Final file name.
     * @param category Category label.
     * @param subcategory Subcategory label.
     * @param metadata Provider metadata captured after the move.
     * @param created_directories Directories created by this apply action.
     */
    long long record_history_entry(const std::string& session_id,
                                   const CategorizedFile& entry,
                              ReviewHistoryStore::Operation operation,
                              const std::string& source,
                              const std::string& destination,
                              const std::string& destination_name,
                              const std::string& category,
                              const std::string& subcategory,
                              const StorageEntryMetadata& metadata,
                              const std::vector<std::string>& created_directories = {}) const;

    DatabaseManager* db_manager_{nullptr};
    IStorageProvider& storage_provider_;
    std::shared_ptr<spdlog::logger> logger_;
    ReviewHistoryStore* history_store_{nullptr};
};
