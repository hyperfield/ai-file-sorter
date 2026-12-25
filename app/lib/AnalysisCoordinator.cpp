#include "AnalysisCoordinator.hpp"

#include <spdlog/logger.h>

#include <QByteArray>
#include <QObject>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "AnalysisDocumentStage.hpp"
#include "AnalysisEntryRouter.hpp"
#include "AnalysisImageStage.hpp"
#include "AnalysisProgress.hpp"
#include "AnalysisReviewStage.hpp"
#include "CategorizationService.hpp"
#include "CategoryDateSuffix.hpp"
#include "DatabaseManager.hpp"
#include "DocumentTextAnalyzer.hpp"
#include "FolderStructurePattern.hpp"
#include "FolderTreeCatalog.hpp"
#include "FolderTreeRoutingExplanation.hpp"
#include "FolderTreeRoutingPlan.hpp"
#include "LlavaImageAnalyzer.hpp"
#include "Logger.hpp"
#include "MediaRenameMetadataService.hpp"
#include "ResultsCoordinator.hpp"
#include "Settings.hpp"
#include "TextEncoding.hpp"
#include "Utils.hpp"
#include "VisualLlmRuntime.hpp"

namespace {
using analysis_detail::AnalysisCancelled;
using analysis_detail::cached_entry_is_supported_media;
using analysis_detail::content_analyzer_id;
using analysis_detail::to_lower;

std::string trim_copy(const std::string& value) {
    auto trimmed = value;
    const auto not_space = [](unsigned char ch) { return !TextEncoding::ascii_space(ch); };
    trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), not_space));
    trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), not_space).base(), trimmed.end());
    return trimmed;
}

std::string file_type_cache_label(FileType file_type) {
    return file_type == FileType::Directory ? "D" : "F";
}

std::string routing_category(const CategorizedFile& entry) {
    return entry.canonical_category.empty() ? entry.category : entry.canonical_category;
}

std::string routing_subcategory(const CategorizedFile& entry) {
    return entry.canonical_subcategory.empty() ? entry.subcategory : entry.canonical_subcategory;
}

bool cached_entry_is_supported_image(const CategorizedFile& entry) {
    if (entry.type != FileType::File) {
        return false;
    }
    const auto full_path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
    return LlavaImageAnalyzer::is_supported_image(full_path);
}

bool cached_entry_is_supported_document(const CategorizedFile& entry) {
    if (entry.type != FileType::File) {
        return false;
    }
    const auto full_path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
    return DocumentTextAnalyzer::is_supported_document(full_path);
}

void strip_cached_date_category_for_routing(CategorizedFile& entry, bool is_image_entry, bool is_document_entry) {
    auto strip_kind = [](std::string& value, CategoryDateSuffix::Kind kind) {
        if (auto stripped = CategoryDateSuffix::strip_generated_suffix(value, kind)) {
            value = *stripped;
        }
    };

    if (is_image_entry) {
        strip_kind(entry.category, CategoryDateSuffix::Kind::Image);
        strip_kind(entry.canonical_category, CategoryDateSuffix::Kind::Image);
    }
    if (is_document_entry) {
        strip_kind(entry.category, CategoryDateSuffix::Kind::Document);
        strip_kind(entry.canonical_category, CategoryDateSuffix::Kind::Document);
    }
    if (entry.canonical_category.empty()) {
        entry.canonical_category = entry.category;
    }
}

void persist_cached_folder_tree_route(DatabaseManager& db_manager, const CategorizedFile& entry,
                                      const std::string& destination_root, const std::string& fingerprint,
                                      bool allow_new_folders, const std::string& semantic_category,
                                      const std::string& semantic_subcategory, const std::string& semantic_target,
                                      const std::optional<FolderTreeCatalog::SemanticMatch>& best_existing,
                                      const FolderTreeCatalog::Selection& selection) {
    DatabaseManager::FolderTreeRoutingRecord record;
    record.destination_root = destination_root;
    record.tree_fingerprint = fingerprint;
    record.allow_new_folders = allow_new_folders;
    record.semantic_category = semantic_category;
    record.semantic_subcategory = semantic_subcategory;
    record.semantic_target_folder = semantic_target;
    if (best_existing) {
        record.best_existing_folder = best_existing->entry.relative_path;
        record.best_existing_score = best_existing->score;
    }
    record.target_folder_relative_path = selection.relative_path;
    record.target_folder_suggested_new = selection.suggested_new;
    record.target_folder_exists = selection.exists;
    db_manager.insert_or_update_folder_tree_routing(entry.file_name, file_type_cache_label(entry.type), entry.file_path,
                                                    record);
}

