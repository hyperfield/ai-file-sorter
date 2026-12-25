#pragma once

#include <atomic>

#include "AnalysisRun.hpp"
#include "CategorizationService.hpp"
#include "FilenameLocalizationService.hpp"
#include "FolderTreeRoutingPlan.hpp"
#include "ILLMClient.hpp"
#include "MediaRenameMetadataService.hpp"

namespace analysis_detail {
/**
 * @brief Builds localized previews and final review rows with one routing plan per run.
 */
class ReviewStage {
public:
    /**
     * @brief Borrow state for the duration of this stage.
     * @param state Active analysis run.
     */
    explicit ReviewStage(Run& state);
    /**
     * @brief Publish incremental reviews before assembling and persisting final rows.
     */
    void process();

private:
    Run& run;
    AnalysisWorkflowContext& app_;

    FolderTreeRoutingPlan routing_plan;
    FilenameLocalizationService filename_localization_service;
    std::unique_ptr<ILLMClient> filename_localization_llm;
    std::unique_ptr<MediaRenameMetadataService> media_metadata_service;
    Dates media_rename_suggestions;
    std::unordered_map<std::string, std::string> localized_suggested_name_cache;
    const CategoryLanguage rename_language = app_.settings.get_category_language();
    /**
     * @brief Create the filename translation client lazily.
     * @return Borrowed language client or null for English.
     */
    ILLMClient* ensure_filename_localization_llm();
    /**
     * @brief Localize each item and suggestion pair at most once.
     * @param item_key Normalized identity.
     * @param file_name Current name.
     * @param suggested_name Proposed name.
     * @param should_localize Whether the name is model-generated.
     * @return Localized or original suggestion.
     */
    std::string resolve_localized_suggested_name(const std::string& item_key, const std::string& file_name,
                                                 const std::string& suggested_name, bool should_localize);
    /**
     * @brief Resolve and memoize the name shown during review.
     * @param entry Source file.
     * @param info Evidence and optional localized name.
     * @return Review filename.
     */
    std::string display_name(const FileEntry& entry, ContentInfo& info);
    /**
     * @brief Choose a suggestion from enabled analyzers before metadata fallback.
     * @param entry Source file.
     * @return Suggestion or empty string.
     */
    std::string suggested_name_provider(const FileEntry& entry);
    /**
     * @brief Read and memoize supported media tags.
     * @param entry Source file.
     * @param key Normalized item key.
     * @return Localized media name or empty string.
     */
    std::string media_name(const FileEntry& entry, const std::string& key);
    /**
     * @brief Localize supported review names and optionally persist changes.
     * @param entries Rows to update.
     * @param persist_updates Whether to save localized names.
     */
    void localize_review_suggestions(Results& entries, bool persist_updates);
    /**
     * @brief Decorate eligible review rows with the requested date kind.
     * @param results Rows to decorate.
     * @param kind Image capture or document creation.
     */
    void apply_dates(Results& results, CategoryDateSuffix::Kind kind);
    /**
     * @brief Read metadata only on a date cache miss.
     * @param kind Source metadata kind.
     * @param full_path Original file path.
     * @param key Normalized cache key.
     * @return Borrowed date or null when unavailable.
     */
    const std::string* date_for(CategoryDateSuffix::Kind kind, const std::filesystem::path& full_path,
                                const std::string& key);
    /**
     * @brief Publish a decorated preview without changing the stored result.
     * @param entry Newly categorized row.
     */
    void publish_review_preview_entry(const CategorizedFile& entry);
    /**
     * @brief Retire completed refreshes and publish actual sorting work.
     */
    void prepare_progress();
    /**
     * @brief Use one set of host callbacks and shared folder routing for all queues.
     * @param entries Ordered inputs.
     * @param stop_flag Cancellation flag for this batch.
     * @param override_provider Optional content prompt lookup.
     * @return Completed review rows.
     */
    Results categorize(const Entries& entries, std::atomic<bool>& stop_flag,
                       const CategorizationService::PromptOverrideProvider& override_provider);
    /**
     * @brief Use content prompts for sorting or publish standalone rename rows.
     * @param batch Analyzed entries and their evidence.
     * @param first_batch Whether earlier batches produced no results.
     * @return Ordered review rows.
     */
    Results content_results(ContentBatch& batch, bool first_batch);
    /**
     * @brief Build standalone rename rows without categorization calls.
     * @param batch Analyzed sources and suggestions.
     * @return Previewed rename rows.
     */
    Results rename_results(ContentBatch& batch);
    /**
     * @brief Replace previews in deterministic stage order and persist completed work.
     * @param other_results Filename-based rows.
     * @param image_results Image rows.
     * @param document_results Document rows.
     */
    void commit(const Results& other_results, const Results& image_results, const Results& document_results);
};
}  // namespace analysis_detail
