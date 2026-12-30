#include "TextEncoding.hpp"
#include "AnalysisCoordinator.hpp"
#include "ChatCompletionTransport.hpp"
#include "ContentAnalysisUnavailable.hpp"

#include "AnalysisEntryRouter.hpp"
#include "AnalysisProgress.hpp"
#include "BoundedWorkExecutor.hpp"
#include "CategoryDateSuffix.hpp"
#include "CategorizationService.hpp"
#include "DatabaseManager.hpp"
#include "DocumentTextAnalyzer.hpp"
#include "FilenameLocalizationService.hpp"
#include "FolderStructurePattern.hpp"
#include "FolderTreeCatalog.hpp"
#include "FolderTreeRoutingPlan.hpp"
#include "FolderTreeRoutingExplanation.hpp"
#include "ILLMClient.hpp"
#include "ImageAnalyzerFactory.hpp"
#include "ImageRenameMetadataService.hpp"
#include "LlavaImageAnalyzer.hpp"
#include "MediaRenameMetadataService.hpp"
#include "ResultsCoordinator.hpp"
#include "Settings.hpp"
#include "Logger.hpp"
#include "Utils.hpp"
#include "VisualLlmRuntime.hpp"

#include <QByteArray>
#include <QObject>

#include <spdlog/logger.h>

#include <algorithm>
#include <cerrno>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr int kDefaultDocumentOutputTokens = 256;
constexpr std::size_t kBytesPerGiB = 1024ull * 1024ull * 1024ull;

std::size_t local_visual_model_bytes(const VisualLlmRuntime::Backend& backend)
{
    const auto model_path = backend.path_for(VisualModelArtifactKind::Model);
    const auto mmproj_path = backend.path_for(VisualModelArtifactKind::Mmproj);
    if (!model_path || !mmproj_path) {
        return 0;
    }
    std::error_code model_ec;
    std::error_code mmproj_ec;
    const auto model_size = std::filesystem::file_size(*model_path, model_ec);
    const auto mmproj_size = std::filesystem::file_size(*mmproj_path, mmproj_ec);
    if (model_ec || mmproj_ec || model_size == 0) {
        return 0;
    }
    constexpr auto max_bytes = static_cast<std::uintmax_t>(std::numeric_limits<std::size_t>::max());
    if (model_size > max_bytes || mmproj_size > max_bytes - model_size) {
        return std::numeric_limits<std::size_t>::max();
    }
    return static_cast<std::size_t>(model_size + mmproj_size);
}

std::optional<std::size_t> parse_worker_count_env(const char* env_name) {
    const char* raw = std::getenv(env_name);
    if (!raw || *raw == '\0') {
        return std::nullopt;
    }
    errno = 0;
    char* end_ptr = nullptr;
    const long parsed = std::strtol(raw, &end_ptr, 10);
    const int parse_errno = errno;
    if (end_ptr == raw || !end_ptr || *end_ptr != '\0') {
        return std::nullopt;
    }
    if (parse_errno == ERANGE) {
        return parsed > 0 ? std::optional<std::size_t>{8} : std::optional<std::size_t>{1};
    }
    if (parsed >= 1) {
        return static_cast<std::size_t>(std::clamp<long>(parsed, 1, 8));
    }
    return std::nullopt;
}

bool has_dual_visual_gpu_headroom(const VisualLlmRuntime::Backend& backend, bool use_gpu) {
    if (!use_gpu || !Utils::is_cuda_available()) {
        return false;
    }
    const auto mem = Utils::query_cuda_memory();
    if (!mem || mem->free_bytes < 12 * kBytesPerGiB) {
        return false;
    }
    const std::size_t total_model_bytes = local_visual_model_bytes(backend);
    return total_model_bytes > 0 && total_model_bytes <= (mem->free_bytes - 4 * kBytesPerGiB) / 2;
}

std::size_t resolve_visual_worker_count(const Settings& settings,
                                        const VisualLlmRuntime::Backend& backend,
                                        bool use_gpu) {
    if (const auto env_workers = parse_worker_count_env("AI_FILE_SORTER_VISUAL_WORKERS")) {
        return *env_workers;
    }
    const int configured = settings.get_visual_concurrent_workers();
    if (configured > 0) {
        return static_cast<std::size_t>(std::clamp(configured, 1, 8));
    }
    if (backend.descriptor &&
        backend.descriptor->architecture == VisualModelArchitecture::HttpChatCompletion) {
        return 4;
    }
    return has_dual_visual_gpu_headroom(backend, use_gpu) ? 2 : 1;
}

class AnalysisCancelled : public std::runtime_error {
public:
    explicit AnalysisCancelled(const std::string& message)
        : std::runtime_error(message) {}
};

std::string to_utf8(const QString& value)
{
    const QByteArray bytes = value.toUtf8();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

std::string trim_copy(const std::string& value)
{
    auto trimmed = value;
    const auto not_space = [](unsigned char ch) { return !TextEncoding::ascii_space(ch); };
    trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), not_space));
    trimmed.erase(std::find_if(trimmed.rbegin(), trimmed.rend(), not_space).base(), trimmed.end());
    return trimmed;
}

std::string file_type_cache_label(FileType file_type)
{
    return file_type == FileType::Directory ? "D" : "F";
}

std::string routing_category(const CategorizedFile& entry)
{
    return entry.canonical_category.empty() ? entry.category : entry.canonical_category;
}

std::string routing_subcategory(const CategorizedFile& entry)
{
    return entry.canonical_subcategory.empty() ? entry.subcategory : entry.canonical_subcategory;
}

bool cached_entry_is_supported_image(const CategorizedFile& entry)
{
    if (entry.type != FileType::File) {
        return false;
    }
    const auto full_path = Utils::utf8_to_path(entry.file_path) /
                           Utils::utf8_to_path(entry.file_name);
    return LlavaImageAnalyzer::is_supported_image(full_path);
}

bool cached_entry_is_supported_document(const CategorizedFile& entry)
{
    if (entry.type != FileType::File) {
        return false;
    }
    const auto full_path = Utils::utf8_to_path(entry.file_path) /
                           Utils::utf8_to_path(entry.file_name);
    return DocumentTextAnalyzer::is_supported_document(full_path);
}

/**
 * @brief Tests whether a cached entry supports audio/video metadata naming.
 * @param entry Cached file or directory.
 * @return True only for a supported media file.
 */
bool cached_entry_is_supported_media(const CategorizedFile& entry)
{
    return entry.type == FileType::File &&
           MediaRenameMetadataService::is_supported_media(Utils::utf8_to_path(entry.file_name));
}

/**
 * @brief Fills missing media names when categorization predates metadata naming.
 * @param entries Cached and newly categorized entries prepared for review.
 * @param filter_entries Optional host filter restricting analysis to selected files.
 * @param suggest_name Shared provider for localized metadata-based names.
 * @param persist_suggestion Stores each new suggestion without changing its category.
 */
void populate_cached_media_suggestions(
    std::vector<CategorizedFile>& entries,
    const std::function<void(std::vector<FileEntry>&)>& filter_entries,
    const std::function<std::string(const FileEntry&)>& suggest_name,
    const std::function<void(const CategorizedFile&, const std::string&)>& persist_suggestion)
{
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

void strip_cached_date_category_for_routing(CategorizedFile& entry,
                                            bool is_image_entry,
                                            bool is_document_entry)
{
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

void persist_cached_folder_tree_route(
    DatabaseManager& db_manager,
    const CategorizedFile& entry,
    const std::string& destination_root,
    const std::string& fingerprint,
    bool allow_new_folders,
    const std::string& semantic_category,
    const std::string& semantic_subcategory,
    const std::string& semantic_target,
    const std::optional<FolderTreeCatalog::SemanticMatch>& best_existing,
    const FolderTreeCatalog::Selection& selection)
{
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
    db_manager.insert_or_update_folder_tree_routing(entry.file_name,
                                                    file_type_cache_label(entry.type),
                                                    entry.file_path,
                                                    record);
}

std::optional<FolderTreeCatalog::Selection> choose_cached_folder_tree_route(
    DatabaseManager& db_manager,
    const CategorizedFile& entry,
    const FolderTreeCatalog::Catalog& catalog,
    const std::string& destination_root,
    const std::string& fingerprint,
    bool allow_new_folders,
    const std::string& semantic_category,
    const std::string& semantic_subcategory)
{
    if (auto cached = db_manager.get_folder_tree_routing(entry.file_name,
                                                         entry.type,
                                                         entry.file_path,
                                                         destination_root,
                                                         fingerprint,
                                                         allow_new_folders,
                                                         semantic_category,
                                                         semantic_subcategory)) {
        if (auto selection = FolderTreeCatalog::resolve_target_path(cached->target_folder_relative_path,
                                                                    catalog,
                                                                    allow_new_folders)) {
            return selection;
        }
    }

    return std::nullopt;
}

std::vector<CategorizedFile> prepare_cached_entries_for_sorting_mode(
    DatabaseManager& db_manager,
    std::vector<CategorizedFile> entries,
    bool folder_tree_sorting,
    const std::string& destination_root,
    bool allow_new_folders,
    const std::vector<FolderStructurePluginProfile>& plugin_profiles,
    const std::function<void()>& on_johnny_decimal_like_tree)
{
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
        strip_cached_date_category_for_routing(semantic_entry,
                                               cached_entry_is_supported_image(entry),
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
        auto selection = choose_cached_folder_tree_route(db_manager,
                                                         entry,
                                                         catalog,
                                                         destination_root,
                                                         fingerprint,
                                                         allow_new_folders,
                                                         semantic_category,
                                                         semantic_subcategory);
        if (!selection || selection->suggested_new) {
            continue;
        }

        persist_cached_folder_tree_route(db_manager,
                                         entry,
                                         destination_root,
                                         fingerprint,
                                         allow_new_folders,
                                         semantic_category,
                                         semantic_subcategory,
                                         semantic_target,
                                         best_existing,
                                         *selection);
        entry.target_folder_relative_path = selection->relative_path;
        entry.folder_tree_routing_explanation = FolderTreeRoutingExplanation::build({
            semantic_category,
            semantic_subcategory,
            semantic_target,
            *selection,
            best_existing,
            structure_profile
        });
        entry.folder_tree_mode = true;
        entry.target_folder_suggested_new = selection->suggested_new;
        entry.target_folder_exists = selection->exists;
        entry.folder_tree_allow_new_folders = allow_new_folders;
        filtered.push_back(std::move(entry));
    }
    return filtered;
}

QString format_timing_value(double milliseconds)
{
    if (milliseconds >= 1000.0) {
        return QObject::tr("%1 s").arg(milliseconds / 1000.0, 0, 'f', 2);
    }
    if (milliseconds >= 100.0) {
        return QObject::tr("%1 ms").arg(milliseconds, 0, 'f', 0);
    }
    return QObject::tr("%1 ms").arg(milliseconds, 0, 'f', 1);
}

QString format_compute_mode(bool enabled)
{
    return enabled ? QStringLiteral("GPU") : QStringLiteral("CPU");
}

QString summarize_inference_pass(const ImageInferenceDiagnostics& diagnostics)
{
    QString summary = QObject::tr("%1 total").arg(format_timing_value(diagnostics.total_ms));
    summary += QObject::tr(" (tokenize %1, eval %2, gen %3)")
                   .arg(format_timing_value(diagnostics.tokenize_ms),
                        format_timing_value(diagnostics.eval_ms),
                        format_timing_value(diagnostics.generate_ms));
    if (diagnostics.used_image && diagnostics.image_batch_total > 0) {
        summary += QObject::tr(", image batches %1/%2")
                       .arg(diagnostics.image_batch_current)
                       .arg(diagnostics.image_batch_total);
    }
    return summary;
}

std::optional<bool> read_env_bool(const char* key)
{
    const char* value = std::getenv(key);
    if (!value || value[0] == '\0') {
        return std::nullopt;
    }
    std::string lowered = value;
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) {
        return static_cast<char>(TextEncoding::ascii_lower(c));
    });
    if (lowered == "1" || lowered == "true" || lowered == "yes" || lowered == "on") {
        return true;
    }
    if (lowered == "0" || lowered == "false" || lowered == "no" || lowered == "off") {
        return false;
    }
    return std::nullopt;
}