std::optional<FolderTreeCatalog::Selection> choose_cached_folder_tree_route(
    DatabaseManager& db_manager, const CategorizedFile& entry, const FolderTreeCatalog::Catalog& catalog,
    const std::string& destination_root, const std::string& fingerprint, bool allow_new_folders,
    const std::string& semantic_category, const std::string& semantic_subcategory) {
    if (auto cached = db_manager.get_folder_tree_routing(entry.file_name, entry.type, entry.file_path, destination_root,
                                                         fingerprint, allow_new_folders, semantic_category,
                                                         semantic_subcategory)) {
        if (auto selection = FolderTreeCatalog::resolve_target_path(cached->target_folder_relative_path, catalog,
                                                                    allow_new_folders)) {
            return selection;
        }
    }

    return std::nullopt;
}

std::vector<CategorizedFile> prepare_cached_entries_for_sorting_mode(
    DatabaseManager& db_manager, std::vector<CategorizedFile> entries, bool folder_tree_sorting,
    const std::string& destination_root, bool allow_new_folders,
    const std::vector<FolderStructurePluginProfile>& plugin_profiles,
    const std::function<void()>& on_johnny_decimal_like_tree) {
    if (!folder_tree_sorting) {
        for (auto& entry : entries) {
            entry.target_folder_relative_path.clear();
            entry.folder_tree_routing_explanation.clear();
            entry.folder_tree_mode = false;
            entry.target_folder_suggested_new = false;
            entry.target_folder_exists = false;
            entry.folder_tree_allow_new_folders = false;
        }
        return entries;
    }

    const auto catalog = FolderTreeCatalog::Catalog::scan(Utils::utf8_to_path(destination_root));
    const auto structure_profile = FolderStructurePattern::infer_profile(catalog, plugin_profiles);
    if (on_johnny_decimal_like_tree) {
        if (structure_profile.has_johnny_decimal_like_ranges) {
            on_johnny_decimal_like_tree();
        }
    }
    const std::string fingerprint = catalog.fingerprint();
    std::vector<CategorizedFile> filtered;
    filtered.reserve(entries.size());
    for (auto& entry : entries) {
        auto semantic_entry = entry;
        strip_cached_date_category_for_routing(semantic_entry, cached_entry_is_supported_image(entry),
                                               cached_entry_is_supported_document(entry));
        const std::string semantic_category = routing_category(semantic_entry);
        const std::string semantic_subcategory = routing_subcategory(semantic_entry);
        if (semantic_category.empty() || semantic_subcategory.empty()) {
            continue;
        }

        const std::string semantic_target =
            FolderTreeCatalog::semantic_target_path(semantic_category, semantic_subcategory);
        const auto best_existing =
            FolderTreeCatalog::best_semantic_match(catalog, semantic_category, semantic_subcategory);
        auto selection = choose_cached_folder_tree_route(db_manager, entry, catalog, destination_root, fingerprint,
                                                         allow_new_folders, semantic_category, semantic_subcategory);
        if (!selection || selection->suggested_new) {
            continue;
        }

        persist_cached_folder_tree_route(db_manager, entry, destination_root, fingerprint, allow_new_folders,
                                         semantic_category, semantic_subcategory, semantic_target, best_existing,
                                         *selection);
        entry.target_folder_relative_path = selection->relative_path;
        entry.folder_tree_routing_explanation = FolderTreeRoutingExplanation::build(
            {semantic_category, semantic_subcategory, semantic_target, *selection, best_existing, structure_profile});
        entry.folder_tree_mode = true;
        entry.target_folder_suggested_new = selection->suggested_new;
        entry.target_folder_exists = selection->exists;
        entry.folder_tree_allow_new_folders = allow_new_folders;
        filtered.push_back(std::move(entry));
    }
    return filtered;
}

std::vector<CategorizedFile> refresh_stale_content_entries(
    DatabaseManager& database, const Settings& settings, std::vector<CategorizedFile> entries,
    const std::function<std::string(const CategorizedFile&)>& entry_key,
    std::unordered_set<std::string>& pending_refresh) {
    std::vector<CategorizedFile> current;
    current.reserve(entries.size());
    for (auto& entry : entries) {
        const bool image = cached_entry_is_supported_image(entry);
        const bool document = cached_entry_is_supported_document(entry);
        const bool needs_content = (settings.get_analyze_images_by_content() && image) ||
                                   (settings.get_analyze_documents_by_content() && document);
        if (needs_content) {
            const auto path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
            const auto key = ContentAnalysisCache::make_key(path, content_analyzer_id(settings, image, path));
            const auto cache = database.content_analysis_cache();
            const auto evidence = key ? cache.find(*key) : std::nullopt;
            if (evidence) {
                entry.learning_context = (image ? "Image description: " : "Document summary: ") + evidence->description;
            } else {
                entry.learning_context.clear();
                if (key && !cache.find_unavailable(*key))
                    pending_refresh.insert(entry_key(entry));
            }
        }
        // Keep the previous category and route until new content evidence succeeds.
        current.push_back(std::move(entry));
    }
    return current;
}

