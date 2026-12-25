#include "AnalysisReviewStage.hpp"

#include <spdlog/logger.h>

#include <QObject>
#include <QString>
#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

#include "AnalysisCoordinator.hpp"
#include "CategorizationService.hpp"
#include "CategoryDateSuffix.hpp"
#include "DatabaseManager.hpp"
#include "DocumentTextAnalyzer.hpp"
#include "FilenameLocalizationService.hpp"
#include "FolderTreeRoutingPlan.hpp"
#include "ILLMClient.hpp"
#include "LlavaImageAnalyzer.hpp"
#include "Logger.hpp"
#include "MediaRenameMetadataService.hpp"
#include "Settings.hpp"
#include "TextEncoding.hpp"
#include "Utils.hpp"

namespace analysis_detail {
namespace {

/**
 * @brief Fills missing media names when categorization predates metadata naming.
 * @param entries Cached and newly categorized entries prepared for review.
 * @param filter_entries Optional host filter restricting analysis to selected files.
 * @param suggest_name Shared provider for localized metadata-based names.
 * @param persist_suggestion Stores each new suggestion without changing its category.
 */
void populate_cached_media_suggestions(
    std::vector<CategorizedFile>& entries, const std::function<void(std::vector<FileEntry>&)>& filter_entries,
    const std::function<std::string(const FileEntry&)>& suggest_name,
    const std::function<void(const CategorizedFile&, const std::string&)>& persist_suggestion) {
    for (auto& entry : entries) {
        if (!entry.suggested_name.empty() || entry.rename_applied || !cached_entry_is_supported_media(entry)) {
            continue;
        }
        const auto path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
        std::vector<FileEntry> candidate{{Utils::path_to_utf8(path), entry.file_name, entry.type}};
        if (filter_entries) {
            filter_entries(candidate);
        }
        if (candidate.empty()) {
            continue;
        }
        entry.suggested_name = suggest_name(candidate.front());
        if (!entry.suggested_name.empty()) {
            persist_suggestion(entry, entry.suggested_name);
        }
    }
}
}  // namespace

ReviewStage::ReviewStage(Run& state) : run(state), app_(state.app_), filename_localization_service(app_.core_logger) {}

ILLMClient* ReviewStage::ensure_filename_localization_llm() {
    if (rename_language == CategoryLanguage::English) {
        return nullptr;
    }
    if (!filename_localization_llm) {
        filename_localization_llm = app_.make_llm_client();
        if (!filename_localization_llm) {
            throw std::runtime_error("Failed to create LLM client for filename localization.");
        }
        filename_localization_llm->set_prompt_logging_enabled(app_.should_log_prompts());
    }
    return filename_localization_llm.get();
}

std::string ReviewStage::resolve_localized_suggested_name(const std::string& item_key, const std::string& file_name,
                                                          const std::string& suggested_name, bool should_localize) {
    if (!app_.localize_suggested_names || !should_localize || suggested_name.empty() ||
        rename_language == CategoryLanguage::English || to_lower(suggested_name) == to_lower(file_name)) {
        return suggested_name;
    }

    const std::string cache_key = item_key + '\n' + suggested_name;
    if (const auto it = localized_suggested_name_cache.find(cache_key); it != localized_suggested_name_cache.end()) {
        return it->second;
    }

    ILLMClient* const llm = ensure_filename_localization_llm();
    if (!llm) {
        localized_suggested_name_cache.emplace(cache_key, suggested_name);
        return suggested_name;
    }

    const std::string localized =
        filename_localization_service.localize_filename(suggested_name, rename_language, *llm);
    localized_suggested_name_cache.emplace(cache_key, localized);
    localized_suggested_name_cache.emplace(item_key + '\n' + localized, localized);
    return localized;
}

std::string ReviewStage::display_name(const FileEntry& entry, ContentInfo& info) {
    if (!info.localized_suggested_name.has_value()) {
        info.localized_suggested_name = resolve_localized_suggested_name(
            run.entry_key(entry), entry.file_name, info.suggested_name, info.suggestion_is_localizable);
    }
    return *info.localized_suggested_name;
}

std::string ReviewStage::suggested_name_provider(const FileEntry& entry) {
    const std::string key = run.entry_key(entry);
    if (run.offer_image_renames) {
        if (auto it = run.images.info.find(key); it != run.images.info.end()) {
            return display_name(entry, it->second);
        }
    }
    if (run.offer_document_renames) {
        if (auto it = run.documents.info.find(key); it != run.documents.info.end()) {
            return display_name(entry, it->second);
        }
    }
    return media_name(entry, key);
}

std::string ReviewStage::media_name(const FileEntry& entry, const std::string& key) {
    if (media_metadata_service && entry.type == FileType::File) {
        const auto cache_it = media_rename_suggestions.find(key);
        if (cache_it != media_rename_suggestions.end()) {
            return cache_it->second;
        }
        std::string suggestion;
        if (MediaRenameMetadataService::is_supported_media(Utils::utf8_to_path(entry.full_path))) {
            if (const auto suggested = media_metadata_service->suggest_name(Utils::utf8_to_path(entry.full_path))) {
                suggestion = resolve_localized_suggested_name(key, entry.file_name, *suggested, true);
            }
        }
        media_rename_suggestions.emplace(key, suggestion);
        return suggestion;
    }
    return std::string();
}

void ReviewStage::localize_review_suggestions(Results& entries, bool persist_updates) {
    for (auto& entry : entries) {
        if (entry.suggested_name.empty() || entry.type != FileType::File) {
            continue;
        }

        const auto full_path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
        const bool supported_for_localization = LlavaImageAnalyzer::is_supported_image(full_path) ||
                                                DocumentTextAnalyzer::is_supported_document(full_path) ||
                                                MediaRenameMetadataService::is_supported_media(full_path);
        if (!supported_for_localization) {
            continue;
        }

        const std::string key = run.file_key(entry);
        const std::string localized =
            resolve_localized_suggested_name(key, entry.file_name, entry.suggested_name, true);
        if (localized == entry.suggested_name) {
            continue;
        }

        entry.suggested_name = localized;
        if (persist_updates) {
            run.persist_cached_suggestion(entry, localized);
        }
    }
}

void ReviewStage::apply_dates(Results& results, CategoryDateSuffix::Kind kind) {
    const bool image = kind == CategoryDateSuffix::Kind::Image;
    const bool enabled = image ? run.images.add_date : run.documents.add_date;
    if (!enabled)
        return;
    for (auto& entry : results) {
        if (entry.type != FileType::File)
            continue;
        const auto path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
        if (image ? !LlavaImageAnalyzer::is_supported_image(path) : !DocumentTextAnalyzer::is_supported_document(path))
            continue;
        const auto date = date_for(kind, path, run.file_key(entry));
        if (date && !date->empty() && !entry.category.empty()) {
            apply_category_date(entry, *date, kind);
        }
    }
}

const std::string* ReviewStage::date_for(CategoryDateSuffix::Kind kind, const std::filesystem::path& full_path,
                                         const std::string& key) {
    const bool image = kind == CategoryDateSuffix::Kind::Image;
    auto& dates = image ? run.images.dates : run.documents.dates;
    auto it = dates.find(key);
    if (it != dates.end())
        return &it->second;
    const auto date = image ? run.image_metadata_service->extract_capture_date(full_path)
                            : DocumentTextAnalyzer::extract_creation_date(full_path);
    if (!date)
        return nullptr;
    return &dates.emplace(key, *date).first->second;
}

void ReviewStage::publish_review_preview_entry(const CategorizedFile& entry) {
    Results preview_entries{entry};
    apply_dates(preview_entries, CategoryDateSuffix::Kind::Image);
    apply_dates(preview_entries, CategoryDateSuffix::Kind::Document);
    app_.new_files_with_categories.push_back(std::move(preview_entries.front()));
    app_.notify_review_preview_changed();
}

void ReviewStage::prepare_progress() {
    run.update_stop();

    app_.already_categorized_files.erase(
        std::remove_if(
            app_.already_categorized_files.begin(), app_.already_categorized_files.end(),
            [this](const auto& entry) { return run.completed_content_refresh.contains(run.file_key(entry)); }),
        app_.already_categorized_files.end());

    std::vector<FileEntry> categorization_stage_entries;
    std::unordered_set<std::string> categorization_stage_seen;
    categorization_stage_entries.reserve(run.other_entries.size() + run.images.for_llm.size() +
                                         run.documents.for_llm.size());
    auto append_categorization_stage_entry = [this, &categorization_stage_seen,
                                              &categorization_stage_entries](const FileEntry& entry) {
        const std::string key = run.entry_key(entry);
        if (categorization_stage_seen.contains(key)) {
            return;
        }
        categorization_stage_seen.insert(key);
        categorization_stage_entries.push_back(entry);
    };

    if (!run.stop_requested) {
        for (const auto& entry : run.other_entries) {
            append_categorization_stage_entry(entry);
        }
    }
    for (const auto& entry : run.images.for_llm) {
        append_categorization_stage_entry(entry);
    }
    for (const auto& entry : run.documents.for_llm) {
        append_categorization_stage_entry(entry);
    }

    app_.set_progress_stage_items(ProgressStageId::Categorization, categorization_stage_entries);
    if (!categorization_stage_entries.empty()) {
        app_.set_progress_active_stage(ProgressStageId::Categorization);
    }
}

Results ReviewStage::categorize(const Entries& entries, std::atomic<bool>& stop_flag,
                                const CategorizationService::PromptOverrideProvider& override_provider) {
    return app_.categorization_service.categorize_entries(
        entries, app_.using_local_llm, stop_flag, [this](const std::string& message) { app_.append_progress(message); },
        [this](const FileEntry& entry) {
            app_.mark_progress_stage_item_in_progress(ProgressStageId::Categorization, entry);
            const QString type_label = entry.type == FileType::Directory ? app_.tr("Directory") : app_.tr("File");
            app_.append_progress(
                to_utf8(app_.tr("[SORT] %1 (%2)").arg(QString::fromStdString(entry.file_name), type_label)));
        },
        [this](const FileEntry& entry) {
            app_.mark_progress_stage_item_completed(ProgressStageId::Categorization, entry);
        },
        [this](const CategorizedFile& entry, const std::string& reason) {
            app_.notify_recategorization_reset(entry, reason);
        },
        [this]() { return app_.make_llm_client(); }, override_provider,
        [this](const FileEntry& entry) { return suggested_name_provider(entry); },
        [this](const CategorizedFile& entry) { publish_review_preview_entry(entry); }, &routing_plan);
}

Results ReviewStage::content_results(ContentBatch& batch, bool first_batch) {
    if (batch.analyzed.empty())
        return {};
    if (batch.rename_only)
        return rename_results(batch);
    if (batch.for_llm.empty())
        return {};
    // Offer partial results on cancellation only when no earlier stage produced rows.
    std::atomic<bool> finish_partial{false};
    auto& stop_flag = run.stop_requested && first_batch ? finish_partial : app_.stop_analysis;
    auto override_provider = [this,
                              &batch](const FileEntry& entry) -> std::optional<CategorizationService::PromptOverride> {
        const auto it = batch.info.find(run.entry_key(entry));
        if (it == batch.info.end()) {
            return std::nullopt;
        }
        return CategorizationService::PromptOverride{it->second.prompt_name, it->second.prompt_path};
    };
    return categorize(batch.for_llm, stop_flag, override_provider);
}

Results ReviewStage::rename_results(ContentBatch& batch) {
    Results results;
    results.reserve(batch.analyzed.size());
    for (const auto& entry : batch.analyzed) {
        const auto entry_path = Utils::utf8_to_path(entry.full_path);
        CategorizedFile result{Utils::path_to_utf8(entry_path.parent_path()), entry.file_name, entry.type, "", "", 0};
        result.rename_only = true;
        if (auto it = batch.info.find(run.entry_key(entry)); it != batch.info.end()) {
            result.suggested_name = display_name(entry, it->second);
        }
        publish_review_preview_entry(result);
        results.push_back(std::move(result));
    }
    return results;
}

void ReviewStage::process() {
    if (run.add_audio_video_metadata_to_filename) {
        media_metadata_service = std::make_unique<MediaRenameMetadataService>();
    }
    prepare_progress();
    apply_dates(app_.already_categorized_files, CategoryDateSuffix::Kind::Image);
    apply_dates(app_.already_categorized_files, CategoryDateSuffix::Kind::Document);
    app_.new_files_with_categories.clear();
    app_.notify_review_preview_changed();
    std::vector<CategorizedFile> other_results;
    if (!run.stop_requested && !run.other_entries.empty()) {
        other_results = categorize(run.other_entries, app_.stop_analysis, {});
    }
    apply_dates(other_results, CategoryDateSuffix::Kind::Image);
    apply_dates(other_results, CategoryDateSuffix::Kind::Document);
    run.update_stop();
    auto image_results = content_results(run.images, other_results.empty());

    if (!run.images.rename_only && !run.images.for_llm.empty()) {
        run.update_stop();
    }
    apply_dates(image_results, CategoryDateSuffix::Kind::Image);
    auto document_results = content_results(run.documents, other_results.empty() && image_results.empty());
    apply_dates(document_results, CategoryDateSuffix::Kind::Document);

    run.update_stop();
    commit(other_results, image_results, document_results);
}

void ReviewStage::commit(const Results& other_results, const Results& image_results, const Results& document_results) {
    app_.new_files_with_categories.clear();
    app_.new_files_with_categories.reserve(other_results.size() + image_results.size() + document_results.size());
    app_.new_files_with_categories.insert(app_.new_files_with_categories.end(), other_results.begin(),
                                          other_results.end());
    app_.new_files_with_categories.insert(app_.new_files_with_categories.end(), image_results.begin(),
                                          image_results.end());
    app_.new_files_with_categories.insert(app_.new_files_with_categories.end(), document_results.begin(),
                                          document_results.end());

    app_.core_logger->info("Categorization produced {} new record(s).", app_.new_files_with_categories.size());

    app_.already_categorized_files.insert(app_.already_categorized_files.end(), app_.new_files_with_categories.begin(),
                                          app_.new_files_with_categories.end());

    run.persist_analysis_results(app_.new_files_with_categories);

    if (run.add_audio_video_metadata_to_filename) {
        populate_cached_media_suggestions(
            app_.already_categorized_files, app_.filter_file_entries,
            [this](const FileEntry& entry) { return suggested_name_provider(entry); },
            [this](const CategorizedFile& entry, const std::string& name) {
                run.persist_cached_suggestion(entry, name);
            });
    }
    localize_review_suggestions(app_.already_categorized_files, true);
    localize_review_suggestions(run.pending_renames, false);
    app_.notify_review_preview_changed();
}
}  // namespace analysis_detail