std::string content_analyzer_id(const Settings& settings, bool image)
{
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
    return "document-v2:" + std::to_string(static_cast<int>(settings.get_llm_choice())) +
        ":" + settings.get_openai_model() + ":" + settings.get_gemini_model() +
        ":" + custom.id + ":" + custom.path + ":" + endpoint.id +
        ":" + endpoint.base_url + ":" + endpoint.model + ":" + std::to_string(character_limit) +
        ":context-cap=" + (context_cap ? context_cap : "auto") +
        word_suffix(settings.get_document_filename_words());
}

std::vector<CategorizedFile> refresh_stale_content_entries(
    DatabaseManager& database, const Settings& settings,
    std::vector<CategorizedFile> entries,
    const std::function<std::string(const CategorizedFile&)>& entry_key,
    std::unordered_set<std::string>& pending_refresh)
{
    std::vector<CategorizedFile> current;
    current.reserve(entries.size());
    for (auto& entry : entries) {
        const bool image = cached_entry_is_supported_image(entry);
        const bool document = cached_entry_is_supported_document(entry);
        const bool needs_content = (settings.get_analyze_images_by_content() && image) ||
                                   (settings.get_analyze_documents_by_content() && document);
        if (needs_content) {
            const auto path = Utils::utf8_to_path(entry.file_path) / Utils::utf8_to_path(entry.file_name);
            const auto key = ContentAnalysisCache::make_key(path, content_analyzer_id(settings, image));
            const auto cache = database.content_analysis_cache();
            const auto evidence = key ? cache.find(*key) : std::nullopt;
            if (evidence) {
                entry.learning_context = (image ? "Image description: " : "Document summary: ") + evidence->description;
            } else {
                entry.learning_context.clear();
                if (key && !cache.find_unavailable(*key)) pending_refresh.insert(entry_key(entry));
            }
        }
        // Keep the previous category and route until new content evidence succeeds.
        current.push_back(std::move(entry));
    }
    return current;
}

} // namespace

AnalysisCoordinator::AnalysisCoordinator(AnalysisWorkflowContext context)
    : app_(std::move(context))
{
}

std::string AnalysisCoordinator::resolve_document_prompt_name(const std::string& original_name,
                                                              const std::string& suggested_name)
{
    return suggested_name.empty() ? original_name : suggested_name;
}

std::string AnalysisCoordinator::build_image_prompt_path(const std::string& full_path,
                                                         const std::string& prompt_name,
                                                         const std::string& description)
{
    const auto entry_path = Utils::utf8_to_path(full_path);
    const std::string effective_name =
        prompt_name.empty() ? Utils::path_to_utf8(entry_path.filename()) : prompt_name;
    std::string prompt_path = Utils::path_to_utf8(
        entry_path.parent_path() / Utils::utf8_to_path(effective_name));
    if (!description.empty()) {
        prompt_path += "\nImage description: " + description;
    }
    return prompt_path;
}

std::string AnalysisCoordinator::build_document_prompt_path(const std::string& full_path,
                                                            const std::string& prompt_name,
                                                            const std::string& summary)
{
    const auto entry_path = Utils::utf8_to_path(full_path);
    const std::string effective_name =
        prompt_name.empty() ? Utils::path_to_utf8(entry_path.filename()) : prompt_name;
    std::string prompt_path = Utils::path_to_utf8(
        entry_path.parent_path() / Utils::utf8_to_path(effective_name));
    if (!summary.empty()) {
        prompt_path += "\nDocument summary: " + summary;
    }
    return prompt_path;
}