/**
 * @brief Check both category levels.
 * @param entry Cached row.
 * @return True for a complete category pair.
 */
bool has_category(const CategorizedFile& entry) {
    return !entry.category.empty() && !entry.subcategory.empty();
}

/**
 * @brief Recognize blank or placeholder category labels.
 * @param value Stored label.
 * @return True when the label carries no category.
 */
bool is_missing_category_label(const std::string& value) {
    std::string trimmed = value;
    const auto not_space = [](unsigned char ch) { return !TextEncoding::ascii_space(ch); };
    trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), not_space));
    trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), not_space).base(), trimmed.end());
    if (trimmed.empty()) {
        return true;
    }
    std::transform(trimmed.begin(), trimmed.end(), trimmed.begin(),
                   [](unsigned char ch) { return static_cast<char>(TextEncoding::ascii_lower(ch)); });
    return trimmed == "uncategorized";
}

/**
 * @brief Strip generated date metadata before reapplying current settings.
 * @param entry Row to normalize.
 * @param is_image_entry Whether image dates apply.
 * @param is_document_entry Whether document dates apply.
 * @return True when category storage needs updating.
 */
bool normalize_cached_date_category(CategorizedFile& entry, bool is_image_entry, bool is_document_entry) {
    auto strip_kind = [](std::string& value, CategoryDateSuffix::Kind kind) {
        if (auto stripped = CategoryDateSuffix::strip_generated_suffix(value, kind)) {
            value = *stripped;
            return true;
        }
        return false;
    };

    bool changed = false;
    if (is_image_entry) {
        changed = strip_kind(entry.category, CategoryDateSuffix::Kind::Image) || changed;
        changed = strip_kind(entry.canonical_category, CategoryDateSuffix::Kind::Image) || changed;
    }
    if (is_document_entry) {
        changed = strip_kind(entry.category, CategoryDateSuffix::Kind::Document) || changed;
        changed = strip_kind(entry.canonical_category, CategoryDateSuffix::Kind::Document) || changed;
    }
    if (changed && entry.canonical_category.empty()) {
        entry.canonical_category = entry.category;
    }
    return changed;
}
}  // namespace

AnalysisCoordinator::AnalysisCoordinator(AnalysisWorkflowContext context) : app_(std::move(context)) {}

std::string AnalysisCoordinator::resolve_document_prompt_name(const std::string& original_name,
                                                              const std::string& suggested_name) {
    return suggested_name.empty() ? original_name : suggested_name;
}

std::string AnalysisCoordinator::build_image_prompt_path(const std::string& full_path, const std::string& prompt_name,
                                                         const std::string& description) {
    const auto entry_path = Utils::utf8_to_path(full_path);
    const std::string effective_name = prompt_name.empty() ? Utils::path_to_utf8(entry_path.filename()) : prompt_name;
    std::string prompt_path = Utils::path_to_utf8(entry_path.parent_path() / Utils::utf8_to_path(effective_name));
    if (!description.empty()) {
        prompt_path += "\nImage description: " + description;
    }
    return prompt_path;
}

std::string AnalysisCoordinator::build_document_prompt_path(const std::string& full_path,
                                                            const std::string& prompt_name,
                                                            const std::string& summary) {
    const auto entry_path = Utils::utf8_to_path(full_path);
    const std::string effective_name = prompt_name.empty() ? Utils::path_to_utf8(entry_path.filename()) : prompt_name;
    std::string prompt_path = Utils::path_to_utf8(entry_path.parent_path() / Utils::utf8_to_path(effective_name));
    if (!summary.empty()) {
        prompt_path += "\nDocument summary: " + summary;
    }
    return prompt_path;
}

/**
 * @brief Decide whether an entry passes the active content-only filters.
 * @param entry Scanned file or directory.
 * @param images Include supported images.
 * @param documents Include supported documents.
 * @return True for a selected content type.
 */
static bool selected_content(const FileEntry& entry, bool images, bool documents) {
    if (entry.type != FileType::File)
        return false;
    const auto full_path = Utils::utf8_to_path(entry.full_path);
    return (images && LlavaImageAnalyzer::is_supported_image(full_path)) ||
           (documents && DocumentTextAnalyzer::is_supported_document(full_path));
}

/**
 * @brief Compare a pending name with its source.
 * @param entry Cached file.
 * @return True when the suggestion already matches.
 */
static bool matches_filename(const CategorizedFile& entry) {
    return !entry.suggested_name.empty() && to_lower(entry.suggested_name) == to_lower(entry.file_name);
}

/**
 * @brief Select uncategorized suggestions for rename review.
 * @param entry Cached file.
 * @param allowed Enabled rename source.
 * @param renamed Already applied or matching.
 * @param rename_only Active rename mode.
 * @return True for a pending rename.
 */
static bool pending_rename(const CategorizedFile& entry, bool allowed, bool renamed, bool rename_only) {
    return allowed && !renamed && (entry.rename_only || (rename_only && !entry.suggested_name.empty()));
}

namespace analysis_detail {
/**
 * @brief Fold filename bytes for case-insensitive comparison.
 * @param value Filename to normalize.
 * @return ASCII lowercase form.
 */
std::string to_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(TextEncoding::ascii_lower(ch)); });
    return value;
}

bool cached_entry_is_supported_media(const CategorizedFile& entry) {
    return entry.type == FileType::File &&
           MediaRenameMetadataService::is_supported_media(Utils::utf8_to_path(entry.file_name));
}

std::string to_utf8(const QString& value) {
    const QByteArray bytes = value.toUtf8();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}
std::optional<bool> read_env_bool(const char* key) {
    const char* value = std::getenv(key);
    if (!value || value[0] == '\0') {
        return std::nullopt;
    }
    std::string lowered = value;
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(TextEncoding::ascii_lower(c)); });
    if (lowered == "1" || lowered == "true" || lowered == "yes" || lowered == "on") {
        return true;
    }
    if (lowered == "0" || lowered == "false" || lowered == "no" || lowered == "off") {
        return false;
    }
    return std::nullopt;
}

std::string content_analyzer_id(const Settings& settings, bool image, const std::filesystem::path& path) {
    const auto word_suffix = [](int words) {
        return words == kDefaultFilenameWords ? std::string() : ":words=" + std::to_string(words);
    };
    if (image) {
        if (const auto id = http_endpoint_id_from_visual_model_id(settings.get_visual_model_id())) {
            const auto endpoint = settings.find_custom_api_endpoint(*id);
            return "image-http-v1:" + endpoint.id + ":" + endpoint.base_url + ":" + endpoint.model +
                   ":enabled=" + std::to_string(endpoint.image_analysis_enabled) +
                   word_suffix(settings.get_image_filename_words());
        }
        return "image-v2:" + settings.get_visual_model_id() + word_suffix(settings.get_image_filename_words());
    }
    const auto endpoint = settings.find_custom_api_endpoint(settings.get_active_custom_api_id());
    const auto custom = settings.find_custom_llm(settings.get_active_custom_llm_id());
    const auto character_limit = DocumentTextAnalyzer::Settings{}.max_characters;
    const char* context_cap = std::getenv("AI_FILE_SORTER_DOCUMENT_MAX_CONTEXT_TOKENS");
    return "document-v2:" + std::to_string(static_cast<int>(settings.get_llm_choice())) + ":" +
           settings.get_openai_model() + ":" + settings.get_gemini_model() + ":" + custom.id + ":" + custom.path + ":" +
           endpoint.id + ":" + endpoint.base_url + ":" + endpoint.model + ":" + std::to_string(character_limit) +
           ":context-cap=" + (context_cap ? context_cap : "auto") +
           word_suffix(settings.get_document_filename_words()) + DocumentTextAnalyzer::extraction_cache_suffix(path);
}
void apply_category_date(CategorizedFile& entry, const std::string& date, CategoryDateSuffix::Kind kind) {
    std::string base_category = CategoryDateSuffix::strip_date_suffix(entry.category, date);
    if (auto stripped = CategoryDateSuffix::strip_generated_suffix(base_category, kind)) {
        base_category = *stripped;
    }
    std::string canonical_category = entry.canonical_category.empty() ? base_category : entry.canonical_category;
    canonical_category = CategoryDateSuffix::strip_date_suffix(canonical_category, date);
    if (auto stripped = CategoryDateSuffix::strip_generated_suffix(canonical_category, kind)) {
        canonical_category = *stripped;
    }

    entry.category = CategoryDateSuffix::append_date_suffix(base_category, date);
    entry.canonical_category = canonical_category.empty() ? base_category : canonical_category;
}

Run::Run(AnalysisWorkflowContext& app) : app_(app) {
    images.rename_only = rename_images_only;
    images.add_date = add_image_date_to_category;
    documents.rename_only = rename_documents_only;
    documents.add_date = add_document_date;
}