AnalysisRunResult AnalysisCoordinator::execute()
{
    Utils::set_llm_storage_directory_override(app_.settings.get_llm_storage_dir());

    const std::string directory_path = app_.get_folder_path();
    app_.core_logger->info("Starting analysis for directory '{}'", directory_path);

    bool stop_requested = false;
    auto update_stop = [this, &stop_requested]() {
        if (!stop_requested && app_.should_abort_analysis()) {
            stop_requested = true;
        }
        return stop_requested;
    };

    app_.append_progress(to_utf8(app_.tr("[SCAN] Exploring %1")
                                     .arg(QString::fromStdString(directory_path))));
    update_stop();

    try {
        if (app_.settings.get_sorting_mode() == SortingMode::ExistingFolderTree &&
            (app_.settings.get_categorize_files() || app_.settings.get_categorize_directories())) {
            const auto destination = Utils::utf8_to_path(app_.settings.get_effective_destination_folder(directory_path));
            const auto depth = FolderTreeCatalog::validate_depth(destination, update_stop);
            if (depth.status == FolderTreeCatalog::DepthValidationStatus::Cancelled) {
                return {AnalysisRunStatus::Cancelled, {}};
            }
            if (depth.status != FolderTreeCatalog::DepthValidationStatus::Valid) {
                return {AnalysisRunStatus::Failed, FolderTreeCatalog::depth_validation_message(depth)};
            }
        }
        app_.prune_empty_cached_entries_for(directory_path);
        const bool analyze_images = app_.settings.get_analyze_images_by_content();
        const bool analyze_documents = app_.settings.get_analyze_documents_by_content();
        const bool process_images_only = (analyze_images || app_.independent_file_type_filters) &&
                                         app_.settings.get_process_images_only();
        const bool process_documents_only = (analyze_documents || app_.independent_file_type_filters) &&
                                            app_.settings.get_process_documents_only();
        const bool rename_images_only = analyze_images && app_.settings.get_rename_images_only();
        const bool rename_documents_only = analyze_documents && app_.settings.get_rename_documents_only();
        const bool offer_image_renames = analyze_images && app_.settings.get_offer_rename_images();
        const bool offer_document_renames = analyze_documents && app_.settings.get_offer_rename_documents();
        const bool allow_cached_image_renames = app_.settings.get_offer_rename_images() &&
            (analyze_images || app_.reuse_cached_content_renames_without_analysis);
        const bool allow_cached_document_renames = app_.settings.get_offer_rename_documents() &&
            (analyze_documents || app_.reuse_cached_content_renames_without_analysis);
        const bool wants_visual_rename = offer_image_renames && !rename_images_only;
        const bool wants_document_rename =
            offer_document_renames && !rename_documents_only;
        const bool add_image_date_place_prefixes =
            offer_image_renames &&
            app_.settings.get_add_image_date_place_to_filename();
        const bool add_image_date_to_category =
            analyze_images &&
            app_.settings.get_add_image_date_to_category();
        const bool add_audio_video_metadata_to_filename =
            app_.settings.get_add_audio_video_metadata_to_filename();
        const bool add_document_date =
            analyze_documents && app_.settings.get_add_document_date_to_category();
        const bool use_full_path_keys = app_.settings.get_include_subdirectories();

        const bool folder_tree_sorting =
            app_.settings.get_sorting_mode() == SortingMode::ExistingFolderTree;
        auto suggest_johnny_decimal_plugin = [this]() {
            if (!app_.suggest_johnny_decimal_plugin) {
                return;
            }
            if (!app_.suggest_johnny_decimal_plugin()) {
                return;
            }
            app_.stop_analysis.store(true);
            throw AnalysisCancelled("Johnny.Decimal plugin obtain requested.");
        };
        auto file_key = [this, use_full_path_keys](const CategorizedFile& entry) {
            if (!use_full_path_keys) {
                return app_.results_coordinator.cache_key(entry.file_name);
            }
            return app_.results_coordinator.cache_key(
                Utils::path_to_utf8(Utils::utf8_to_path(entry.file_path) /
                                   Utils::utf8_to_path(entry.file_name)));
        };
        auto is_supported_image_entry = [](const CategorizedFile& entry) {
            if (entry.type != FileType::File) {
                return false;
            }
            const auto full_path = Utils::utf8_to_path(entry.file_path) /
                                   Utils::utf8_to_path(entry.file_name);
            return LlavaImageAnalyzer::is_supported_image(full_path);
        };
        auto is_supported_document_entry = [](const CategorizedFile& entry) {
            if (entry.type != FileType::File) {
                return false;
            }
            const auto full_path = Utils::utf8_to_path(entry.file_path) /
                                   Utils::utf8_to_path(entry.file_name);
            return DocumentTextAnalyzer::is_supported_document(full_path);
        };
        auto raw_cached_entries = app_.categorization_service.load_cached_entries(directory_path);
        if (process_images_only || process_documents_only) {
            // Exclude cached types before scheduling content refresh or creating analysis indices.
            std::erase_if(raw_cached_entries, [&](const CategorizedFile& entry) {
                return !(process_images_only && is_supported_image_entry(entry)) &&
                       !(process_documents_only && is_supported_document_entry(entry));
            });
        }
        std::unordered_set<std::string> renamed_files;
        for (const auto& entry : raw_cached_entries) {
            if (entry.rename_applied) {
                renamed_files.insert(file_key(entry));
            }
        }
        std::unordered_set<std::string> pending_content_refresh;
        std::unordered_set<std::string> content_refresh_keys;
        std::unordered_set<std::string> completed_content_refresh;
        auto cached_entries = prepare_cached_entries_for_sorting_mode(
            app_.db_manager,
            refresh_stale_content_entries(app_.db_manager, app_.settings,
                                          std::move(raw_cached_entries),
                                          file_key, pending_content_refresh),
            folder_tree_sorting,
            app_.settings.get_effective_destination_folder(directory_path),
            app_.settings.get_suggest_new_folders(),
            app_.categorization_service.folder_structure_profiles(),
            suggest_johnny_decimal_plugin);
        std::vector<CategorizedFile> pending_renames;
        pending_renames.reserve(cached_entries.size());
        app_.already_categorized_files.clear();
        app_.already_categorized_files.reserve(cached_entries.size());
        std::vector<FileEntry> cached_image_entries_for_visual;
        std::unordered_map<std::string, size_t> cached_visual_indices;
        std::vector<FileEntry> cached_document_entries_for_analysis;
        std::unordered_map<std::string, size_t> cached_document_indices;
        if (wants_visual_rename) {
            cached_image_entries_for_visual.reserve(cached_entries.size());
            cached_visual_indices.reserve(cached_entries.size());
        }
        if (wants_document_rename) {
            cached_document_entries_for_analysis.reserve(cached_entries.size());
            cached_document_indices.reserve(cached_entries.size());
        }

        auto to_lower = [](std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char ch) { return static_cast<char>(TextEncoding::ascii_lower(ch)); });
            return value;
        };
        auto has_category = [](const CategorizedFile& entry) {
            return !entry.category.empty() && !entry.subcategory.empty();
        };
        auto is_missing_category_label = [](const std::string& value) {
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
        };
        auto entry_key = [this, use_full_path_keys](const FileEntry& entry) {
            return app_.results_coordinator.cache_key(use_full_path_keys ? entry.full_path : entry.file_name);
        };
        auto resolve_entry_for_storage = [this](const CategorizedFile& entry) {
            const std::string canonical_category =
                entry.canonical_category.empty() ? entry.category : entry.canonical_category;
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
            auto resolved = app_.db_manager.resolve_category_for_language(
                entry.category,
                entry.subcategory,
                app_.settings.get_category_language());
            return attach_folder_tree_metadata(resolved);
        };
        auto persist_rename_only_progress =
            [this, &is_missing_category_label](const FileEntry& entry, const std::string& suggested_name) {
                const auto entry_path = Utils::utf8_to_path(entry.full_path);
                const std::string dir_path = Utils::path_to_utf8(entry_path.parent_path());
                const auto cached_entry =
                    app_.db_manager.get_categorized_file(dir_path, entry.file_name, entry.type);

                std::string category;
                std::string subcategory;
                bool used_consistency = false;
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
                }

                const std::string file_type_label = (entry.type == FileType::Directory) ? "D" : "F";
                app_.db_manager.insert_or_update_file_with_categorization(entry.file_name,
                                                                          file_type_label,
                                                                          dir_path,
                                                                          resolved,
                                                                          used_consistency,
                                                                          suggested_name,
                                                                          true);
            };
        auto persist_llm_suggestion_progress =
            [this, &is_missing_category_label](const FileEntry& entry, const std::string& suggested_name) {
                if (suggested_name.empty()) {
                    return;
                }
                const auto entry_path = Utils::utf8_to_path(entry.full_path);
                const std::string dir_path = Utils::path_to_utf8(entry_path.parent_path());
                const auto cached_entry =
                    app_.db_manager.get_categorized_file(dir_path, entry.file_name, entry.type);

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

                const std::string file_type_label = (entry.type == FileType::Directory) ? "D" : "F";
                app_.db_manager.insert_or_update_file_with_categorization(entry.file_name,
                                                                          file_type_label,
                                                                          dir_path,
                                                                          resolved,
                                                                          used_consistency,
                                                                          suggested_name,
                                                                          false,
                                                                          rename_applied);
            };
        auto persist_cached_suggestion =
            [this, &resolve_entry_for_storage](const CategorizedFile& entry, const std::string& suggested_name) {
                DatabaseManager::ResolvedCategory resolved = resolve_entry_for_storage(entry);
                const std::string file_type_label = (entry.type == FileType::Directory) ? "D" : "F";
                app_.db_manager.insert_or_update_file_with_categorization(entry.file_name,
                                                                          file_type_label,
                                                                          entry.file_path,
                                                                          resolved,
                                                                          entry.used_consistency_hints,
                                                                          suggested_name,
                                                                          entry.rename_only,
                                                                          entry.rename_applied);
            };
        auto persist_analysis_results =
            [this, &is_missing_category_label, &resolve_entry_for_storage](
                const std::vector<CategorizedFile>& entries) {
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

                    const std::string file_type_label = (entry.type == FileType::Directory) ? "D" : "F";
                    app_.db_manager.insert_or_update_file_with_categorization(entry.file_name,
                                                                              file_type_label,
                                                                              entry.file_path,
                                                                              resolved,
                                                                              entry.used_consistency_hints,
                                                                              entry.suggested_name,
                                                                              entry.rename_only,
                                                                              entry.rename_applied);
                }
            };
        auto normalize_cached_date_category = [](CategorizedFile& entry,
                                                 bool is_image_entry,
                                                 bool is_document_entry) {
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
        };
        auto persist_cached_date_category_cleanup =
            [this, &resolve_entry_for_storage](const CategorizedFile& entry) {
                if (entry.category.empty()) {
                    return;
                }
                DatabaseManager::ResolvedCategory resolved = resolve_entry_for_storage(entry);
                const std::string file_type_label = (entry.type == FileType::Directory) ? "D" : "F";
                app_.db_manager.insert_or_update_file_with_categorization(entry.file_name,
                                                                          file_type_label,
                                                                          entry.file_path,
                                                                          resolved,
                                                                          entry.used_consistency_hints,
                                                                          entry.suggested_name,
                                                                          entry.rename_only,
                                                                          entry.rename_applied);
            };

        for (const auto& cached_entry : cached_entries) {
            auto entry = cached_entry;
            const bool is_image_entry = is_supported_image_entry(entry);
            const bool is_document_entry = is_supported_document_entry(entry);
            if (normalize_cached_date_category(entry, is_image_entry, is_document_entry)) {
                persist_cached_date_category_cleanup(entry);
            }
            const bool allow_entry_renames =
                (is_image_entry && allow_cached_image_renames) ||
                (is_document_entry && allow_cached_document_renames) ||
                (add_audio_video_metadata_to_filename && cached_entry_is_supported_media(entry));
            const bool suggested_matches =
                !entry.suggested_name.empty() && to_lower(entry.suggested_name) == to_lower(entry.file_name);
            const bool already_renamed = entry.rename_applied || suggested_matches;
            if (already_renamed) {
                renamed_files.insert(file_key(entry));
            }
            if (entry.rename_only && !has_category(entry)) {
                if (!allow_entry_renames) {
                    continue;
                }
                if (!already_renamed) {
                    pending_renames.push_back(entry);
                }
                continue;
            }
            if (!has_category(entry)) {
                if (!entry.suggested_name.empty()) {
                    if (!already_renamed &&
                        allow_entry_renames &&
                        ((rename_images_only && analyze_images && is_image_entry) ||
                         (rename_documents_only && analyze_documents && is_document_entry))) {
                        CategorizedFile adjusted = entry;
                        adjusted.rename_only = true;
                        pending_renames.push_back(std::move(adjusted));
                    }
                }
                continue;
            }
            if (!allow_entry_renames) {
                entry.suggested_name.clear();
                entry.rename_only = false;
            }
            const bool refresh_content = pending_content_refresh.contains(file_key(entry));
            if (rename_images_only && analyze_images && is_image_entry && !refresh_content) {
                if (!already_renamed && entry.suggested_name.empty()) {
                    continue;
                }
                CategorizedFile adjusted = entry;
                adjusted.rename_only = true;
                app_.already_categorized_files.push_back(std::move(adjusted));
                continue;
            }
            if (rename_documents_only && analyze_documents && is_document_entry && !refresh_content) {
                if (!already_renamed && entry.suggested_name.empty()) {
                    continue;
                }
                CategorizedFile adjusted = entry;
                adjusted.rename_only = true;
                app_.already_categorized_files.push_back(std::move(adjusted));
                continue;
            }
            if (is_image_entry && (refresh_content || (wants_visual_rename && entry.suggested_name.empty() && !already_renamed))) {
                const auto entry_index = app_.already_categorized_files.size();
                app_.already_categorized_files.push_back(entry);
                cached_visual_indices.emplace(file_key(entry), entry_index);
                if (refresh_content) content_refresh_keys.insert(file_key(entry));
                const auto full_path = Utils::utf8_to_path(entry.file_path) /
                                       Utils::utf8_to_path(entry.file_name);
                cached_image_entries_for_visual.push_back(
                    FileEntry{Utils::path_to_utf8(full_path), entry.file_name, entry.type});
                continue;
            }
            if (is_document_entry && (refresh_content || (wants_document_rename && entry.suggested_name.empty() && !already_renamed))) {
                const auto entry_index = app_.already_categorized_files.size();
                app_.already_categorized_files.push_back(entry);
                cached_document_indices.emplace(file_key(entry), entry_index);
                if (refresh_content) content_refresh_keys.insert(file_key(entry));
                const auto full_path = Utils::utf8_to_path(entry.file_path) /
                                       Utils::utf8_to_path(entry.file_name);
                cached_document_entries_for_analysis.push_back(
                    FileEntry{Utils::path_to_utf8(full_path), entry.file_name, entry.type});
                continue;
            }
            app_.already_categorized_files.push_back(entry);
        }

        update_stop();

        app_.log_cached_highlights();

        auto cached_file_names =
            app_.results_coordinator.extract_file_names(app_.already_categorized_files, use_full_path_keys);
        if ((rename_images_only || rename_documents_only) && !pending_renames.empty()) {
            for (const auto& entry : pending_renames) {
                cached_file_names.insert(file_key(entry));
            }
        }
        const auto scan_options = app_.effective_scan_options();
        app_.files_to_categorize = app_.results_coordinator.find_files_to_categorize(directory_path,
                                                                                     scan_options,
                                                                                     cached_file_names,
                                                                                     use_full_path_keys);
        if (process_images_only || process_documents_only) {
            const bool allow_images = process_images_only;
            const bool allow_documents = process_documents_only;
            app_.files_to_categorize.erase(
                std::remove_if(app_.files_to_categorize.begin(),
                               app_.files_to_categorize.end(),
                               [&](const FileEntry& entry) {
                                   if (entry.type != FileType::File) {
                                       return true;
                                   }
                                   const auto full_path = Utils::utf8_to_path(entry.full_path);
                                   const bool is_image = LlavaImageAnalyzer::is_supported_image(full_path);
                                   const bool is_document =
                                       DocumentTextAnalyzer::is_supported_document(full_path);
                                   if (is_image && allow_images) {
                                       return false;
                                   }
                                   if (is_document && allow_documents) {
                                       return false;
                                   }
                                   return true;
                               }),
                app_.files_to_categorize.end());
        }
        if (app_.filter_file_entries) {
            app_.filter_file_entries(app_.files_to_categorize);
        }
        app_.core_logger->debug("Found {} item(s) pending categorization in '{}'.",
                                app_.files_to_categorize.size(),
                                directory_path);

        app_.log_pending_queue();
        update_stop();

        app_.append_progress(to_utf8(app_.tr("[PROCESS] Letting the AI do its magic...")));

        std::vector<FileEntry> image_entries;
        std::vector<FileEntry> document_entries;
        std::vector<FileEntry> other_entries;
        AnalysisEntryRouter::split_entries_for_analysis(app_.files_to_categorize,
                                                        analyze_images,
                                                        analyze_documents,
                                                        process_images_only,
                                                        process_documents_only,
                                                        rename_images_only,
                                                        rename_documents_only,
                                                        app_.settings.get_categorize_files(),
                                                        use_full_path_keys,
                                                        renamed_files,
                                                        image_entries,
                                                        document_entries,
                                                        other_entries);
        if (!cached_image_entries_for_visual.empty()) {
            image_entries.insert(image_entries.end(),
                                 cached_image_entries_for_visual.begin(),
                                 cached_image_entries_for_visual.end());
        }
        if (!cached_document_entries_for_analysis.empty()) {
            document_entries.insert(document_entries.end(),
                                    cached_document_entries_for_analysis.begin(),
                                    cached_document_entries_for_analysis.end());
        }

        using ProgressStageId = AnalysisProgressStageId;

        std::vector<FileEntry> image_stage_entries;
        image_stage_entries.reserve(image_entries.size());
        for (const auto& entry : image_entries) {
            const bool already_renamed = renamed_files.contains(entry_key(entry));
            if (already_renamed && rename_images_only) {
                continue;
            }
            image_stage_entries.push_back(entry);
        }

        std::vector<FileEntry> document_stage_entries;
        document_stage_entries.reserve(document_entries.size());
        for (const auto& entry : document_entries) {
            const bool already_renamed = renamed_files.contains(entry_key(entry));
            if (already_renamed && rename_documents_only) {
                continue;
            }
            document_stage_entries.push_back(entry);
        }

        std::vector<FileEntry> planned_categorization_entries;
        std::unordered_set<std::string> planned_categorization_seen;
        planned_categorization_entries.reserve(other_entries.size() +
                                               image_entries.size() +
                                               document_entries.size());
        auto append_planned_categorization_entry = [&](const FileEntry& entry) {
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
        if (!rename_images_only) {
            for (const auto& entry : image_entries) {
                if (cached_visual_indices.contains(entry_key(entry))) {
                    continue;
                }
                append_planned_categorization_entry(entry);
            }
        }
        if (!rename_documents_only) {
            for (const auto& entry : document_entries) {
                if (cached_document_indices.contains(entry_key(entry))) {
                    continue;
                }
                append_planned_categorization_entry(entry);
            }
        }

        std::vector<AnalysisProgressStagePlan> progress_stages;
        if (!image_stage_entries.empty()) {
            progress_stages.push_back({ProgressStageId::ImageAnalysis, image_stage_entries});
        }
        if (!document_stage_entries.empty()) {
            progress_stages.push_back({ProgressStageId::DocumentAnalysis, document_stage_entries});
        }
        if (!planned_categorization_entries.empty()) {
            progress_stages.push_back({ProgressStageId::Categorization, planned_categorization_entries});
        }

        app_.configure_progress_stages(progress_stages);
        if (!progress_stages.empty()) {
            app_.set_progress_active_stage(progress_stages.front().id);
        }

        struct ImageAnalysisInfo {
            std::string suggested_name;
            std::optional<std::string> localized_suggested_name;
            std::string prompt_name;
            std::string prompt_path;
            bool suggestion_is_localizable{false};
        };

        struct DocumentAnalysisInfo {
            std::string suggested_name;
            std::optional<std::string> localized_suggested_name;
            std::string prompt_name;
            std::string prompt_path;
            bool suggestion_is_localizable{false};
        };

        std::unordered_map<std::string, ImageAnalysisInfo> image_info;
        std::vector<FileEntry> image_entries_for_llm;
        image_entries_for_llm.reserve(image_entries.size());
        std::vector<FileEntry> analyzed_image_entries;
        analyzed_image_entries.reserve(image_entries.size());

        std::unordered_map<std::string, DocumentAnalysisInfo> document_info;
        std::unordered_map<std::string, std::string> image_dates;
        std::unordered_map<std::string, std::string> document_dates;
        std::vector<FileEntry> document_entries_for_llm;
        document_entries_for_llm.reserve(document_entries.size());
        std::vector<FileEntry> analyzed_document_entries;
        analyzed_document_entries.reserve(document_entries.size());
        std::unique_ptr<ImageRenameMetadataService> image_metadata_service;
        std::unique_ptr<MediaRenameMetadataService> media_metadata_service;
        std::unordered_map<std::string, std::string> media_rename_suggestions;
        if (add_image_date_place_prefixes || add_image_date_to_category) {
            image_metadata_service =
                std::make_unique<ImageRenameMetadataService>(app_.settings.get_config_dir(),
                    ImageRenameMetadataService::Options{
                        .allow_online_place_lookup = add_image_date_place_prefixes});
        }
        if (add_audio_video_metadata_to_filename) {
            media_metadata_service = std::make_unique<MediaRenameMetadataService>();
        }

        FilenameLocalizationService filename_localization_service(app_.core_logger);
        std::unique_ptr<ILLMClient> filename_localization_llm;
        std::unordered_map<std::string, std::string> localized_suggested_name_cache;
        const CategoryLanguage rename_language = app_.settings.get_category_language();

        auto ensure_filename_localization_llm = [&]() -> ILLMClient* {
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
        };

        auto resolve_localized_suggested_name =
            [&](const std::string& item_key,
                const std::string& file_name,
                const std::string& suggested_name,
                bool should_localize) -> std::string {
                if (!app_.localize_suggested_names ||
                    !should_localize ||
                    suggested_name.empty() ||
                    rename_language == CategoryLanguage::English ||
                    to_lower(suggested_name) == to_lower(file_name)) {
                    return suggested_name;
                }

                const std::string cache_key = item_key + '\n' + suggested_name;
                if (const auto it = localized_suggested_name_cache.find(cache_key);
                    it != localized_suggested_name_cache.end()) {
                    return it->second;
                }

                ILLMClient* const llm = ensure_filename_localization_llm();
                if (!llm) {
                    localized_suggested_name_cache.emplace(cache_key, suggested_name);
                    return suggested_name;
                }

                const std::string localized =
                    filename_localization_service.localize_filename(suggested_name,
                                                                   rename_language,
                                                                   *llm);
                localized_suggested_name_cache.emplace(cache_key, localized);
                localized_suggested_name_cache.emplace(item_key + '\n' + localized, localized);
                return localized;
            };

        auto enrich_image_suggestion = [&](const FileEntry& entry,
                                            const std::string& raw_suggested_name) {
            if (!add_image_date_place_prefixes) {
                return raw_suggested_name;
            }
            return image_metadata_service->enrich_suggested_name(Utils::utf8_to_path(entry.full_path),
                                                                  raw_suggested_name);
        };
        auto cache_image_date = [&](const FileEntry& entry) {
            if (!add_image_date_to_category || !image_metadata_service) {
                return;
            }
            const std::string key = entry_key(entry);
            if (image_dates.contains(key)) {
                return;
            }
            if (const auto date =
                    image_metadata_service->extract_capture_date(Utils::utf8_to_path(entry.full_path))) {
                image_dates.emplace(key, *date);
            }
        };

        auto complete_content_refresh = [&](const FileEntry& entry, bool rename_only) {
            const auto key = entry_key(entry);
            if (rename_only || !content_refresh_keys.contains(key) || app_.stop_analysis.load() || update_stop()) return false;
            if (!app_.db_manager.remove_file_categorization(
                    Utils::path_to_utf8(Utils::utf8_to_path(entry.full_path).parent_path()), entry.file_name, entry.type)) {
                throw std::runtime_error("Could not refresh the cached categorization after content analysis.");
            }
            completed_content_refresh.insert(key);
            return true;
        };

        // Consume recorded outcomes before initializing a visual backend.
        std::vector<FileEntry> uncached_images;
        for (const auto& entry : image_entries) {
            if (update_stop()) {
                break;
            }
            const bool already_renamed = renamed_files.contains(entry_key(entry));
            if (already_renamed && rename_images_only) {
                continue;
            }
            const auto key = ContentAnalysisCache::make_key(Utils::utf8_to_path(entry.full_path),
                content_analyzer_id(app_.settings, true));
            const auto evidence = key ? app_.db_manager.content_analysis_cache().find(*key) : std::nullopt;
            if (!evidence) {
                if (key && app_.db_manager.content_analysis_cache().find_unavailable(*key)) {
                    const auto suggested = already_renamed ? std::string() : enrich_image_suggestion(entry, entry.file_name);
                    image_info.emplace(entry_key(entry), ImageAnalysisInfo{
                        suggested, std::nullopt, entry.file_name, entry.full_path, false});
                    analyzed_image_entries.push_back(entry);
                    cache_image_date(entry);
                    const auto cached_index = cached_visual_indices.find(entry_key(entry));
                    if (cached_index != cached_visual_indices.end()) {
                        auto& cached_entry = app_.already_categorized_files[cached_index->second];
                        cached_entry.suggested_name = suggested;
                        persist_cached_suggestion(cached_entry, suggested);
                    }
                    if (rename_images_only) persist_rename_only_progress(entry, suggested);
                    else if (cached_index == cached_visual_indices.end()) other_entries.push_back(entry);
                    app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
                    continue;
                }
                uncached_images.push_back(entry);
                continue;
            }
            app_.set_progress_active_stage(ProgressStageId::ImageAnalysis);
            app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis, entry);
            app_.append_progress(to_utf8(app_.tr("[VISION] Using cached suggestion for %1")
                                             .arg(QString::fromStdString(entry.file_name))));
            analyzed_image_entries.push_back(entry);
            cache_image_date(entry);
            const auto suggested = already_renamed ? std::string()
                : enrich_image_suggestion(entry, evidence->suggested_name);
            image_info.emplace(entry_key(entry), ImageAnalysisInfo{
                suggested, std::nullopt, evidence->suggested_name,
                build_image_prompt_path(entry.full_path, evidence->suggested_name, evidence->description),
                !suggested.empty()});
            const auto cached_index = cached_visual_indices.find(entry_key(entry));
            const bool visual_only = cached_index != cached_visual_indices.end() &&
                                     !complete_content_refresh(entry, rename_images_only);
            if (visual_only) {
                auto& cached_entry = app_.already_categorized_files[cached_index->second];
                cached_entry.suggested_name = suggested;
                persist_cached_suggestion(cached_entry, suggested);
            }
            if (rename_images_only) {
                persist_rename_only_progress(entry, suggested);
            } else if (!visual_only) {
                persist_llm_suggestion_progress(entry, suggested);
                image_entries_for_llm.push_back(entry);
            }
            app_.mark_progress_stage_item_completed(ProgressStageId::ImageAnalysis, entry);
        }
        image_entries = std::move(uncached_images);

        if (analyze_images && !image_entries.empty()) {
            if (!image_stage_entries.empty()) {
                app_.set_progress_active_stage(ProgressStageId::ImageAnalysis);
            }
            std::string error;
            auto visual_backend =
                VisualLlmRuntime::resolve_active_backend(app_.settings.get_visual_model_id(),
                                                         app_.settings.get_custom_llms(),
                                                         app_.settings.get_custom_api_endpoints(),
                                                         &error);
            if (!visual_backend) {
                throw std::runtime_error(error);
            }
            if (app_.core_logger && visual_backend->descriptor) {
                app_.core_logger->info("Using visual backend '{}' ({})",
                                       visual_backend->descriptor->display_name,
                                       visual_backend->descriptor->id);
            }

            ImageAnalyzerSettings vision_settings;
            vision_settings.max_filename_words = app_.settings.get_image_filename_words();
            vision_settings.use_gpu = VisualLlmRuntime::should_use_gpu();
            const auto visual_gpu_override = read_env_bool("AI_FILE_SORTER_VISUAL_USE_GPU");
            if (visual_gpu_override.has_value()) {
                vision_settings.use_gpu = *visual_gpu_override;
            }
            if (visual_backend->api_endpoint) {
                vision_settings.use_gpu = false;
                vision_settings.should_cancel = [this] {
                    return app_.stop_analysis.load() || app_.should_abort_analysis();
                };
            }
            vision_settings.batch_progress = [this](int current_batch, int total_batches) {
                if (total_batches <= 0 || current_batch <= 0) {
                    return;
                }
                const double percent =
                    (static_cast<double>(current_batch) / static_cast<double>(total_batches)) * 100.0;
                app_.append_progress(to_utf8(app_.tr("[VISION] Decoding image batch %1/%2 (%3%)")
                                                 .arg(current_batch)
                                                 .arg(total_batches)
                                                 .arg(percent, 0, 'f', 2)));
            };
            vision_settings.log_visual_output = app_.should_log_prompts();

            const bool allow_visual_cpu_fallback =
                vision_settings.use_gpu && !visual_gpu_override.has_value();
            std::optional<bool> visual_cpu_fallback_choice;
            bool visual_cpu_fallback_active = false;

            auto should_retry_on_cpu = [](const std::exception& ex) {
                return VisualLlmRuntime::should_offer_cpu_fallback(ex.what());
            };

            auto update_cached_image_suggestion = [&](const FileEntry& entry,
                                                      const std::string& suggested_name) {
                const auto it = cached_visual_indices.find(entry_key(entry));
                if (it == cached_visual_indices.end()) {
                    return;
                }
                auto& cached_entry = app_.already_categorized_files[it->second];
                if (cached_entry.suggested_name == suggested_name) {
                    return;
                }
                cached_entry.suggested_name = suggested_name;
                persist_cached_suggestion(cached_entry, suggested_name);
            };

            bool visual_runtime_summary_emitted = false;
            auto emit_visual_diagnostics = [&](const FileEntry& entry,
                                               const ImageAnalysisResult& analysis) {
                const auto& diagnostics = analysis.diagnostics;
                if (!diagnostics.available) {
                    return;
                }

                const QString backend_name = visual_backend && visual_backend->descriptor
                                                 ? QString::fromUtf8(visual_backend->descriptor->display_name)
                                                 : app_.tr("Unknown");
                const QString text_mode = format_compute_mode(diagnostics.text_gpu_enabled);
                const QString mmproj_mode = format_compute_mode(diagnostics.mmproj_gpu_enabled);
                if (!visual_runtime_summary_emitted) {
                    app_.append_progress(
                        to_utf8(app_.tr("[VISION] Runtime: backend=%1 | text=%2 | mmproj=%3 | batch_size=%4")
                                    .arg(backend_name, text_mode, mmproj_mode)
                                    .arg(diagnostics.batch_size)));
                    visual_runtime_summary_emitted = true;
                }

                const QString image_name = QString::fromStdString(entry.file_name);
                const QString description_summary = summarize_inference_pass(diagnostics.description_pass);
                const QString filename_summary = summarize_inference_pass(diagnostics.filename_pass);
                app_.append_progress(
                    to_utf8(app_.tr("[VISION] Timing %1: load %2 | describe %3 | filename %4 | total %5")
                                .arg(image_name,
                                     format_timing_value(diagnostics.bitmap_load_ms),
                                     description_summary,
                                     filename_summary,
                                     format_timing_value(diagnostics.total_ms))));

                if (app_.core_logger) {
                    app_.core_logger->info(
                        "Visual timing '{}' backend='{}' text={} mmproj={} batch_size={} "
                        "bitmap_load_ms={:.1f} describe_ms={:.1f} describe_tokenize_ms={:.1f} "
                        "describe_eval_ms={:.1f} describe_gen_ms={:.1f} describe_image_batches={}/{} "
                        "filename_ms={:.1f} filename_tokenize_ms={:.1f} filename_eval_ms={:.1f} "
                        "filename_gen_ms={:.1f} total_ms={:.1f}",
                        entry.file_name,
                        visual_backend && visual_backend->descriptor
                            ? visual_backend->descriptor->id
                            : "unknown",
                        diagnostics.text_gpu_enabled ? "gpu" : "cpu",
                        diagnostics.mmproj_gpu_enabled ? "gpu" : "cpu",
                        diagnostics.batch_size,
                        diagnostics.bitmap_load_ms,
                        diagnostics.description_pass.total_ms,
                        diagnostics.description_pass.tokenize_ms,
                        diagnostics.description_pass.eval_ms,
                        diagnostics.description_pass.generate_ms,
                        diagnostics.description_pass.image_batch_current,
                        diagnostics.description_pass.image_batch_total,
                        diagnostics.filename_pass.total_ms,
                        diagnostics.filename_pass.tokenize_ms,
                        diagnostics.filename_pass.eval_ms,
                        diagnostics.filename_pass.generate_ms,
                        diagnostics.total_ms);
                }
            };

            auto handle_visual_failure = [&](const FileEntry& entry,
                                             const std::string& reason,
                                             bool already_renamed,
                                             bool log_failure,
                                             bool visual_only) {
                if (log_failure) {
                    app_.append_progress(to_utf8(app_.tr("[VISION-ERROR] %1 (%2)")
                                                     .arg(QString::fromStdString(entry.file_name),
                                                          QString::fromStdString(reason))));
                }
                if (visual_only && content_refresh_keys.contains(entry_key(entry))) return;
                if (!rename_images_only && !visual_only) {
                    other_entries.push_back(entry);
                }
                const std::string suggested_name =
                    already_renamed ? std::string() : enrich_image_suggestion(entry, entry.file_name);
                image_info.emplace(entry_key(entry),
                                   ImageAnalysisInfo{
                                       suggested_name,
                                       std::nullopt,
                                       entry.file_name,
                                       entry.full_path,
                                       false});
                if (rename_images_only) {
                    persist_rename_only_progress(entry, suggested_name);
                }
                if (visual_only) {
                    update_cached_image_suggestion(entry, suggested_name);
                }
            };

            auto confirm_visual_filename_fallback = [&](const std::string& reason) {
                if (app_.prompt_continue_without_visual_analysis(reason)) {
                    return;
                }
                throw AnalysisCancelled("Visual analysis continuation without image understanding declined.");
            };

            const std::size_t requested_workers =
                resolve_visual_worker_count(app_.settings, *visual_backend, vision_settings.use_gpu);
            const bool can_parallelize_images =
                requested_workers > 1 && image_entries.size() > 1;
            const std::size_t hw_threads = std::max(1u, std::thread::hardware_concurrency());
            const int32_t per_worker_threads = static_cast<int32_t>(
                std::max<std::size_t>(2, hw_threads / requested_workers));

            auto create_analyzer = [&]() -> std::unique_ptr<ImageAnalyzer> {
                return ImageAnalyzerFactory::create(*visual_backend, vision_settings);
            };

            std::unique_ptr<ImageAnalyzer> analyzer;
            bool skip_visual_analysis = false;
            std::string skip_visual_reason;
            try {
                auto worker0_settings = vision_settings;
                if (can_parallelize_images) {
                    worker0_settings.n_threads = per_worker_threads;
                }
                analyzer = ImageAnalyzerFactory::create(*visual_backend, std::move(worker0_settings));
            } catch (const std::exception& ex) {
                const bool retry_on_cpu = should_retry_on_cpu(ex);
                if (app_.core_logger) {
                    app_.core_logger->warn(
                        "Visual analyzer initialization failed (retryable_on_cpu={}): {}",
                        retry_on_cpu,
                        ex.what());
                }
                if (!(allow_visual_cpu_fallback && retry_on_cpu)) {
                    skip_visual_analysis = true;
                    skip_visual_reason = ex.what();
                    if (app_.core_logger) {
                        app_.core_logger->warn(
                            "Visual analysis disabled after initialization failure.");
                    }
                } else {
                    if (!visual_cpu_fallback_choice.has_value()) {
                        visual_cpu_fallback_choice = app_.prompt_visual_cpu_fallback(ex.what());
                    }
                    if (!visual_cpu_fallback_choice.value()) {
                        throw AnalysisCancelled("Visual CPU fallback declined.");
                    } else {
                        app_.append_progress(
                            to_utf8(app_.tr("[VISION] Switching visual analysis to CPU.")));
                        vision_settings.use_gpu = false;
                        visual_cpu_fallback_active = true;
                        if (app_.core_logger) {
                            app_.core_logger->warn(
                                "Retrying visual analyzer initialization on CPU after GPU failure: {}",
                                ex.what());
                        }
                        try {
                            analyzer = create_analyzer();
                            if (app_.core_logger) {
                                app_.core_logger->info(
                                    "Visual analyzer CPU fallback initialized successfully.");
                            }
                        } catch (const std::exception& init_ex) {
                            skip_visual_analysis = true;
                            skip_visual_reason = init_ex.what();
                            if (app_.core_logger) {
                                app_.core_logger->error(
                                    "Visual analyzer CPU fallback initialization failed: {}",
                                    init_ex.what());
                            }
                        }
                    }
                }
            }

            if (skip_visual_analysis) {
                confirm_visual_filename_fallback(skip_visual_reason);
                if (!skip_visual_reason.empty()) {
                    if (app_.core_logger) {
                        app_.core_logger->warn(
                            "Visual analysis disabled; falling back to filenames: {}",
                            skip_visual_reason);
                    }
                    app_.append_progress(
                        to_utf8(app_.tr("[VISION-ERROR] %1")
                                    .arg(QString::fromStdString(skip_visual_reason))));
                }
                app_.append_progress(to_utf8(
                    app_.tr("[VISION] Visual analysis disabled; falling back to filenames.")));
                for (const auto& entry : image_entries) {
                    if (update_stop()) {
                        break;
                    }
                    const bool already_renamed = renamed_files.contains(entry_key(entry));
                    if (already_renamed && rename_images_only) {
                        continue;
                    }
                    const bool visual_only = cached_visual_indices.contains(entry_key(entry));
                    analyzed_image_entries.push_back(entry);
                    cache_image_date(entry);
                    app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis, entry);
                    handle_visual_failure(entry, std::string(), already_renamed, false, visual_only);
                    app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
                }
            } else {
                std::vector<std::unique_ptr<ImageAnalyzer>> analyzers;
                if (can_parallelize_images && !visual_cpu_fallback_active && analyzer) {
                    analyzer->set_concurrent_mode(true);
                    analyzers.push_back(std::move(analyzer));
                    for (std::size_t w = 1; w < requested_workers; ++w) {
                        if (update_stop()) {
                            break;
                        }
                        try {
                            auto worker_settings = vision_settings;
                            worker_settings.concurrent_mode = true;
                            worker_settings.n_threads = per_worker_threads;
                            worker_settings.batch_progress = nullptr;
                            analyzers.push_back(
                                ImageAnalyzerFactory::create(*visual_backend, std::move(worker_settings)));
                        } catch (const std::exception& ex) {
                            if (app_.core_logger) {
                                app_.core_logger->warn(
                                    "Could not initialize visual worker #{}; continuing with {} worker(s): {}",
                                    w + 1, analyzers.size(), ex.what());
                            }
                            break;
                        }
                    }
                    if (analyzers.size() == 1) {
                        analyzer = std::move(analyzers.front());
                        analyzers.clear();
                        analyzer->set_concurrent_mode(false);
                    } else if (analyzers.size() > 1) {
                        if (app_.core_logger) {
                            app_.core_logger->info(
                                "Running visual analysis with {} parallel worker(s) (requested {}).",
                                analyzers.size(), requested_workers);
                        }
                        app_.append_progress(to_utf8(
                            app_.tr("[VISION] Running with %1 parallel workers.")
                                .arg(static_cast<int>(analyzers.size()))));
                    }
                }

                const bool ran_parallel = analyzers.size() > 1;
                bool fallback_to_sequential = false;
                std::vector<FileEntry> sequential_image_entries;
                if (ran_parallel) {
                    std::vector<FileEntry> active_entries;
                    active_entries.reserve(image_entries.size());
                    for (const auto& entry : image_entries) {
                        const bool already_renamed = renamed_files.contains(entry_key(entry));
                        if (already_renamed && rename_images_only) {
                            continue;
                        }
                        active_entries.push_back(entry);
                    }

                    const std::size_t chunk_size = analyzers.size() * 4;
                    for (std::size_t offset = 0; offset < active_entries.size(); offset += chunk_size) {
                        if (update_stop()) {
                            break;
                        }
                        const std::size_t count = std::min(chunk_size, active_entries.size() - offset);
                        std::vector<FileEntry> chunk(
                            active_entries.begin() + static_cast<std::ptrdiff_t>(offset),
                            active_entries.begin() + static_cast<std::ptrdiff_t>(offset + count));
                        app_.append_progress(to_utf8(
                            app_.tr("[VISION] Analyzing %1 image(s) with %2 parallel workers...")
                                .arg(static_cast<int>(chunk.size()))
                                .arg(static_cast<int>(analyzers.size()))));

                        auto outcomes = BoundedWorkExecutor::run_batch(
                            chunk,
                            analyzers,
                            app_.stop_analysis,
                            [&](std::unique_ptr<ImageAnalyzer>& worker, std::size_t, const FileEntry& entry) {
                                auto result = worker->analyze(Utils::utf8_to_path(entry.full_path));
                                if (result.suggested_name.empty() || result.description.empty()) {
                                    throw std::runtime_error("Incomplete image content analysis.");
                                }
                                return result;
                            });

                        for (std::size_t i = 0; i < chunk.size(); ++i) {
                            if (!outcomes[i].attempted()) {
                                continue;
                            }
                            const auto& entry = chunk[i];
                            const bool already_renamed = renamed_files.contains(entry_key(entry));
                            const bool visual_only = cached_visual_indices.contains(entry_key(entry));
                            const auto evidence_key = ContentAnalysisCache::make_key(
                                Utils::utf8_to_path(entry.full_path),
                                content_analyzer_id(app_.settings, true));
                            if (outcomes[i].error) {
                                try {
                                    std::rethrow_exception(outcomes[i].error);
                                } catch (const ChatCompletionCancelled& ex) {
                                    throw AnalysisCancelled(ex.what());
                                } catch (const std::exception& ex) {
                                    if (!app_.stop_analysis.load() &&
                                        !visual_cpu_fallback_active &&
                                        allow_visual_cpu_fallback &&
                                        should_retry_on_cpu(ex)) {
                                        if (app_.core_logger) {
                                            app_.core_logger->warn(
                                                "Visual analysis failed for '{}' with retryable GPU error "
                                                "in parallel mode; falling back to sequential mode: {}",
                                                entry.file_name, ex.what());
                                        }
                                        analyzer = std::move(analyzers.front());
                                        analyzers.clear();
                                        analyzer->set_concurrent_mode(false);
                                        sequential_image_entries.assign(
                                            active_entries.begin() + static_cast<std::ptrdiff_t>(offset + i),
                                            active_entries.end());
                                        fallback_to_sequential = true;
                                        break;
                                    }
                                    analyzed_image_entries.push_back(entry);
                                    cache_image_date(entry);
                                    app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis, entry);
                                    if (evidence_key &&
                                        dynamic_cast<const ContentAnalysisUnavailable*>(&ex) &&
                                        !app_.stop_analysis.load() && !update_stop()) {
                                        app_.db_manager.content_analysis_cache().store_unavailable(
                                            *evidence_key, ex.what());
                                    }
                                    if (app_.core_logger) {
                                        app_.core_logger->warn("Visual analysis failed for '{}': {}",
                                                               entry.file_name, ex.what());
                                    }
                                    handle_visual_failure(entry, ex.what(), already_renamed, true, visual_only);
                                    app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
                                }
                                continue;
                            }
                            analyzed_image_entries.push_back(entry);
                            cache_image_date(entry);
                            app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis, entry);
                            app_.append_progress(to_utf8(
                                app_.tr("[VISION] Analyzing %1")
                                    .arg(QString::fromStdString(entry.file_name))));
                            const auto& analysis = *outcomes[i].value;
                            emit_visual_diagnostics(entry, analysis);
                            if (evidence_key) {
                                app_.db_manager.content_analysis_cache().store(
                                    *evidence_key, {analysis.suggested_name, analysis.description});
                            }
                            const std::string prompt_name = analysis.suggested_name;
                            const std::string enriched_name = enrich_image_suggestion(entry, prompt_name);
                            const auto prompt_path = build_image_prompt_path(entry.full_path,
                                                                             prompt_name,
                                                                             analysis.description);
                            const std::string suggested_name =
                                already_renamed ? std::string() : enriched_name;
                            const bool refreshed = complete_content_refresh(entry, rename_images_only);
                            if (!rename_images_only) {
                                persist_llm_suggestion_progress(entry, suggested_name);
                            }
                            image_info.emplace(entry_key(entry),
                                               ImageAnalysisInfo{
                                                   suggested_name,
                                                   std::nullopt,
                                                   prompt_name,
                                                   prompt_path,
                                                   !suggested_name.empty()});
                            if (rename_images_only) {
                                persist_rename_only_progress(entry, suggested_name);
                            }
                            if (visual_only && !refreshed) {
                                update_cached_image_suggestion(entry, suggested_name);
                            }
                            if (!rename_images_only && (!visual_only || refreshed)) {
                                image_entries_for_llm.push_back(entry);
                            }
                            app_.mark_progress_stage_item_completed(ProgressStageId::ImageAnalysis, entry);
                        }
                        if (fallback_to_sequential) {
                            break;
                        }
                    }

                    if (!fallback_to_sequential) {
                        if (app_.core_logger) {
                            app_.core_logger->info(
                                "Releasing {} visual analyzer(s) before downstream LLM stages to free resources.",
                                analyzers.size());
                        }
                        analyzers.clear();
                    }
                }

                if (!ran_parallel || fallback_to_sequential) {
                    const auto& loop_entries = fallback_to_sequential
                        ? sequential_image_entries
                        : image_entries;
                    bool stop_visual_analysis = false;
                    for (std::size_t index = 0; index < loop_entries.size(); ++index) {
                        const auto& entry = loop_entries[index];
                        if (update_stop()) {
                            break;
                        }
                        const bool already_renamed = renamed_files.contains(entry_key(entry));
                        if (already_renamed && rename_images_only) {
                            continue;
                        }
                        const bool visual_only = cached_visual_indices.contains(entry_key(entry));
                        const auto evidence_key = ContentAnalysisCache::make_key(
                            Utils::utf8_to_path(entry.full_path),
                            content_analyzer_id(app_.settings, true));
                        analyzed_image_entries.push_back(entry);
                        cache_image_date(entry);
                        app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis, entry);

                        while (true) {
                            try {
                                app_.append_progress(to_utf8(
                                    app_.tr("[VISION] Analyzing %1")
                                        .arg(QString::fromStdString(entry.file_name))));
                                const auto analysis = analyzer->analyze(Utils::utf8_to_path(entry.full_path));
                                if (analysis.suggested_name.empty() || analysis.description.empty()) {
                                    throw std::runtime_error("Incomplete image content analysis.");
                                }
                                emit_visual_diagnostics(entry, analysis);
                                if (evidence_key) {
                                    app_.db_manager.content_analysis_cache().store(
                                        *evidence_key, {analysis.suggested_name, analysis.description});
                                }
                                const std::string prompt_name = analysis.suggested_name;
                                const std::string enriched_name = enrich_image_suggestion(entry, prompt_name);
                                const auto prompt_path = build_image_prompt_path(entry.full_path,
                                                                                 prompt_name,
                                                                                 analysis.description);

                                const std::string suggested_name =
                                    already_renamed ? std::string() : enriched_name;
                                const bool refreshed = complete_content_refresh(entry, rename_images_only);
                                if (!rename_images_only) {
                                    persist_llm_suggestion_progress(entry, suggested_name);
                                }
                                image_info.emplace(entry_key(entry),
                                                   ImageAnalysisInfo{
                                                       suggested_name,
                                                       std::nullopt,
                                                       prompt_name,
                                                       prompt_path,
                                                       !suggested_name.empty()});
                                if (rename_images_only) {
                                    persist_rename_only_progress(entry, suggested_name);
                                }
                                if (visual_only && !refreshed) {
                                    update_cached_image_suggestion(entry, suggested_name);
                                }

                                if (!rename_images_only && (!visual_only || refreshed)) {
                                    image_entries_for_llm.push_back(entry);
                                }
                                app_.mark_progress_stage_item_completed(ProgressStageId::ImageAnalysis, entry);
                                break;
                            } catch (const std::exception& ex) {
                                if (dynamic_cast<const ChatCompletionCancelled*>(&ex)) {
                                    throw AnalysisCancelled(ex.what());
                                }
                                if (evidence_key && dynamic_cast<const ContentAnalysisUnavailable*>(&ex) &&
                                    !app_.stop_analysis.load() && !update_stop()) {
                                    app_.db_manager.content_analysis_cache().store_unavailable(*evidence_key, ex.what());
                                }
                                const bool retry_on_cpu = should_retry_on_cpu(ex);
                                if (!visual_cpu_fallback_active &&
                                    allow_visual_cpu_fallback &&
                                    retry_on_cpu) {
                                    if (app_.core_logger) {
                                        app_.core_logger->warn(
                                            "Visual analysis failed for '{}' with retryable GPU error: {}",
                                            entry.file_name,
                                            ex.what());
                                    }
                                    if (!visual_cpu_fallback_choice.has_value()) {
                                        visual_cpu_fallback_choice = app_.prompt_visual_cpu_fallback(ex.what());
                                    }
                                    if (visual_cpu_fallback_choice.value()) {
                                        app_.append_progress(to_utf8(
                                            app_.tr("[VISION] GPU memory issue detected. Switching to CPU.")));
                                        vision_settings.use_gpu = false;
                                        visual_cpu_fallback_active = true;
                                        if (app_.core_logger) {
                                            app_.core_logger->warn(
                                                "Retrying visual analysis on CPU for '{}'.",
                                                entry.file_name);
                                        }
                                        try {
                                            analyzer = create_analyzer();
                                            if (app_.core_logger) {
                                                app_.core_logger->info(
                                                    "Visual analyzer CPU fallback initialized successfully; retrying '{}'.",
                                                    entry.file_name);
                                            }
                                        } catch (const std::exception& init_ex) {
                                            if (app_.core_logger) {
                                                app_.core_logger->error(
                                                    "Visual analyzer CPU fallback initialization failed for '{}': {}",
                                                    entry.file_name,
                                                    init_ex.what());
                                            }
                                            handle_visual_failure(entry,
                                                                  init_ex.what(),
                                                                  already_renamed,
                                                                  true,
                                                                  visual_only);
                                            app_.mark_progress_stage_item_skipped(
                                                ProgressStageId::ImageAnalysis,
                                                entry);
                                            confirm_visual_filename_fallback(init_ex.what());
                                            app_.append_progress(to_utf8(app_.tr(
                                                "[VISION] Visual analysis disabled for remaining images.")));
                                            stop_visual_analysis = true;
                                        }
                                        if (!stop_visual_analysis) {
                                            continue;
                                        }
                                    } else {
                                        throw AnalysisCancelled("Visual CPU fallback declined.");
                                    }
                                } else {
                                    if (app_.core_logger) {
                                        app_.core_logger->warn("Visual analysis failed for '{}': {}",
                                                               entry.file_name,
                                                               ex.what());
                                    }
                                    handle_visual_failure(entry, ex.what(), already_renamed, true, visual_only);
                                }
                                app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis, entry);
                                break;
                            }
                        }

                        if (stop_visual_analysis) {
                            for (std::size_t remaining = index + 1; remaining < loop_entries.size(); ++remaining) {
                                if (update_stop()) {
                                    break;
                                }
                                const auto& pending = loop_entries[remaining];
                                const bool pending_renamed = renamed_files.contains(entry_key(pending));
                                if (pending_renamed && rename_images_only) {
                                    continue;
                                }
                                const bool pending_visual_only =
                                    cached_visual_indices.contains(entry_key(pending));
                                analyzed_image_entries.push_back(pending);
                                cache_image_date(pending);
                                app_.mark_progress_stage_item_in_progress(ProgressStageId::ImageAnalysis,
                                                                          pending);
                                handle_visual_failure(pending,
                                                      std::string(),
                                                      pending_renamed,
                                                      false,
                                                      pending_visual_only);
                                app_.mark_progress_stage_item_skipped(ProgressStageId::ImageAnalysis,
                                                                      pending);
                            }
                            break;
                        }
                    }
                    if (analyzer) {
                        if (app_.core_logger) {
                            app_.core_logger->info(
                                "Releasing visual analyzer before downstream LLM stages to free resources.");
                        }
                        analyzer.reset();
                    }
                }
            }
        }

        if (analyze_documents && !document_entries.empty()) {
            if (!document_stage_entries.empty()) {
                app_.set_progress_active_stage(ProgressStageId::DocumentAnalysis);
            }
            auto update_cached_document_suggestion = [&](const FileEntry& entry,
                                                         const std::string& suggested_name) {
                const auto it = cached_document_indices.find(entry_key(entry));
                if (it == cached_document_indices.end()) {
                    return;
                }
                auto& cached_entry = app_.already_categorized_files[it->second];
                if (cached_entry.suggested_name == suggested_name) {
                    return;
                }
                cached_entry.suggested_name = suggested_name;
                persist_cached_suggestion(cached_entry, suggested_name);
            };

            auto handle_document_failure = [&](const FileEntry& entry,
                                               const std::string& reason,
                                               bool already_renamed,
                                               bool log_failure,
                                               bool document_only) {
                if (log_failure) {
                    app_.append_progress(to_utf8(app_.tr("[DOC-ERROR] %1 (%2)")
                                                     .arg(QString::fromStdString(entry.file_name),
                                                          QString::fromStdString(reason))));
                    if (app_.core_logger) {
                        const char* fallback_action = "falling back to filename-based categorization";
                        if (rename_documents_only) {
                            fallback_action = "keeping the original filename in rename-only mode";
                        } else if (document_only) {
                            fallback_action = "restoring the original filename as the cached suggestion";
                        }
                        app_.core_logger->warn("Document analysis failed for '{}': {}; {}.",
                                               entry.file_name,
                                               reason,
                                               fallback_action);
                    }
                }
                if (document_only && content_refresh_keys.contains(entry_key(entry))) return;
                if (!rename_documents_only && !document_only) {
                    other_entries.push_back(entry);
                }
                const std::string suggested_name = already_renamed ? std::string() : entry.file_name;
                const std::string prompt_name = entry.file_name;
                document_info.emplace(
                    entry_key(entry),
                    DocumentAnalysisInfo{
                        suggested_name,
                        std::nullopt,
                        prompt_name,
                        build_document_prompt_path(entry.full_path, prompt_name, {}),
                        false});
                if (rename_documents_only) {
                    persist_rename_only_progress(entry, suggested_name);
                }
                if (document_only) {
                    update_cached_document_suggestion(entry, suggested_name);
                }
            };

            DocumentTextAnalyzer::Settings doc_settings;
            doc_settings.max_filename_words = app_.settings.get_document_filename_words();
            doc_settings.max_tokens = kDefaultDocumentOutputTokens;
            doc_settings.should_stop = [&] { return app_.stop_analysis.load() || update_stop(); };
            DocumentTextAnalyzer doc_analyzer(doc_settings);
            const auto document_analyzer_id = content_analyzer_id(app_.settings, false);

            std::unique_ptr<ILLMClient> llm;

            for (const auto& entry : document_entries) {
                if (update_stop()) {
                    break;
                }
                const bool already_renamed = renamed_files.contains(entry_key(entry));
                if (already_renamed && rename_documents_only) {
                    continue;
                }
                const bool document_only = cached_document_indices.contains(entry_key(entry));
                const auto evidence_key = ContentAnalysisCache::make_key(
                    Utils::utf8_to_path(entry.full_path), document_analyzer_id);
                const auto cached_analysis = evidence_key
                    ? app_.db_manager.content_analysis_cache().find(*evidence_key)
                    : std::nullopt;
                if (add_document_date && !document_dates.contains(entry_key(entry))) {
                    const auto date =
                        DocumentTextAnalyzer::extract_creation_date(Utils::utf8_to_path(entry.full_path));
                    if (date) {
                        document_dates.emplace(entry_key(entry), *date);
                    }
                }
                analyzed_document_entries.push_back(entry);
                app_.mark_progress_stage_item_in_progress(ProgressStageId::DocumentAnalysis, entry);

                try {
                    if (evidence_key && app_.db_manager.content_analysis_cache().find_unavailable(*evidence_key)) {
                        handle_document_failure(entry, {}, already_renamed, false, document_only);
                        app_.mark_progress_stage_item_skipped(ProgressStageId::DocumentAnalysis, entry);
                        continue;
                    }
                    if (cached_analysis) {
                        const bool refreshed = complete_content_refresh(entry, rename_documents_only);
                        app_.append_progress(to_utf8(app_.tr("[DOC] Using cached suggestion for %1")
                                                         .arg(QString::fromStdString(entry.file_name))));
                        const std::string suggested_name =
                            already_renamed ? std::string() : cached_analysis->suggested_name;
                        const std::string prompt_name =
                            resolve_document_prompt_name(entry.file_name, cached_analysis->suggested_name);
                        document_info.emplace(entry_key(entry),
                                              DocumentAnalysisInfo{
                                                  suggested_name,
                                                  std::nullopt,
                                                  prompt_name,
                                                  build_document_prompt_path(entry.full_path, prompt_name,
                                                                             cached_analysis->description),
                                                  !suggested_name.empty()});
                        if (rename_documents_only) {
                            persist_rename_only_progress(entry, suggested_name);
                        }
                        if (!rename_documents_only && (!document_only || refreshed)) {
                            document_entries_for_llm.push_back(entry);
                        }
                        app_.mark_progress_stage_item_completed(ProgressStageId::DocumentAnalysis,
                                                                entry);
                        continue;
                    }

                    app_.append_progress(to_utf8(
                        app_.tr("[DOC] Analyzing %1").arg(QString::fromStdString(entry.file_name))));
                    if (!llm) {
                        llm = app_.make_llm_client();
                        if (!llm) {
                            throw std::runtime_error("Failed to create LLM client.");
                        }
                        llm->set_prompt_logging_enabled(app_.should_log_prompts());
                    }
                    const auto analysis = doc_analyzer.analyze(Utils::utf8_to_path(entry.full_path), *llm);
                    if (evidence_key) {
                        app_.db_manager.content_analysis_cache().store(
                            *evidence_key, {analysis.suggested_name, analysis.summary});
                    }
                    const bool refreshed = complete_content_refresh(entry, rename_documents_only);
                    const std::string suggested_name =
                        already_renamed ? std::string() : analysis.suggested_name;
                    const std::string prompt_name =
                        resolve_document_prompt_name(entry.file_name, analysis.suggested_name);
                    const std::string prompt_path =
                        build_document_prompt_path(entry.full_path, prompt_name, analysis.summary);
                    if (!rename_documents_only) {
                        persist_llm_suggestion_progress(entry, suggested_name);
                    }
                    document_info.emplace(
                        entry_key(entry),
                        DocumentAnalysisInfo{
                            suggested_name,
                            std::nullopt,
                            prompt_name,
                            prompt_path,
                            !suggested_name.empty()});
                    if (rename_documents_only) {
                        persist_rename_only_progress(entry, suggested_name);
                    }
                    if (document_only && !refreshed) {
                        update_cached_document_suggestion(entry, suggested_name);
                    }
                    if (!rename_documents_only && (!document_only || refreshed)) {
                        document_entries_for_llm.push_back(entry);
                    }
                    app_.mark_progress_stage_item_completed(ProgressStageId::DocumentAnalysis, entry);
                } catch (const std::exception& ex) {
                    if (evidence_key && dynamic_cast<const ContentAnalysisUnavailable*>(&ex) &&
                        !app_.stop_analysis.load() && !update_stop()) {
                        app_.db_manager.content_analysis_cache().store_unavailable(*evidence_key, ex.what());
                    }
                    handle_document_failure(entry, ex.what(), already_renamed, true, document_only);
                    app_.mark_progress_stage_item_skipped(ProgressStageId::DocumentAnalysis, entry);
                }
            }
        }

        update_stop();

        app_.already_categorized_files.erase(std::remove_if(app_.already_categorized_files.begin(),
            app_.already_categorized_files.end(), [&](const auto& entry) {
                return completed_content_refresh.contains(file_key(entry));
            }), app_.already_categorized_files.end());

        std::vector<FileEntry> categorization_stage_entries;
        std::unordered_set<std::string> categorization_stage_seen;
        categorization_stage_entries.reserve(other_entries.size() +
                                             image_entries_for_llm.size() +
                                             document_entries_for_llm.size());
        auto append_categorization_stage_entry = [&](const FileEntry& entry) {
            const std::string key = entry_key(entry);
            if (categorization_stage_seen.contains(key)) {
                return;
            }
            categorization_stage_seen.insert(key);
            categorization_stage_entries.push_back(entry);
        };

        if (!stop_requested) {
            for (const auto& entry : other_entries) {
                append_categorization_stage_entry(entry);
            }
        }
        for (const auto& entry : image_entries_for_llm) {
            append_categorization_stage_entry(entry);
        }
        for (const auto& entry : document_entries_for_llm) {
            append_categorization_stage_entry(entry);
        }

        app_.set_progress_stage_items(ProgressStageId::Categorization, categorization_stage_entries);
        if (!categorization_stage_entries.empty()) {
            app_.set_progress_active_stage(ProgressStageId::Categorization);
        }

        auto resolve_image_display_name = [&](const FileEntry& entry,
                                              ImageAnalysisInfo& info) -> std::string {
            if (!info.localized_suggested_name.has_value()) {
                info.localized_suggested_name =
                    resolve_localized_suggested_name(entry_key(entry),
                                                     entry.file_name,
                                                     info.suggested_name,
                                                     info.suggestion_is_localizable);
            }
            return *info.localized_suggested_name;
        };

        auto resolve_document_display_name = [&](const FileEntry& entry,
                                                 DocumentAnalysisInfo& info) -> std::string {
            if (!info.localized_suggested_name.has_value()) {
                info.localized_suggested_name =
                    resolve_localized_suggested_name(entry_key(entry),
                                                     entry.file_name,
                                                     info.suggested_name,
                                                     info.suggestion_is_localizable);
            }
            return *info.localized_suggested_name;
        };

        auto suggested_name_provider = [offer_image_renames,
                                        offer_document_renames,
                                        &resolve_image_display_name,
                                        &resolve_document_display_name,
                                        &resolve_localized_suggested_name,
                                        add_audio_video_metadata_to_filename,
                                        &image_info,
                                        &document_info,
                                        &media_metadata_service,
                                        &media_rename_suggestions,
                                        &entry_key](const FileEntry& entry) -> std::string {
            const std::string key = entry_key(entry);
            if (offer_image_renames) {
                if (auto it = image_info.find(key); it != image_info.end()) {
                    return resolve_image_display_name(entry, it->second);
                }
            }
            if (offer_document_renames) {
                if (auto it = document_info.find(key); it != document_info.end()) {
                    return resolve_document_display_name(entry, it->second);
                }
            }
            if (add_audio_video_metadata_to_filename &&
                media_metadata_service &&
                entry.type == FileType::File) {
                const auto cache_it = media_rename_suggestions.find(key);
                if (cache_it != media_rename_suggestions.end()) {
                    return cache_it->second;
                }
                std::string suggestion;
                if (MediaRenameMetadataService::is_supported_media(Utils::utf8_to_path(entry.full_path))) {
                    if (const auto suggested =
                            media_metadata_service->suggest_name(Utils::utf8_to_path(entry.full_path))) {
                        suggestion = resolve_localized_suggested_name(key,
                                                                      entry.file_name,
                                                                      *suggested,
                                                                      true);
                    }
                }
                media_rename_suggestions.emplace(key, suggestion);
                return suggestion;
            }
            return std::string();
        };

        auto apply_image_dates =
            [add_image_date_to_category, &image_dates, &file_key, &image_metadata_service](
                std::vector<CategorizedFile>& results) {
                if (!add_image_date_to_category) {
                    return;
                }
                for (auto& entry : results) {
                    if (entry.type != FileType::File) {
                        continue;
                    }
                    const auto full_path = Utils::utf8_to_path(entry.file_path) /
                                           Utils::utf8_to_path(entry.file_name);
                    if (!LlavaImageAnalyzer::is_supported_image(full_path)) {
                        continue;
                    }
                    const std::string key = file_key(entry);
                    auto it = image_dates.find(key);
                    if (it == image_dates.end() && image_metadata_service) {
                        if (const auto date = image_metadata_service->extract_capture_date(full_path)) {
                            it = image_dates.emplace(key, *date).first;
                        }
                    }
                    if (it == image_dates.end() || it->second.empty()) {
                        continue;
                    }
                    if (entry.category.empty()) {
                        continue;
                    }
                    std::string base_category =
                        CategoryDateSuffix::strip_date_suffix(entry.category, it->second);
                    if (auto stripped = CategoryDateSuffix::strip_generated_suffix(
                            base_category, CategoryDateSuffix::Kind::Image)) {
                        base_category = *stripped;
                    }
                    std::string canonical_category =
                        entry.canonical_category.empty() ? base_category : entry.canonical_category;
                    canonical_category =
                        CategoryDateSuffix::strip_date_suffix(canonical_category, it->second);
                    if (auto stripped = CategoryDateSuffix::strip_generated_suffix(
                            canonical_category, CategoryDateSuffix::Kind::Image)) {
                        canonical_category = *stripped;
                    }

                    entry.category = CategoryDateSuffix::append_date_suffix(base_category, it->second);
                    entry.canonical_category = canonical_category.empty() ? base_category : canonical_category;
                }
            };

        auto apply_document_dates =
            [add_document_date, &document_dates, &file_key](
                std::vector<CategorizedFile>& results) {
                if (!add_document_date) {
                    return;
                }
                for (auto& entry : results) {
                    if (entry.type != FileType::File) {
                        continue;
                    }
                    const auto full_path = Utils::utf8_to_path(entry.file_path) /
                                           Utils::utf8_to_path(entry.file_name);
                    if (!DocumentTextAnalyzer::is_supported_document(full_path)) {
                        continue;
                    }
                    const std::string key = file_key(entry);
                    auto it = document_dates.find(key);
                    if (it == document_dates.end()) {
                        if (const auto date = DocumentTextAnalyzer::extract_creation_date(full_path)) {
                            it = document_dates.emplace(key, *date).first;
                        }
                    }
                    if (it == document_dates.end() || it->second.empty()) {
                        continue;
                    }
                    if (entry.category.empty()) {
                        continue;
                    }
                    std::string base_category =
                        CategoryDateSuffix::strip_date_suffix(entry.category, it->second);
                    if (auto stripped = CategoryDateSuffix::strip_generated_suffix(
                            base_category, CategoryDateSuffix::Kind::Document)) {
                        base_category = *stripped;
                    }
                    std::string canonical_category =
                        entry.canonical_category.empty() ? base_category : entry.canonical_category;
                    canonical_category =
                        CategoryDateSuffix::strip_date_suffix(canonical_category, it->second);
                    if (auto stripped = CategoryDateSuffix::strip_generated_suffix(
                            canonical_category, CategoryDateSuffix::Kind::Document)) {
                        canonical_category = *stripped;
                    }

                    entry.category = CategoryDateSuffix::append_date_suffix(base_category, it->second);
                    entry.canonical_category = canonical_category.empty() ? base_category : canonical_category;
                }
            };
        apply_image_dates(app_.already_categorized_files);
        apply_document_dates(app_.already_categorized_files);
        app_.new_files_with_categories.clear();

        auto publish_review_preview_entry = [&](const CategorizedFile& entry) {
            std::vector<CategorizedFile> preview_entries;
            preview_entries.push_back(entry);
            apply_image_dates(preview_entries);
            apply_document_dates(preview_entries);
            app_.new_files_with_categories.push_back(std::move(preview_entries.front()));
            app_.notify_review_preview_changed();
        };
        app_.notify_review_preview_changed();

        FolderTreeRoutingPlan routing_plan;
        std::vector<CategorizedFile> other_results;
        if (!stop_requested && !other_entries.empty()) {
            other_results = app_.categorization_service.categorize_entries(
                other_entries,
                app_.using_local_llm,
                app_.stop_analysis,
                [this](const std::string& message) { app_.append_progress(message); },
                [this](const FileEntry& entry) {
                    app_.mark_progress_stage_item_in_progress(ProgressStageId::Categorization, entry);
                    const QString type_label =
                        entry.type == FileType::Directory ? app_.tr("Directory") : app_.tr("File");
                    app_.append_progress(to_utf8(app_.tr("[SORT] %1 (%2)")
                                                     .arg(QString::fromStdString(entry.file_name), type_label)));
                },
                [this](const FileEntry& entry) {
                    app_.mark_progress_stage_item_completed(ProgressStageId::Categorization, entry);
                },
                [this](const CategorizedFile& entry, const std::string& reason) {
                    app_.notify_recategorization_reset(entry, reason);
                },
                [this]() { return app_.make_llm_client(); },
                {},
                suggested_name_provider,
                [&publish_review_preview_entry](const CategorizedFile& entry) {
                    publish_review_preview_entry(entry);
                }, &routing_plan);
        }
        apply_image_dates(other_results);
        apply_document_dates(other_results);
        update_stop();

        std::vector<CategorizedFile> image_results;
        if (analyze_images && !analyzed_image_entries.empty()) {
            if (rename_images_only) {
                image_results.reserve(analyzed_image_entries.size());
                for (const auto& entry : analyzed_image_entries) {
                    const auto entry_path = Utils::utf8_to_path(entry.full_path);
                    CategorizedFile result{Utils::path_to_utf8(entry_path.parent_path()),
                                           entry.file_name,
                                           entry.type,
                                           "",
                                           "",
                                           0};
                    result.rename_only = true;
                    if (offer_image_renames || rename_images_only) {
                        auto info_it = image_info.find(entry_key(entry));
                        if (info_it != image_info.end()) {
                            result.suggested_name = resolve_image_display_name(entry, info_it->second);
                        }
                    }
                    publish_review_preview_entry(result);
                    image_results.push_back(std::move(result));
                }
            } else if (!image_entries_for_llm.empty()) {
                const bool stop_before_image_categorization = stop_requested;
                const bool bypass_stop = stop_before_image_categorization && other_results.empty();
                std::atomic<bool> image_stop{false};
                std::atomic<bool>& stop_flag = bypass_stop ? image_stop : app_.stop_analysis;

                auto override_provider = [&image_info, &entry_key](const FileEntry& entry)
                    -> std::optional<CategorizationService::PromptOverride> {
                    const auto it = image_info.find(entry_key(entry));
                    if (it == image_info.end()) {
                        return std::nullopt;
                    }
                    return CategorizationService::PromptOverride{it->second.prompt_name,
                                                                 it->second.prompt_path};
                };

                image_results = app_.categorization_service.categorize_entries(
                    image_entries_for_llm,
                    app_.using_local_llm,
                    stop_flag,
                    [this](const std::string& message) { app_.append_progress(message); },
                    [this](const FileEntry& entry) {
                        app_.mark_progress_stage_item_in_progress(ProgressStageId::Categorization, entry);
                        const QString type_label =
                            entry.type == FileType::Directory ? app_.tr("Directory") : app_.tr("File");
                        app_.append_progress(
                            to_utf8(app_.tr("[SORT] %1 (%2)")
                                        .arg(QString::fromStdString(entry.file_name), type_label)));
                    },
                    [this](const FileEntry& entry) {
                        app_.mark_progress_stage_item_completed(ProgressStageId::Categorization, entry);
                    },
                    [this](const CategorizedFile& entry, const std::string& reason) {
                        app_.notify_recategorization_reset(entry, reason);
                    },
                    [this]() { return app_.make_llm_client(); },
                    override_provider,
                    suggested_name_provider,
                    [&publish_review_preview_entry](const CategorizedFile& entry) {
                        publish_review_preview_entry(entry);
                    }, &routing_plan);

                update_stop();
            }
        }
        apply_image_dates(image_results);

        std::vector<CategorizedFile> document_results;
        if (analyze_documents && !analyzed_document_entries.empty()) {
            if (rename_documents_only) {
                document_results.reserve(analyzed_document_entries.size());
                for (const auto& entry : analyzed_document_entries) {
                    const auto entry_path = Utils::utf8_to_path(entry.full_path);
                    CategorizedFile result{Utils::path_to_utf8(entry_path.parent_path()),
                                           entry.file_name,
                                           entry.type,
                                           "",
                                           "",
                                           0};
                    result.rename_only = true;
                    if (offer_document_renames || rename_documents_only) {
                        auto info_it = document_info.find(entry_key(entry));
                        if (info_it != document_info.end()) {
                            result.suggested_name = resolve_document_display_name(entry, info_it->second);
                        }
                    }
                    publish_review_preview_entry(result);
                    document_results.push_back(std::move(result));
                }
            } else if (!document_entries_for_llm.empty()) {
                const bool stop_before_doc_categorization = stop_requested;
                const bool bypass_stop =
                    stop_before_doc_categorization && other_results.empty() && image_results.empty();
                std::atomic<bool> doc_stop{false};
                std::atomic<bool>& stop_flag = bypass_stop ? doc_stop : app_.stop_analysis;

                auto override_provider = [&document_info, &entry_key](const FileEntry& entry)
                    -> std::optional<CategorizationService::PromptOverride> {
                    const auto it = document_info.find(entry_key(entry));
                    if (it == document_info.end()) {
                        return std::nullopt;
                    }
                    return CategorizationService::PromptOverride{it->second.prompt_name,
                                                                 it->second.prompt_path};
                };

                document_results = app_.categorization_service.categorize_entries(
                    document_entries_for_llm,
                    app_.using_local_llm,
                    stop_flag,
                    [this](const std::string& message) { app_.append_progress(message); },
                    [this](const FileEntry& entry) {
                        app_.mark_progress_stage_item_in_progress(ProgressStageId::Categorization, entry);
                        const QString type_label =
                            entry.type == FileType::Directory ? app_.tr("Directory") : app_.tr("File");
                        app_.append_progress(
                            to_utf8(app_.tr("[SORT] %1 (%2)")
                                        .arg(QString::fromStdString(entry.file_name), type_label)));
                    },
                    [this](const FileEntry& entry) {
                        app_.mark_progress_stage_item_completed(ProgressStageId::Categorization, entry);
                    },
                    [this](const CategorizedFile& entry, const std::string& reason) {
                        app_.notify_recategorization_reset(entry, reason);
                    },
                    [this]() { return app_.make_llm_client(); },
                    override_provider,
                    suggested_name_provider,
                    [&publish_review_preview_entry](const CategorizedFile& entry) {
                        publish_review_preview_entry(entry);
                    }, &routing_plan);
            }
        }

        apply_document_dates(document_results);

        update_stop();

        app_.new_files_with_categories.clear();
        app_.new_files_with_categories.reserve(other_results.size() + image_results.size() +
                                              document_results.size());
        app_.new_files_with_categories.insert(app_.new_files_with_categories.end(),
                                              other_results.begin(),
                                              other_results.end());
        app_.new_files_with_categories.insert(app_.new_files_with_categories.end(),
                                              image_results.begin(),
                                              image_results.end());
        app_.new_files_with_categories.insert(app_.new_files_with_categories.end(),
                                              document_results.begin(),
                                              document_results.end());

        app_.core_logger->info("Categorization produced {} new record(s).",
                               app_.new_files_with_categories.size());

        app_.already_categorized_files.insert(app_.already_categorized_files.end(),
                                              app_.new_files_with_categories.begin(),
                                              app_.new_files_with_categories.end());

        persist_analysis_results(app_.new_files_with_categories);

        if (add_audio_video_metadata_to_filename) {
            populate_cached_media_suggestions(app_.already_categorized_files,
                                              app_.filter_file_entries,
                                              suggested_name_provider,
                                              persist_cached_suggestion);
        }

        auto localize_review_suggestions =
            [&, this](std::vector<CategorizedFile>& entries, bool persist_updates) {
                for (auto& entry : entries) {
                    if (entry.suggested_name.empty() || entry.type != FileType::File) {
                        continue;
                    }

                    const auto full_path = Utils::utf8_to_path(entry.file_path) /
                                           Utils::utf8_to_path(entry.file_name);
                    const bool supported_for_localization =
                        LlavaImageAnalyzer::is_supported_image(full_path) ||
                        DocumentTextAnalyzer::is_supported_document(full_path) ||
                        MediaRenameMetadataService::is_supported_media(full_path);
                    if (!supported_for_localization) {
                        continue;
                    }

                    const std::string key = file_key(entry);
                    const std::string localized =
                        resolve_localized_suggested_name(key,
                                                         entry.file_name,
                                                         entry.suggested_name,
                                                         true);
                    if (localized == entry.suggested_name) {
                        continue;
                    }

                    entry.suggested_name = localized;
                    if (persist_updates) {
                        persist_cached_suggestion(entry, localized);
                    }
                }
            };

        localize_review_suggestions(app_.already_categorized_files, true);
        localize_review_suggestions(pending_renames, false);
        app_.notify_review_preview_changed();

        std::vector<CategorizedFile> review_entries = app_.already_categorized_files;
        if ((rename_images_only || rename_documents_only) && !pending_renames.empty()) {
            review_entries.insert(review_entries.end(), pending_renames.begin(), pending_renames.end());
        }

        auto actual_files = app_.results_coordinator.list_directory(app_.get_folder_path(), scan_options);
        if (app_.filter_file_entries) {
            app_.filter_file_entries(actual_files);
        }
        app_.new_files_to_sort = app_.results_coordinator.compute_files_to_sort(
            app_.get_folder_path(),
            scan_options,
            actual_files,
            review_entries,
            app_.settings.get_include_subdirectories());
        app_.core_logger->debug("{} file(s) queued for sorting after analysis.",
                                app_.new_files_to_sort.size());

        if (stop_requested && app_.new_files_to_sort.empty()) {
            return {AnalysisRunStatus::Cancelled, {}};
        }
        return {AnalysisRunStatus::Completed, {}};
    } catch (const AnalysisCancelled& ex) {
        if (app_.core_logger) {
            app_.core_logger->info("Analysis cancelled: {}", ex.what());
        }
        return {AnalysisRunStatus::Cancelled, {}};
    } catch (const std::exception& ex) {
        app_.core_logger->error("Exception during analysis: {}", ex.what());
        const bool cancelled =
            app_.stop_analysis.load() ||
            (app_.text_cpu_fallback_choice_.has_value() && !app_.text_cpu_fallback_choice_.value());
        if (cancelled) {
            return {AnalysisRunStatus::Cancelled, {}};
        }
        return {AnalysisRunStatus::Failed, std::string("Analysis error: ") + ex.what()};
    }
}