bool Run::update_stop() {
    if (!stop_requested && app_.should_abort_analysis()) {
        stop_requested = true;
    }
    return stop_requested;
}

std::string Run::file_key(const CategorizedFile& entry) const {
    if (!use_full_path_keys) {
        return app_.results_coordinator.cache_key(entry.file_name);
    }
    return app_.results_coordinator.cache_key(
        Utils::path_to_utf8(Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name)));
}

std::string Run::entry_key(const FileEntry& entry) const {
    return app_.results_coordinator.cache_key(use_full_path_keys ? entry.full_path : entry.file_name);
}

bool Run::complete_content_refresh(const FileEntry& entry, bool rename_only) {
    const auto key = entry_key(entry);
    if (rename_only || !content_refresh_keys.contains(key) || app_.stop_analysis.load() || update_stop()) {
        return false;
    }
    if (!app_.db_manager.remove_file_categorization(
            Utils::path_to_utf8(Utils::utf8_to_path(entry.full_path).parent_path()), entry.file_name, entry.type)) {
        throw std::runtime_error("Could not refresh the cached categorization after content analysis.");
    }
    completed_content_refresh.insert(key);
    return true;
}

void Run::update_cached_suggestion(const Index& indices, const FileEntry& entry, const std::string& suggested_name,
                                   bool force) {
    const auto it = indices.find(entry_key(entry));
    if (it == indices.end()) {
        return;
    }
    auto& cached_entry = app_.already_categorized_files[it->second];
    if (!force && cached_entry.suggested_name == suggested_name) {
        return;
    }
    cached_entry.suggested_name = suggested_name;
    persist_cached_suggestion(cached_entry, suggested_name);
}

void Run::persist_cached_suggestion(const CategorizedFile& entry, const std::string& suggested_name) {
    DatabaseManager::ResolvedCategory resolved = resolve_entry_for_storage(entry);
    const std::string file_type_label = file_type_cache_label(entry.type);
    app_.db_manager.insert_or_update_file_with_categorization(entry.file_name, file_type_label, entry.file_path,
                                                              resolved, entry.used_consistency_hints, suggested_name,
                                                              entry.rename_only, entry.rename_applied);
}

void Run::persist_progress(const FileEntry& entry, const std::string& suggested_name, bool rename_only) {
    if (!rename_only && suggested_name.empty()) {
        return;
    }
    const auto entry_path = Utils::utf8_to_path(entry.full_path);
    const std::string dir_path = Utils::path_to_utf8(entry_path.parent_path());
    const auto cached_entry = app_.db_manager.get_categorized_file(dir_path, entry.file_name, entry.type);

    std::string category;
    std::string subcategory;
    bool used_consistency = false;
    bool rename_applied = false;
    DatabaseManager::ResolvedCategory resolved{0, "", ""};

    if (cached_entry) {
        category = cached_entry->category;
        subcategory = cached_entry->subcategory;
        if (is_missing_category_label(category)) {
            category.clear();
        }
        if (is_missing_category_label(subcategory)) {
            subcategory.clear();
        }
        if (!category.empty()) {
            resolved.category = category;
            resolved.subcategory = subcategory;
            resolved.taxonomy_id = cached_entry->taxonomy_id;
        }
        resolved.target_folder_relative_path = cached_entry->target_folder_relative_path;
        resolved.folder_tree_mode = cached_entry->folder_tree_mode;
        resolved.target_folder_suggested_new = cached_entry->target_folder_suggested_new;
        resolved.target_folder_exists = cached_entry->target_folder_exists;
        resolved.folder_tree_allow_new_folders = cached_entry->folder_tree_allow_new_folders;
        used_consistency = cached_entry->used_consistency_hints;
        rename_applied = cached_entry->rename_applied;
    }

    const std::string file_type_label = file_type_cache_label(entry.type);
    app_.db_manager.insert_or_update_file_with_categorization(entry.file_name, file_type_label, dir_path, resolved,
                                                              used_consistency, suggested_name, rename_only,
                                                              rename_applied);
}

DatabaseManager::ResolvedCategory Run::resolve_entry_for_storage(const CategorizedFile& entry) {
    const std::string canonical_category = entry.canonical_category.empty() ? entry.category : entry.canonical_category;
    const std::string canonical_subcategory =
        entry.canonical_subcategory.empty() ? entry.subcategory : entry.canonical_subcategory;
    auto attach_folder_tree_metadata = [&entry](DatabaseManager::ResolvedCategory& resolved) {
        resolved.target_folder_relative_path = entry.target_folder_relative_path;
        resolved.folder_tree_mode = entry.folder_tree_mode;
        resolved.target_folder_suggested_new = entry.target_folder_suggested_new;
        resolved.target_folder_exists = entry.target_folder_exists;
        resolved.folder_tree_allow_new_folders = entry.folder_tree_allow_new_folders;
        return resolved;
    };
    if (!canonical_category.empty()) {
        auto resolved = app_.db_manager.resolve_category(canonical_category, canonical_subcategory);
        return attach_folder_tree_metadata(resolved);
    }
    auto resolved = app_.db_manager.resolve_category_for_language(entry.category, entry.subcategory,
                                                                  app_.settings.get_category_language());
    return attach_folder_tree_metadata(resolved);
}

void Run::persist_analysis_results(const Results& entries) {
    for (const auto& entry : entries) {
        std::string category = entry.category;
        std::string subcategory = entry.subcategory;
        if (is_missing_category_label(category)) {
            category.clear();
        }
        if (is_missing_category_label(subcategory)) {
            subcategory.clear();
        }
        if (category.empty() && subcategory.empty() && entry.suggested_name.empty()) {
            continue;
        }

        DatabaseManager::ResolvedCategory resolved{0, "", ""};
        if (!category.empty()) {
            resolved = resolve_entry_for_storage(entry);
        }

        const std::string file_type_label = file_type_cache_label(entry.type);
        app_.db_manager.insert_or_update_file_with_categorization(
            entry.file_name, file_type_label, entry.file_path, resolved, entry.used_consistency_hints,
            entry.suggested_name, entry.rename_only, entry.rename_applied);
    }
}

void Run::suggest_plugin() {
    if (!app_.suggest_johnny_decimal_plugin) {
        return;
    }
    if (!app_.suggest_johnny_decimal_plugin()) {
        return;
    }
    app_.stop_analysis.store(true);
    throw AnalysisCancelled("Johnny.Decimal plugin obtain requested.");
}

Results Run::load_cache(const std::string& directory_path) {
    auto raw_cached_entries = app_.categorization_service.load_cached_entries(directory_path);
    if (process_images_only || process_documents_only) {
        // Exclude cached types before scheduling content refresh or creating analysis indices.
        std::erase_if(raw_cached_entries, [&](const CategorizedFile& entry) {
            return !(process_images_only && cached_entry_is_supported_image(entry)) &&
                   !(process_documents_only && cached_entry_is_supported_document(entry));
        });
    }
    for (const auto& entry : raw_cached_entries) {
        if (entry.rename_applied) {
            renamed_files.insert(file_key(entry));
        }
    }
    auto key = [this](const CategorizedFile& entry) { return file_key(entry); };
    return prepare_cached_entries_for_sorting_mode(
        app_.db_manager,
        refresh_stale_content_entries(app_.db_manager, app_.settings, std::move(raw_cached_entries), key,
                                      pending_content_refresh),
        folder_tree_sorting, app_.settings.get_effective_destination_folder(directory_path),
        app_.settings.get_suggest_new_folders(), app_.categorization_service.folder_structure_profiles(),
        [this] { suggest_plugin(); });
}

void Run::queue_cached(ContentBatch& batch, const CategorizedFile& entry, bool refresh_content) {
    const auto entry_index = app_.already_categorized_files.size();
    app_.already_categorized_files.push_back(entry);
    batch.cached_indices.emplace(file_key(entry), entry_index);
    if (refresh_content)
        content_refresh_keys.insert(file_key(entry));
    const auto full_path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
    batch.entries.push_back(FileEntry{Utils::path_to_utf8(full_path), entry.file_name, entry.type});
}

bool Run::allow_rename(const CategorizedFile& entry, bool image, bool document) const {
    return (image && allow_cached_image_renames) || (document && allow_cached_document_renames) ||
           (add_audio_video_metadata_to_filename && cached_entry_is_supported_media(entry));
}

void Run::route_cached(CategorizedFile entry) {
    const bool image = cached_entry_is_supported_image(entry);
    const bool document = cached_entry_is_supported_document(entry);
    if (normalize_cached_date_category(entry, image, document) && !entry.category.empty()) {
        persist_cached_suggestion(entry, entry.suggested_name);
    }
    const bool already_renamed = entry.rename_applied || matches_filename(entry);
    if (already_renamed)
        renamed_files.insert(file_key(entry));
    const bool allowed = allow_rename(entry, image, document);
    const bool rename_only = (image && rename_images_only) || (document && rename_documents_only);
    if (!has_category(entry)) {
        if (pending_rename(entry, allowed, already_renamed, rename_only)) {
            entry.rename_only = true;
            pending_renames.push_back(std::move(entry));
        }
        return;
    }
    if (!allowed) {
        entry.suggested_name.clear();
        entry.rename_only = false;
    }
    route_categorized(entry, image, document, already_renamed, rename_only);
}

/**
 * @brief Schedule stale content regardless of the current rename preference.
 * @param refresh Stale evidence.
 * @param offer_name Renaming enabled for this type.
 * @param missing_name No applied or pending suggestion.
 * @return True when the analyzer has work.
 */
static bool should_queue(bool refresh, bool offer_name, bool missing_name) {
    return refresh || (offer_name && missing_name);
}

void Run::route_categorized(CategorizedFile& entry, bool image, bool document, bool already_renamed, bool rename_only) {
    const bool refresh = pending_content_refresh.contains(file_key(entry));
    const bool needs_name = !already_renamed && entry.suggested_name.empty();

    if (rename_only && !refresh) {
        if (needs_name)
            return;
        entry.rename_only = true;
    } else if (image && should_queue(refresh, wants_visual_rename, needs_name)) {
        queue_cached(images, entry, refresh);
        return;
    } else if (document && should_queue(refresh, wants_document_rename, needs_name)) {
        queue_cached(documents, entry, refresh);
        return;
    }
    app_.already_categorized_files.push_back(std::move(entry));
}

void Run::prepare_cache(const std::string& directory_path) {
    app_.prune_empty_cached_entries_for(directory_path);
    auto cached_entries = load_cache(directory_path);
    pending_renames.reserve(cached_entries.size());
    app_.already_categorized_files.clear();
    app_.already_categorized_files.reserve(cached_entries.size());
    for (auto& entry : cached_entries) {
        route_cached(std::move(entry));
    }
    update_stop();
    app_.log_cached_highlights();
}

void Run::scan(const std::string& directory_path) {
    auto cached_file_names =
        app_.results_coordinator.extract_file_names(app_.already_categorized_files, use_full_path_keys);
    if ((rename_images_only || rename_documents_only) && !pending_renames.empty()) {
        for (const auto& entry : pending_renames) {
            cached_file_names.insert(file_key(entry));
        }
    }
    scan_options = app_.effective_scan_options();
    app_.files_to_categorize = app_.results_coordinator.find_files_to_categorize(directory_path, scan_options,
                                                                                 cached_file_names, use_full_path_keys);
    if (process_images_only || process_documents_only) {
        std::erase_if(app_.files_to_categorize, [this](const FileEntry& entry) {
            return !selected_content(entry, process_images_only, process_documents_only);
        });
    }
    if (app_.filter_file_entries) {
        app_.filter_file_entries(app_.files_to_categorize);
    }
    app_.core_logger->debug("Found {} item(s) pending categorization in '{}'.", app_.files_to_categorize.size(),
                            directory_path);

    app_.log_pending_queue();
    update_stop();

    app_.append_progress(to_utf8(app_.tr("[PROCESS] Letting the AI do its magic...")));
}

void Run::split_entries() {
    Entries new_images;
    Entries new_documents;
    AnalysisEntryRouter::split_entries_for_analysis(
        app_.files_to_categorize, analyze_images, analyze_documents, process_images_only, process_documents_only,
        rename_images_only, rename_documents_only, app_.settings.get_categorize_files(), use_full_path_keys,
        renamed_files, new_images, new_documents, other_entries);
    std::move(images.entries.begin(), images.entries.end(), std::back_inserter(new_images));
    images.entries = std::move(new_images);
    std::move(documents.entries.begin(), documents.entries.end(), std::back_inserter(new_documents));
    documents.entries = std::move(new_documents);
}

Entries Run::stage_entries(const ContentBatch& batch) const {
    Entries items;
    items.reserve(batch.entries.size());
    for (const auto& entry : batch.entries) {
        if (batch.rename_only && renamed_files.contains(entry_key(entry)))
            continue;
        items.push_back(entry);
    }
    return items;
}

void Run::plan_progress() {
    auto image_stage_entries = stage_entries(images);
    auto document_stage_entries = stage_entries(documents);
    images.has_work = !image_stage_entries.empty();
    documents.has_work = !document_stage_entries.empty();
    Entries planned_categorization_entries;
    std::unordered_set<std::string> planned_categorization_seen;
    planned_categorization_entries.reserve(other_entries.size() + images.entries.size() + documents.entries.size());
    auto append_planned_categorization_entry = [this, &planned_categorization_seen,
                                                &planned_categorization_entries](const FileEntry& entry) {
        const std::string key = entry_key(entry);
        if (planned_categorization_seen.contains(key)) {
            return;
        }
        planned_categorization_seen.insert(key);
        planned_categorization_entries.push_back(entry);
    };

    for (const auto& entry : other_entries) {
        append_planned_categorization_entry(entry);
    }
    for (const auto* batch : {&images, &documents}) {
        if (batch->rename_only)
            continue;
        for (const auto& entry : batch->entries) {
            if (!batch->cached_indices.contains(entry_key(entry))) {
                append_planned_categorization_entry(entry);
            }
        }
    }

    std::vector<AnalysisProgressStagePlan> progress_stages;
    if (images.has_work) {
        progress_stages.push_back({ProgressStageId::ImageAnalysis, std::move(image_stage_entries)});
    }
    if (documents.has_work) {
        progress_stages.push_back({ProgressStageId::DocumentAnalysis, std::move(document_stage_entries)});
    }
    if (!planned_categorization_entries.empty()) {
        progress_stages.push_back({ProgressStageId::Categorization, std::move(planned_categorization_entries)});
    }

    app_.configure_progress_stages(progress_stages);
    if (!progress_stages.empty()) {
        app_.set_progress_active_stage(progress_stages.front().id);
    }
}

AnalysisRunResult Run::validate_destination(const std::string& directory_path) {
    if (app_.settings.get_sorting_mode() == SortingMode::ExistingFolderTree &&
        (app_.settings.get_categorize_files() || app_.settings.get_categorize_directories())) {
        const auto destination = Utils::utf8_to_path(app_.settings.get_effective_destination_folder(directory_path));
        const auto depth = FolderTreeCatalog::validate_depth(destination, [this] { return update_stop(); });
        if (depth.status == FolderTreeCatalog::DepthValidationStatus::Cancelled) {
            return {AnalysisRunStatus::Cancelled, {}};
        }
        if (depth.status != FolderTreeCatalog::DepthValidationStatus::Valid) {
            return {AnalysisRunStatus::Failed, FolderTreeCatalog::depth_validation_message(depth)};
        }
    }
    return {AnalysisRunStatus::Completed, {}};
}

AnalysisRunResult Run::prepare_review() {
    Results review_entries = app_.already_categorized_files;
    if ((rename_images_only || rename_documents_only) && !pending_renames.empty()) {
        review_entries.insert(review_entries.end(), pending_renames.begin(), pending_renames.end());
    }

    auto actual_files = app_.results_coordinator.list_directory(app_.get_folder_path(), scan_options);
    if (app_.filter_file_entries) {
        app_.filter_file_entries(actual_files);
    }
    app_.new_files_to_sort = app_.results_coordinator.compute_files_to_sort(
        app_.get_folder_path(), scan_options, actual_files, review_entries, app_.settings.get_include_subdirectories());
    app_.core_logger->debug("{} file(s) queued for sorting after analysis.", app_.new_files_to_sort.size());

    if (stop_requested && app_.new_files_to_sort.empty()) {
        return {AnalysisRunStatus::Cancelled, {}};
    }
    return {AnalysisRunStatus::Completed, {}};
}

AnalysisRunResult Run::analyze(const std::string& directory_path) {
    app_.append_progress(to_utf8(app_.tr("[SCAN] Exploring %1").arg(QString::fromStdString(directory_path))));
    update_stop();
    const auto validation = validate_destination(directory_path);
    if (validation.status != AnalysisRunStatus::Completed)
        return validation;
    prepare_cache(directory_path);
    scan(directory_path);
    split_entries();
    plan_progress();

    ImageStage(*this).process();
    DocumentStage(*this).process();
    ReviewStage(*this).process();
    return prepare_review();
}
}  // namespace analysis_detail

AnalysisRunResult AnalysisCoordinator::execute() {
    Utils::set_llm_storage_directory_override(app_.settings.get_llm_storage_dir());

    const std::string directory_path = app_.get_folder_path();
    app_.core_logger->info("Starting analysis for directory '{}'", directory_path);
    try {
        return analysis_detail::Run(app_).analyze(directory_path);
    } catch (const AnalysisCancelled& ex) {
        if (app_.core_logger) {
            app_.core_logger->info("Analysis cancelled: {}", ex.what());
        }
        return {AnalysisRunStatus::Cancelled, {}};
    } catch (const std::exception& ex) {
        app_.core_logger->error("Exception during analysis: {}", ex.what());
        const bool cancelled = app_.stop_analysis.load() ||
                               (app_.text_cpu_fallback_choice_.has_value() && !app_.text_cpu_fallback_choice_.value());
        if (cancelled) {
            return {AnalysisRunStatus::Cancelled, {}};
        }
        return {AnalysisRunStatus::Failed, std::string("Analysis error: ") + ex.what()};
    }
}
