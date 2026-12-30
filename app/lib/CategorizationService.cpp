#include "TextEncoding.hpp"
#include "CategorizationService.hpp"

#include "ArtifactCategoryPolicy.hpp"
#include "BoundedWorkExecutor.hpp"
#include "CategorizationResponseParser.hpp"
#include "FileCategoryPolicy.hpp"
#include "FolderStructurePattern.hpp"
#include "FolderTreeCatalog.hpp"
#include "FolderTreeRoutingExplanation.hpp"
#include "FolderTreeRoutingPlan.hpp"
#include "Settings.hpp"
#include "CategoryLanguage.hpp"
#include "DatabaseManager.hpp"
#include "ILLMClient.hpp"
#include "LLMErrors.hpp"
#include "LLMRequestRunner.hpp"
#include "LocalLLMPromptBuilder.hpp"
#include "FolderTreeLLMRouter.hpp"
#include "TestHooks.hpp"
#include "UserLearningStore.hpp"
#include "Utils.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <limits>
#include <memory>
#include <sstream>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#include <QString>
#include <QCryptographicHash>

namespace {
constexpr const char* kLocalTimeoutEnv = "AI_FILE_SORTER_LOCAL_LLM_TIMEOUT";
constexpr const char* kRemoteTimeoutEnv = "AI_FILE_SORTER_REMOTE_LLM_TIMEOUT";
constexpr const char* kCustomTimeoutEnv = "AI_FILE_SORTER_CUSTOM_LLM_TIMEOUT";
constexpr const char* kRemoteRequestsPerMinuteEnv = "AI_FILE_SORTER_REMOTE_REQUESTS_PER_MINUTE";
constexpr size_t kMaxConsistencyHints = 5;
constexpr size_t kLargeWhitelistPromptThreshold = 30;
constexpr size_t kMaxLargeWhitelistPromptCandidates = 8;
constexpr std::string_view kImageDescriptionMarker = "\nImage description: ";
constexpr std::string_view kDocumentSummaryMarker = "\nDocument summary: ";
constexpr std::string_view kConsistentSortingStyleMarker = "Sorting style: More consistent";
constexpr std::string_view kRefinedSortingStyleMarker = "Sorting style: More refined";
constexpr int kMinimumLearnedPreferenceScore = 12;
constexpr int kCategoryTranslationCompletionTokens = 128;
constexpr std::string_view kWhitelistInstructions =
    "Copy the allowed labels exactly, including their language. "
    "These rules take precedence over style preferences, learned examples and recent assignments. "
    "Unrestricted labels may be descriptive. If no permitted pair fits, reply NO_MATCH.\n";
std::string to_lower_copy_str(std::string value);

#ifdef AI_FILE_SORTER_TEST_BUILD
TestHooks::CategorizationSleepProbe& categorization_sleep_probe()
{
    static TestHooks::CategorizationSleepProbe probe;
    return probe;
}
#endif

void sleep_for_categorization(std::chrono::milliseconds duration)
{
#ifdef AI_FILE_SORTER_TEST_BUILD
    if (auto& probe = categorization_sleep_probe()) {
        probe(duration);
        return;
    }
#endif

    std::this_thread::sleep_for(duration);
}
std::string trim_copy(std::string value) {
    auto not_space = [](unsigned char ch) { return !TextEncoding::ascii_space(ch); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), not_space).base(), value.end());
    return value;
}

std::string first_line_copy(std::string value) {
    const auto newline = value.find('\n');
    if (newline != std::string::npos) {
        value.resize(newline);
    }
    return trim_copy(std::move(value));
}

bool is_whitelist_learning_source(const std::string& source) {
    constexpr std::string_view kWhitelistSourcePrefix = "whitelist:";
    return source.size() >= kWhitelistSourcePrefix.size() &&
           source.compare(0, kWhitelistSourcePrefix.size(), kWhitelistSourcePrefix) == 0;
}

bool contains_any_substring(const std::string& haystack,
                            std::initializer_list<std::string_view> needles) {
    for (const std::string_view needle : needles) {
        if (!needle.empty() && haystack.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> tokenize_prompt_text(const std::string& text)
{
    std::vector<std::string> tokens;
    std::string current;
    for (unsigned char ch : text) {
        if (TextEncoding::ascii_alnum(ch) || ch >= 128) {
            current.push_back(ch < 128 ? static_cast<char>(TextEncoding::ascii_lower(ch)) : static_cast<char>(ch));
            continue;
        }
        if (!current.empty()) {
            tokens.push_back(std::move(current));
            current.clear();
        }
    }
    if (!current.empty()) {
        tokens.push_back(std::move(current));
    }
    tokens.erase(std::remove_if(tokens.begin(),
                                tokens.end(),
                                [](const std::string& token) {
                                    return token.size() < 2;
                                }),
                 tokens.end());
    return tokens;
}

int score_label_against_query(const std::string& label, const std::vector<std::string>& query_tokens)
{
    if (label.empty() || query_tokens.empty()) {
        return 0;
    }

    const std::string lowered_label = to_lower_copy_str(label);
    int score = 0;
    for (const auto& token : query_tokens) {
        if (lowered_label == token) {
            score += 6;
        } else if (lowered_label.find(token) != std::string::npos) {
            score += 3;
        }
    }
    return score;
}

std::vector<std::string> rank_allowed_labels_for_query(const std::vector<std::string>& labels,
                                                       const std::string& query_text,
                                                       std::size_t limit)
{
    struct ScoredLabel {
        std::string label;
        int score{0};
        std::size_t order{0};
    };

    const auto query_tokens = tokenize_prompt_text(query_text);
    std::vector<ScoredLabel> scored;
    scored.reserve(labels.size());
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const int score = score_label_against_query(labels[i], query_tokens);
        if (score > 0) {
            scored.push_back(ScoredLabel{labels[i], score, i});
        }
    }

    std::sort(scored.begin(), scored.end(), [](const auto& lhs, const auto& rhs) {
        if (lhs.score != rhs.score) {
            return lhs.score > rhs.score;
        }
        return lhs.order < rhs.order;
    });

    std::vector<std::string> ranked;
    ranked.reserve(std::min(limit, scored.size()));
    for (const auto& entry : scored) {
        if (ranked.size() == limit) {
            break;
        }
        if (std::find(ranked.begin(), ranked.end(), entry.label) == ranked.end()) {
            ranked.push_back(entry.label);
        }
    }
    return ranked;
}

bool has_image_description_context(const std::string& prompt_path) {
    return prompt_path.find(kImageDescriptionMarker) != std::string::npos;
}

std::string file_type_cache_label(FileType file_type)
{
    return file_type == FileType::Directory ? "D" : "F";
}

bool is_image_prompt_context(const std::string& prompt_name,
                             FileType file_type) {
    return file_type == FileType::File &&
           FileCategoryPolicy::is_supported_image_file_name(prompt_name);
}

bool is_document_prompt_context(const std::string& prompt_name,
                                FileType file_type) {
    return file_type == FileType::File &&
           FileCategoryPolicy::is_supported_document_file_name(prompt_name);
}

std::string extract_learning_context_text(const std::string& prompt_path) {
    if (prompt_path.find(kImageDescriptionMarker) == std::string::npos &&
        prompt_path.find(kDocumentSummaryMarker) == std::string::npos) {
        return {};
    }
    const auto newline = prompt_path.find('\n');
    if (newline == std::string::npos || newline + 1 >= prompt_path.size()) {
        return {};
    }
    return trim_copy(prompt_path.substr(newline + 1));
}

std::string extract_image_description_text(const std::string& prompt_path) {
    const auto marker_pos = prompt_path.find(kImageDescriptionMarker);
    if (marker_pos == std::string::npos) {
        return {};
    }

    const std::size_t content_pos = marker_pos + kImageDescriptionMarker.size();
    if (content_pos >= prompt_path.size()) {
        return {};
    }

    return prompt_path.substr(content_pos);
}

std::string extract_document_summary_text(const std::string& prompt_path) {
    const auto marker_pos = prompt_path.find(kDocumentSummaryMarker);
    if (marker_pos == std::string::npos) {
        return {};
    }

    const std::size_t content_pos = marker_pos + kDocumentSummaryMarker.size();
    if (content_pos >= prompt_path.size()) {
        return {};
    }

    return prompt_path.substr(content_pos);
}

std::string extract_base_prompt_path(const std::string& prompt_path) {
    const auto newline = prompt_path.find('\n');
    if (newline == std::string::npos) {
        return prompt_path;
    }
    return prompt_path.substr(0, newline);
}

DatabaseManager::ResolvedCategory semantic_for_selected_folder(
    DatabaseManager& database, const DatabaseManager::ResolvedCategory& preliminary,
    const FolderTreeCatalog::Selection& selection)
{
    if (preliminary.taxonomy_id != -1 && !preliminary.category.empty() && !preliminary.subcategory.empty() &&
        to_lower_copy_str(preliminary.category) != "uncategorized" &&
        to_lower_copy_str(preliminary.subcategory) != "general") {
        return preliminary;
    }
    const auto labels = Utils::utf8_to_path(FolderStructurePattern::human_label_path(selection.relative_path));
    const auto child = Utils::path_to_utf8(labels.filename());
    const auto parent = Utils::path_to_utf8(labels.parent_path().filename());
    return database.resolve_category(parent.empty() ? child : parent, parent.empty() ? "General" : child);
}

bool is_screenshot_like_image_context(const std::string& prompt_name,
                                      const std::string& prompt_path) {
    const std::string lowered_name = to_lower_copy_str(prompt_name);
    const std::string lowered_description = to_lower_copy_str(extract_image_description_text(prompt_path));
    return contains_any_substring(lowered_name, {
               "screenshot", "screen", "interface", "dashboard", "webpage", "website",
               "admin", "browser", "window", "mockup", "wireframe", "layout", "form"
           }) ||
           contains_any_substring(lowered_description, {
               "screenshot", "screen capture", "user interface", "ui", "dashboard",
               "webpage", "website", "admin panel", "browser window", "application window",
               "app interface", "desktop interface", "form", "layout", "mockup", "wireframe"
	           });
}

bool is_low_information_label(const std::string& label) {
    const std::string normalized = to_lower_copy_str(trim_copy(label));
    return normalized.empty() ||
           normalized == "documents" ||
           normalized == "document" ||
           normalized == "files" ||
           normalized == "file" ||
           normalized == "general" ||
           normalized == "miscellaneous" ||
           normalized == "misc" ||
           normalized == "other" ||
           normalized == "uncategorized";
}

bool is_low_information_image_label(const std::string& label)
{
    const std::string normalized = to_lower_copy_str(trim_copy(label));
    return is_low_information_label(label) ||
           normalized == "image" ||
           normalized == "images" ||
           normalized == "photo" ||
           normalized == "photos" ||
           normalized == "picture" ||
           normalized == "pictures" ||
           normalized == "graphic" ||
           normalized == "graphics" ||
           normalized == "screenshot" ||
           normalized == "screenshots" ||
           normalized == "wallpaper" ||
           normalized == "wallpapers";
}

bool is_stable_document_main_category(const std::string& label)
{
    const std::string normalized = to_lower_copy_str(trim_copy(label));
    return normalized == "documents" ||
           normalized == "presentations" ||
           normalized == "spreadsheets" ||
           normalized == "data exports" ||
           normalized == "configs";
}

std::string choose_document_subcategory(const std::string& stable_main_category,
                                        const std::string& category,
                                        const std::string& subcategory)
{
    const auto same_label = [](const std::string& lhs, const std::string& rhs) {
        return to_lower_copy_str(trim_copy(lhs)) == to_lower_copy_str(trim_copy(rhs));
    };
    const auto normalize_candidate = [&](const std::string& value, bool allow_stable_main) {
        const std::string sanitized = Utils::sanitize_path_label(trim_copy(value));
        if (sanitized.empty() || same_label(sanitized, stable_main_category)) {
            return std::string();
        }
        if (is_low_information_label(sanitized)) {
            return std::string();
        }
        if (!allow_stable_main && is_stable_document_main_category(sanitized)) {
            return std::string();
        }
        return sanitized;
    };

    if (const std::string candidate = normalize_candidate(subcategory, false); !candidate.empty()) {
        return candidate;
    }
    if (const std::string candidate = normalize_candidate(category, false); !candidate.empty()) {
        return candidate;
    }
    if (const std::string candidate = normalize_candidate(subcategory, true); !candidate.empty()) {
        return candidate;
    }
    if (const std::string candidate = normalize_candidate(category, true); !candidate.empty()) {
        return candidate;
    }
    return "General";
}

std::string choose_image_subcategory(const std::string& stable_main_category,
                                     const std::string& category,
                                     const std::string& subcategory)
{
    const auto same_label = [](const std::string& lhs, const std::string& rhs) {
        return to_lower_copy_str(trim_copy(lhs)) == to_lower_copy_str(trim_copy(rhs));
    };
    const auto normalize_candidate = [&](const std::string& value) {
        const std::string sanitized = Utils::sanitize_path_label(trim_copy(value));
        if (sanitized.empty() || same_label(sanitized, stable_main_category)) {
            return std::string();
        }
        if (is_low_information_image_label(sanitized)) {
            return std::string();
        }
        return sanitized;
    };

    if (const std::string candidate = normalize_candidate(subcategory); !candidate.empty()) {
        return candidate;
    }
    if (const std::string candidate = normalize_candidate(category); !candidate.empty()) {
        return candidate;
    }
    return "General";
}

// Returns true when the value appears in the allowed list (case-insensitive).
bool is_allowed(const std::string& value, const std::vector<std::string>& allowed) {
    if (allowed.empty()) {
        return true;
    }
    for (const auto& item : allowed) {
        if (QString::fromStdString(item).compare(QString::fromStdString(value), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

std::pair<std::string, std::string> normalize_image_category_labels(
    const std::string& prompt_name,
    FileType file_type,
    const std::string& category,
    const std::string& subcategory,
    bool whitelist_enabled,
    const std::vector<std::string>& allowed_categories,
    bool prefer_stable_main_category)
{
    if (!is_image_prompt_context(prompt_name, file_type)) {
        return {category, subcategory};
    }
    if (!prefer_stable_main_category || whitelist_enabled) {
        return {category, subcategory};
    }
    (void)allowed_categories;

    const auto stable_main = FileCategoryPolicy::preferred_main_category_for_file_name(prompt_name);
    if (!stable_main) {
        return {category, subcategory};
    }

    return {*stable_main, choose_image_subcategory(*stable_main, category, subcategory)};
}

std::pair<std::string, std::string> normalize_document_category_labels(
    const std::string& prompt_name,
    FileType file_type,
    const std::string& category,
    const std::string& subcategory,
    bool whitelist_enabled,
    bool prefer_stable_main_category)
{
    if (file_type != FileType::File || whitelist_enabled || !prefer_stable_main_category) {
        return {category, subcategory};
    }

    const auto stable_main = FileCategoryPolicy::preferred_main_category_for_file_name(prompt_name);
    if (!stable_main) {
        return {category, subcategory};
    }

    return {*stable_main, choose_document_subcategory(*stable_main, category, subcategory)};
}

std::pair<std::string, std::string> normalize_artifact_category_labels(
    const std::string& prompt_name,
    FileType file_type,
    const std::string& category,
    const std::string& subcategory,
    bool whitelist_enabled)
{
    if (file_type != FileType::File || whitelist_enabled) {
        return {category, subcategory};
    }

    const auto normalized = ArtifactCategoryPolicy::normalize_category_labels(prompt_name, category, subcategory);
    if (!normalized) {
        return {category, subcategory};
    }

    return {normalized->category, normalized->subcategory};
}

std::vector<std::string> category_map_keys(
    const std::unordered_map<std::string, std::vector<std::string>>& subcategories_by_category)
{
    std::vector<std::string> keys;
    keys.reserve(subcategories_by_category.size());
    for (const auto& [category, subcategories] : subcategories_by_category) {
        if (!category.empty() && !subcategories.empty()) {
            keys.push_back(category);
        }
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

std::vector<std::string> allowed_categories_for_whitelist(
    const std::vector<std::string>& categories,
    const std::unordered_map<std::string, std::vector<std::string>>& subcategories_by_category)
{
    if (!categories.empty()) {
        return categories;
    }
    return category_map_keys(subcategories_by_category);
}

std::optional<std::vector<std::string>> explicit_subcategories_for_category(
    const std::string& category,
    const std::unordered_map<std::string, std::vector<std::string>>& subcategories_by_category)
{
    const std::string normalized = to_lower_copy_str(category);
    for (const auto& [mapped_category, subcategories] : subcategories_by_category) {
        if (to_lower_copy_str(mapped_category) == normalized) {
            return subcategories;
        }
    }
    return std::nullopt;
}

std::vector<std::string> effective_subcategories_for_category(
    const std::string& category,
    const std::vector<std::string>& flat_subcategories,
    const std::unordered_map<std::string, std::vector<std::string>>& subcategories_by_category)
{
    if (auto mapped = explicit_subcategories_for_category(category, subcategories_by_category)) {
        return *mapped;
    }
    return flat_subcategories;
}

bool is_allowed_subcategory_for_category(
    const std::string& category,
    const std::string& subcategory,
    const std::vector<std::string>& flat_subcategories,
    const std::unordered_map<std::string, std::vector<std::string>>& subcategories_by_category)
{
    const auto allowed = effective_subcategories_for_category(category,
                                                              flat_subcategories,
                                                              subcategories_by_category);
    return is_allowed(subcategory, allowed);
}

// Preserve user spelling; never replace an invalid answer with an arbitrary list entry.
bool match_whitelist_labels(std::string& category, std::string& subcategory, const Settings& settings)
{
    if (!settings.get_effective_use_whitelist()) return true;
    const auto mapped = settings.get_allowed_subcategories_by_category();
    const auto categories = allowed_categories_for_whitelist(settings.get_allowed_categories(), mapped);
    const auto match = [](std::string& value, const std::vector<std::string>& allowed) {
        if (allowed.empty()) return true;
        for (const auto& literal : allowed) {
            if (QString::fromStdString(literal).compare(QString::fromStdString(value), Qt::CaseInsensitive) == 0) {
                value = literal;
                return true;
            }
        }
        return false;
    };
    return match(category, categories) && match(subcategory,
        effective_subcategories_for_category(category, settings.get_allowed_subcategories(), mapped));
}

std::size_t whitelist_constraint_count(
    const std::vector<std::string>& categories,
    const std::vector<std::string>& flat_subcategories,
    const std::unordered_map<std::string, std::vector<std::string>>& subcategories_by_category)
{
    std::size_t count = categories.size() + flat_subcategories.size();
    for (const auto& [category, subcategories] : subcategories_by_category) {
        if (!category.empty()) {
            count += subcategories.size();
        }
    }
    return count;
}

std::string join_label_list(const std::vector<std::string>& labels)
{
    std::ostringstream oss;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (i > 0) {
            oss << ", ";
        }
        oss << labels[i];
    }
    return oss.str();
}

std::vector<std::string> unique_categories_from_pairs(const std::vector<std::pair<std::string, std::string>>& pairs)
{
    std::vector<std::string> categories;
    for (const auto& [category, subcategory] : pairs) {
        (void)subcategory;
        if (!category.empty() &&
            std::none_of(categories.begin(), categories.end(), [&category](const std::string& existing) {
                return to_lower_copy_str(existing) == to_lower_copy_str(category);
            })) {
            categories.push_back(category);
        }
    }
    return categories;
}

// Returns a lowercase copy of the input string.
std::string to_lower_copy_str(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(TextEncoding::ascii_lower(c));
    });
    return value;
}

bool wait_for_backoff(int wait_seconds,
                      const std::string& display_name,
                      const std::atomic<bool>& stop_flag,
                      const CategorizationService::ProgressCallback& progress_callback,
                      const std::shared_ptr<spdlog::logger>& core_logger)
{
    const int effective_wait = wait_seconds > 0 ? wait_seconds : 60;
    if (progress_callback) {
        progress_callback(fmt::format(
            "[REMOTE] Rate limit hit. Waiting {}s before retrying {}...",
            effective_wait,
            display_name));
    }
    if (core_logger) {
        core_logger->warn("Rate limit hit for '{}'; retrying in {}s", display_name, effective_wait);
    }
    for (int remaining = effective_wait; remaining > 0; --remaining) {
        if (stop_flag.load()) {
            return false;
        }
        if (progress_callback && (remaining % 10 == 0 || remaining <= 3)) {
            progress_callback(fmt::format("[REMOTE] Retrying {} in {}s...", display_name, remaining));
        }
        sleep_for_categorization(std::chrono::seconds(1));
    }
    return !stop_flag.load();
}

struct LlmResponseValidationContext {
    const std::string& display_name;
    const std::string& prompt_name;
    FileType file_type;
    const Settings& settings;
    DatabaseManager& db_manager;
    const std::shared_ptr<spdlog::logger>& core_logger;
    const CategorizationService::ProgressCallback& progress_callback;
    const std::function<DatabaseManager::ResolvedCategory(
        const DatabaseManager::ResolvedCategory&)>& apply_learned_preference;
};

void log_category_normalization(const std::shared_ptr<spdlog::logger>& logger,
                                const char* kind,
                                const std::string& display_name,
                                const std::pair<std::string, std::string>& before,
                                const std::pair<std::string, std::string>& after) {
    if (logger && before != after) {
        logger->info("Normalized {} category for '{}' from '{}'/'{}' to '{}'/'{}'",
                     kind, display_name, before.first, before.second, after.first, after.second);
    }
}

void apply_category_normalizations(const LlmResponseValidationContext& ctx,
                                   std::string& category,
                                   std::string& subcategory) {
    const auto allowed_subcategories_by_category = ctx.settings.get_allowed_subcategories_by_category();
    const auto effective_allowed_categories =
        allowed_categories_for_whitelist(ctx.settings.get_allowed_categories(),
                                         allowed_subcategories_by_category);
    const bool prefer_stable = ctx.settings.get_use_consistency_hints();
    const bool whitelist = ctx.settings.get_effective_use_whitelist();

    auto before = std::make_pair(category, subcategory);
    std::tie(category, subcategory) = normalize_image_category_labels(
        ctx.prompt_name, ctx.file_type, category, subcategory,
        whitelist, effective_allowed_categories, prefer_stable);
    log_category_normalization(ctx.core_logger, "image", ctx.display_name, before, {category, subcategory});

    before = {category, subcategory};
    std::tie(category, subcategory) = normalize_document_category_labels(
        ctx.prompt_name, ctx.file_type, category, subcategory, whitelist, prefer_stable);
    log_category_normalization(ctx.core_logger, "document", ctx.display_name, before, {category, subcategory});

    before = {category, subcategory};
    std::tie(category, subcategory) = normalize_artifact_category_labels(
        ctx.prompt_name, ctx.file_type, category, subcategory, whitelist);
    log_category_normalization(ctx.core_logger, "artifact", ctx.display_name, before, {category, subcategory});
}

DatabaseManager::ResolvedCategory resolve_and_validate_labels(
    const LlmResponseValidationContext& ctx,
    std::string& category,
    std::string& subcategory) {
    if (!match_whitelist_labels(category, subcategory, ctx.settings)) {
        if (ctx.progress_callback) {
            ctx.progress_callback(fmt::format(
                "[LLM-ERROR] {} (answer outside the active whitelist; left unassigned)",
                ctx.display_name));
        }
        return DatabaseManager::ResolvedCategory{-1, "", ""};
    }

    auto resolved = ctx.settings.get_effective_use_whitelist()
        ? ctx.db_manager.resolve_literal_category(category, subcategory)
        : ctx.db_manager.resolve_category(category, subcategory);
    if (ctx.apply_learned_preference) {
        resolved = ctx.apply_learned_preference(resolved);
    }
    const auto validation = CategorizationResponseParser::validate_labels(
        resolved.category, resolved.subcategory);
    if (!validation.valid) {
        if (ctx.progress_callback) {
            ctx.progress_callback(fmt::format("[LLM-ERROR] {} (invalid category/subcategory: {})",
                                              ctx.display_name, validation.error));
        }
        if (ctx.core_logger) {
            ctx.core_logger->warn("Invalid LLM output for '{}': {} (cat='{}', sub='{}')",
                                  ctx.display_name, validation.error,
                                  resolved.category, resolved.subcategory);
        }
        return DatabaseManager::ResolvedCategory{-1, "", ""};
    }
    if (resolved.category.empty()) {
        resolved.category = "Uncategorized";
    }
    return resolved;
}

DatabaseManager::ResolvedCategory normalize_and_validate_llm_response(
    const LlmResponseValidationContext& ctx,
    const std::string& raw_response) {
    if (CategorizationResponseParser::is_category_abstention(raw_response)) {
        if (ctx.progress_callback) {
            ctx.progress_callback(fmt::format(
                "[LLM-ERROR] {} (no suitable permitted category; left unassigned)",
                ctx.display_name));
        }
        return DatabaseManager::ResolvedCategory{-1, "", ""};
    }
    auto [category, subcategory] =
        CategorizationResponseParser::split_category_subcategory(raw_response);
    if (CategorizationResponseParser::is_category_abstention(category)) {
        return DatabaseManager::ResolvedCategory{-1, "", ""};
    }
    apply_category_normalizations(ctx, category, subcategory);
    return resolve_and_validate_labels(ctx, category, subcategory);
}

struct FolderTreeProposalContext {
    const std::string& destination_root;
    const FolderTreeCatalog::Catalog& planning_catalog;
    const FolderTreeCatalog::Catalog& catalog;
    const FolderStructurePattern::Profile& structure_profile;
    const FolderTreeRoutingPlan& routing_plan;
    bool allow_new;
    const std::shared_ptr<spdlog::logger>& core_logger;
    const std::string& display_name;
};

std::optional<FolderTreeCatalog::Selection> validate_folder_tree_proposal(
    const FolderTreeProposalContext& ctx,
    FolderTreeCatalog::Selection selection) {
    if (!selection.suggested_new) {
        return selection;
    }
    if (const auto equivalent = ctx.routing_plan.find_equivalent_proposal(
            ctx.destination_root, selection.relative_path,
            ctx.structure_profile.has_recognized_conventions)) {
        if (const auto reused = FolderTreeCatalog::resolve_target_path(*equivalent, ctx.catalog, true)) {
            if (reused->relative_path != selection.relative_path &&
                ctx.core_logger && !ctx.display_name.empty()) {
                ctx.core_logger->info("Reusing proposed folder '{}' instead of '{}' for '{}'",
                                      reused->relative_path, selection.relative_path, ctx.display_name);
            }
            selection = *reused;
        }
    }
    // Resolve equivalent proposals before allocation, including exhausted numeric ranges.
    std::optional<FolderTreeCatalog::Catalog> physical_siblings;
    const auto inventory = [&](std::string_view parent)
        -> std::optional<std::vector<FolderTreeCatalog::Entry>> {
        std::string error;
        physical_siblings = FolderTreeCatalog::scan_direct_children(
            Utils::utf8_to_path(ctx.destination_root), parent, &error);
        if (!physical_siblings) {
            if (ctx.core_logger) {
                ctx.core_logger->warn("Cannot inspect allocation siblings in '{}': {}", parent, error);
            }
            return std::nullopt;
        }
        return physical_siblings->entries();
    };
    const auto allocated = FolderStructurePattern::allocate_proposed_path(
        ctx.planning_catalog, selection.relative_path, inventory);
    return allocated && physical_siblings
        ? FolderTreeCatalog::resolve_target_path(*allocated, *physical_siblings, ctx.allow_new)
        : std::nullopt;
}

}

CategorizationService::CategorizationService(Settings& settings,
                                             DatabaseManager& db_manager,
                                             std::shared_ptr<spdlog::logger> core_logger,
                                             UserLearningStore* user_learning_store)
    : settings(settings),
      db_manager(db_manager),
      core_logger(std::move(core_logger)),
      user_learning_store_(user_learning_store) {}

bool CategorizationService::ensure_remote_credentials(std::string* error_message) const
{
    const LLMChoice choice = settings.get_llm_choice();
    if (!is_remote_choice(choice)) {
        return true;
    }

    if (choice == LLMChoice::Remote_Custom) {
        const auto id = settings.get_active_custom_api_id();
        const CustomApiEndpoint endpoint = settings.find_custom_api_endpoint(id);
        if (is_valid_custom_api_endpoint(endpoint)) {
            return true;
        }
        if (core_logger) {
            core_logger->error("Custom API endpoint selected but is missing required settings.");
        }
        if (error_message) {
            *error_message = "Custom API endpoint is missing required settings. Please edit it in the Select LLM dialog.";
        }
        return false;
    }

    const bool has_key = (choice == LLMChoice::Remote_OpenAI)
        ? !settings.get_openai_api_key().empty()
        : !settings.get_gemini_api_key().empty();
    if (has_key) {
        return true;
    }

    const char* provider = choice == LLMChoice::Remote_OpenAI ? "OpenAI" : "Gemini";
    if (core_logger) {
        core_logger->error("Remote LLM selected but {} API key is not configured.", provider);
    }
    if (error_message) {
        *error_message = fmt::format("Remote model credentials are missing. Enter your {} API key in the Select LLM dialog.", provider);
    }
    return false;
}

std::vector<CategorizedFile> CategorizationService::prune_empty_cached_entries(const std::string& directory_path)
{
    return db_manager.remove_empty_categorizations(directory_path);
}

std::vector<CategorizedFile> CategorizationService::load_cached_entries(const std::string& directory_path) const
{
    auto cached = settings.get_include_subdirectories()
        ? db_manager.get_categorized_files_recursive(directory_path)
        : db_manager.get_categorized_files(directory_path);

    const CategoryLanguage language = settings.get_category_language();
    for (auto& entry : cached) {
        entry = db_manager.localize_categorized_file(entry, language);
    }
    return cached;
}

std::vector<CategorizedFile> CategorizationService::categorize_entries(
    const std::vector<FileEntry>& files,
    bool is_local_llm,
    std::atomic<bool>& stop_flag,
    const ProgressCallback& progress_callback,
    const QueueCallback& queue_callback,
    const CompletionCallback& completion_callback,
    const RecategorizationCallback& recategorization_callback,
    std::function<std::unique_ptr<ILLMClient>()> llm_factory,
    const PromptOverrideProvider& prompt_override,
    const SuggestedNameProvider& suggested_name_provider,
    const ResultCallback& result_callback,
    FolderTreeRoutingPlan* routing_plan) const
{
    std::vector<CategorizedFile> categorized;
    if (files.empty()) {
        return categorized;
    }
    if (stop_flag.load()) {
        return categorized;
    }

    auto llm = llm_factory ? llm_factory() : nullptr;
    if (!llm) {
        throw std::runtime_error("Failed to create LLM client.");
    }

    categorized.reserve(files.size());
    SessionHistoryMap session_history;
    FolderTreeRoutingPlan local_routing_plan;
    auto& reservations = routing_plan ? *routing_plan : local_routing_plan;
    const int remote_requests_per_minute = is_local_llm ? 0 : resolve_remote_requests_per_minute();

    auto resolve_llm_worker_count = [&]() -> std::size_t {
        if (remote_requests_per_minute > 0 || files.size() <= 1) {
            return 1;
        }
        if (const char* raw = std::getenv("AI_FILE_SORTER_LLM_WORKERS"); raw && *raw != '\0') {
            errno = 0;
            char* end_ptr = nullptr;
            const long parsed = std::strtol(raw, &end_ptr, 10);
            const int parse_errno = errno;
            if (end_ptr != raw && end_ptr && *end_ptr == '\0') {
                if (parse_errno == ERANGE) {
                    return parsed > 0 ? 8 : 1;
                }
                if (parsed >= 1) {
                    return static_cast<std::size_t>(std::clamp<long>(parsed, 1, 8));
                }
            }
        }
        const int configured = settings.get_llm_concurrent_requests();
        if (configured > 0) {
            return static_cast<std::size_t>(std::clamp(configured, 1, 8));
        }
        if (!is_local_llm) {
            const auto choice = settings.get_llm_choice();
            if (choice == LLMChoice::Remote_OpenAI || choice == LLMChoice::Remote_Custom) {
                return 4;
            }
            // Remote_Gemini defaults to 1 because free/default Gemini tiers enforce tighter rate
            // limits; users can still override via Settings or AI_FILE_SORTER_LLM_WORKERS.
            return 1;
        }
        // Local LLM Auto stays at 1 because active model file size is not available here
        // to prove safe VRAM headroom for a second instance (unlike visual analysis). Users
        // can opt into higher concurrency via Settings or AI_FILE_SORTER_LLM_WORKERS.
        return 1;
    };

    const std::size_t requested_workers = resolve_llm_worker_count();
    if (requested_workers > 1 && llm_factory) {
        std::vector<std::unique_ptr<ILLMClient>> clients;
        clients.reserve(requested_workers);
        clients.push_back(std::move(llm));
        for (std::size_t w = 1; w < requested_workers; ++w) {
            if (stop_flag.load()) {
                break;
            }
            try {
                auto extra = llm_factory();
                if (!extra) {
                    break;
                }
                clients.push_back(std::move(extra));
            } catch (const std::exception& ex) {
                if (core_logger) {
                    core_logger->warn(
                        "Could not initialize LLM worker #{}; continuing with {} worker(s): {}",
                        w + 1, clients.size(), ex.what());
                }
                break;
            }
        }

        if (clients.size() > 1) {
            if (core_logger) {
                core_logger->info("Running categorization with {} parallel worker(s) (requested {}).",
                                  clients.size(), requested_workers);
            }
            if (progress_callback) {
                progress_callback(fmt::format("[LLM] Running with {} parallel workers.", clients.size()));
            }

            const bool folder_tree_sorting = settings.get_sorting_mode() == SortingMode::ExistingFolderTree;
            const bool allow_new_folders = settings.get_suggest_new_folders();
            const bool use_consistency_hints = settings.get_use_consistency_hints();

            struct PreparedItem {
                FileEntry entry;
                std::string dir_path;
                std::string display_path;
                std::string prompt_name;
                std::string prompt_path;
                std::string prompt_path_display;
                std::string suggested_name;
                std::string combined_context;
                std::optional<DatabaseManager::ResolvedCategory> resolved;
                bool needs_llm{false};
                bool needs_route{false};
                bool cancelled{false};
                std::exception_ptr fatal_error_ptr;
            };

            struct RouteJob {
                std::size_t item_index{0};
                std::string prompt_name;
                std::string prompt_path_display;
                FileType file_type{FileType::File};
                std::string category;
                std::string subcategory;
                std::string destination_root;
                std::string fingerprint;
            };

            auto record_round1_error = [&](PreparedItem& item, std::exception_ptr error_ptr) {
                item.fatal_error_ptr = error_ptr;
                try {
                    std::rethrow_exception(error_ptr);
                } catch (const std::exception& ex) {
                    const std::string err_msg =
                        fmt::format("[LLM-ERROR] {} ({})", item.entry.file_name, ex.what());
                    if (progress_callback) {
                        progress_callback(err_msg);
                    }
                    if (core_logger) {
                        core_logger->error("LLM error while categorizing '{}': {}",
                                           item.entry.file_name, ex.what());
                    }
                } catch (...) {
                    if (core_logger) {
                        core_logger->error("Unknown LLM error while categorizing '{}'",
                                           item.entry.file_name);
                    }
                }
            };

            auto apply_round1_response = [&](PreparedItem& item, const std::string& raw) {
                const auto apply_learned = [&](const DatabaseManager::ResolvedCategory& candidate) {
                    return prefer_learned_candidate_for_generic_result(
                        candidate, item.prompt_name, item.prompt_path_display, item.entry.type);
                };
                const LlmResponseValidationContext ctx{
                    item.entry.file_name, item.prompt_name, item.entry.type,
                    settings, db_manager, core_logger, progress_callback, apply_learned};
                auto resolved = normalize_and_validate_llm_response(ctx, raw);
                if (resolved.taxonomy_id == -1) {
                    item.resolved = std::move(resolved);
                    return;
                }
                const auto display_resolved = localize_resolved_category(*clients.front(), resolved);
                emit_progress_message(progress_callback, "AI", item.entry.file_name,
                                      display_resolved, item.display_path, item.prompt_path_display);
                item.resolved = std::move(resolved);
                item.needs_route = folder_tree_sorting;
            };

            const std::size_t chunk_size = clients.size() * 4;
            for (std::size_t offset = 0; offset < files.size(); offset += chunk_size) {
                if (stop_flag.load()) {
                    break;
                }
                const std::size_t count = std::min(chunk_size, files.size() - offset);
                std::vector<PreparedItem> items;
                items.reserve(count);
                std::vector<std::size_t> llm_job_indices;

                for (std::size_t i = 0; i < count; ++i) {
                    const auto& entry = files[offset + i];
                    if (queue_callback) {
                        queue_callback(entry);
                    }
                    PreparedItem item;
                    item.entry = entry;
                    const std::filesystem::path entry_path = Utils::utf8_to_path(entry.full_path);
                    item.dir_path = Utils::path_to_utf8(entry_path.parent_path());
                    item.display_path = Utils::abbreviate_user_path(entry.full_path);
                    item.suggested_name = suggested_name_provider ? suggested_name_provider(entry) : std::string();
                    const auto override_value = prompt_override ? prompt_override(entry) : std::nullopt;
                    item.prompt_name = override_value ? override_value->name : entry.file_name;
                    item.prompt_path = override_value ? override_value->path : entry.full_path;
                    const auto base_prompt_path = extract_base_prompt_path(item.prompt_path);
                    item.prompt_path_display = Utils::abbreviate_user_path(base_prompt_path) +
                                               item.prompt_path.substr(base_prompt_path.size());
                    const bool rich_image_context = has_image_description_context(item.prompt_path);
                    const std::string extension = extract_extension(entry.file_name);
                    const std::string signature = make_file_signature(entry.type, extension);
                    std::string hint_block;
                    if (use_consistency_hints && !rich_image_context) {
                        const auto hints = collect_consistency_hints(signature, session_history, extension, entry.type);
                        hint_block = format_hint_block(hints);
                    }
                    item.combined_context = build_combined_context(
                        hint_block,
                        item.prompt_name,
                        item.prompt_name + "\n" + extract_learning_context_text(item.prompt_path),
                        entry.type);

                    if (auto cached = try_cached_categorization(item.entry.file_name,
                                                                item.display_path,
                                                                item.prompt_path_display,
                                                                item.dir_path,
                                                                item.entry.type,
                                                                progress_callback)) {
                        const auto display_resolved = localize_resolved_category(*clients.front(), *cached);
                        emit_progress_message(progress_callback, "CACHE", item.entry.file_name,
                                              display_resolved, item.display_path, item.prompt_path_display);
                        item.resolved = *cached;
                        item.needs_route = folder_tree_sorting;
                    } else if (!is_local_llm &&
                               !ensure_remote_credentials_for_request(item.entry.file_name, progress_callback)) {
                        item.resolved = DatabaseManager::ResolvedCategory{-1, "", ""};
                    } else {
                        item.needs_llm = true;
                        llm_job_indices.push_back(i);
                    }
                    items.push_back(std::move(item));
                }

                // Round 1: parallel semantic categorization
                if (!llm_job_indices.empty()) {
                    auto outcomes = BoundedWorkExecutor::run_batch(
                        llm_job_indices,
                        clients,
                        stop_flag,
                        [&](std::unique_ptr<ILLMClient>& worker, std::size_t, const std::size_t& item_idx) {
                            const auto& it = items[item_idx];
                            return run_llm_with_timeout(*worker,
                                                        it.prompt_name,
                                                        it.prompt_path_display,
                                                        it.entry.type,
                                                        is_local_llm,
                                                        it.combined_context);
                        });

                    std::vector<std::size_t> backoff_item_indices;
                    int max_backoff_seconds = 0;
                    std::size_t first_fatal_item_index = std::numeric_limits<std::size_t>::max();
                    for (std::size_t j = 0; j < llm_job_indices.size(); ++j) {
                        const std::size_t item_idx = llm_job_indices[j];
                        auto& item = items[item_idx];
                        if (!outcomes[j].attempted()) {
                            item.resolved.reset();
                            item.cancelled = true;
                            continue;
                        }
                        if (outcomes[j].error) {
                            try {
                                std::rethrow_exception(outcomes[j].error);
                            } catch (const BackoffError& backoff) {
                                const int wait_seconds =
                                    backoff.retry_after_seconds() > 0 ? backoff.retry_after_seconds() : 60;
                                max_backoff_seconds = std::max(max_backoff_seconds, wait_seconds);
                                backoff_item_indices.push_back(item_idx);
                            } catch (...) {
                                first_fatal_item_index = std::min(first_fatal_item_index, item_idx);
                                record_round1_error(item, outcomes[j].error);
                            }
                            continue;
                        }
                        apply_round1_response(item, *outcomes[j].value);
                    }

                    // Filter out backoff retries that sit after an earlier fatal error in input order.
                    backoff_item_indices.erase(
                        std::remove_if(backoff_item_indices.begin(), backoff_item_indices.end(),
                                       [&](std::size_t idx) { return idx > first_fatal_item_index; }),
                        backoff_item_indices.end());

                    if (!backoff_item_indices.empty()) {
                        const auto& first_item = items[backoff_item_indices.front()];
                        if (!wait_for_backoff(max_backoff_seconds, first_item.entry.file_name,
                                              stop_flag, progress_callback, core_logger)) {
                            for (const std::size_t item_idx : backoff_item_indices) {
                                items[item_idx].resolved.reset();
                                items[item_idx].cancelled = true;
                            }
                        } else {
                            for (const std::size_t item_idx : backoff_item_indices) {
                                auto& item = items[item_idx];
                                if (stop_flag.load()) {
                                    item.resolved.reset();
                                    item.cancelled = true;
                                    continue;
                                }
                                try {
                                    const std::string raw = run_llm_with_timeout(
                                        *clients.front(),
                                        item.prompt_name,
                                        item.prompt_path_display,
                                        item.entry.type,
                                        is_local_llm,
                                        item.combined_context);
                                    apply_round1_response(item, raw);
                                } catch (...) {
                                    record_round1_error(item, std::current_exception());
                                    break;
                                }
                            }
                        }
                    }
                }

                // Round 2: parallel folder-tree routing (if ExistingFolderTree mode)
                const bool has_round1_fatal_error = std::any_of(
                    items.begin(), items.end(),
                    [](const PreparedItem& item) { return static_cast<bool>(item.fatal_error_ptr); });
                if (folder_tree_sorting && !has_round1_fatal_error) {
                    const auto plugin_profiles = folder_structure_profiles();
                    std::unordered_map<std::string, FolderTreeCatalog::Catalog> catalogs;
                    std::unordered_map<std::string, FolderStructurePattern::Profile> structure_profiles;
                    std::unordered_map<std::string, FolderTreeCatalog::Catalog> planning_snapshots;
                    std::vector<RouteJob> route_jobs;
                    std::vector<std::optional<FolderTreeCatalog::Selection>> route_cache_hits(items.size());
                    std::vector<bool> route_cancelled(items.size(), false);

                    for (std::size_t i = 0; i < items.size(); ++i) {
                        auto& item = items[i];
                        if (!item.needs_route || !item.resolved || item.resolved->taxonomy_id == -1 ||
                            item.resolved->category.empty() || item.fatal_error_ptr) {
                            continue;
                        }
                        const std::string analysis_root =
                            settings.get_sort_folder().empty() ? item.dir_path : settings.get_sort_folder();
                        const std::string destination_root =
                            settings.get_effective_destination_folder(analysis_root);
                        auto [cat_it, inserted] = catalogs.try_emplace(destination_root);
                        if (inserted) {
                            cat_it->second = FolderTreeCatalog::Catalog::scan(Utils::utf8_to_path(destination_root));
                            structure_profiles.emplace(
                                destination_root,
                                FolderStructurePattern::infer_profile(cat_it->second, plugin_profiles));
                            planning_snapshots.emplace(
                                destination_root,
                                allow_new_folders ? reservations.planning_catalog(destination_root, cat_it->second)
                                                  : cat_it->second);
                        }
                        const auto& catalog = cat_it->second;
                        const auto& planning_cat = planning_snapshots.at(destination_root);
                        const auto& structure_profile = structure_profiles.at(destination_root);
                        const std::string fingerprint = catalog.fingerprint();
                        if (auto cached_route = db_manager.get_folder_tree_routing(
                                item.entry.file_name, item.entry.type, item.dir_path,
                                destination_root, fingerprint, allow_new_folders,
                                item.resolved->category, item.resolved->subcategory)) {
                            if (auto sel = FolderTreeCatalog::resolve_target_path(
                                    cached_route->target_folder_relative_path, catalog, allow_new_folders)) {
                                const FolderTreeProposalContext prop_ctx{
                                    destination_root, planning_cat, catalog, structure_profile,
                                    reservations, allow_new_folders, core_logger,
                                    item.entry.file_name};
                                if (auto validated = validate_folder_tree_proposal(prop_ctx, *sel)) {
                                    route_cache_hits[i] = *validated;
                                    continue;
                                }
                            }
                        }
                        RouteJob job;
                        job.item_index = i;
                        job.prompt_name = item.prompt_name;
                        job.prompt_path_display = item.prompt_path_display;
                        job.file_type = item.entry.type;
                        job.category = item.resolved->category;
                        job.subcategory = item.resolved->subcategory;
                        job.destination_root = destination_root;
                        job.fingerprint = fingerprint;
                        route_jobs.push_back(std::move(job));
                    }

                    std::vector<std::optional<FolderTreeCatalog::Selection>> routed_selections(items.size());
                    for (std::size_t i = 0; i < items.size(); ++i) {
                        routed_selections[i] = route_cache_hits[i];
                    }

                    auto run_route_job = [&](ILLMClient& worker, const RouteJob& job)
                        -> std::optional<FolderTreeCatalog::Selection> {
                        const auto& planning_cat = planning_snapshots.at(job.destination_root);
                        const auto& base_cat = catalogs.at(job.destination_root);
                        const auto& structure_profile = structure_profiles.at(job.destination_root);
                        return FolderTreeLLMRouter::select(
                            planning_cat, allow_new_folders,
                            job.category, job.subcategory, plugin_profiles,
                            [&](const std::string& context, const LLMResponseConstraint& constraint) {
                                return run_llm_with_timeout(worker,
                                                            job.prompt_name,
                                                            job.prompt_path_display,
                                                            job.file_type,
                                                            is_local_llm,
                                                            context,
                                                            &constraint);
                            },
                            [&](FolderTreeCatalog::Selection candidate)
                                -> std::optional<FolderTreeCatalog::Selection> {
                                const auto physical = FolderTreeCatalog::resolve_target_path(
                                    candidate.relative_path, base_cat, allow_new_folders);
                                const FolderTreeProposalContext prop_ctx{
                                    job.destination_root, planning_cat, base_cat, structure_profile,
                                    reservations, allow_new_folders, core_logger,
                                    items[job.item_index].entry.file_name};
                                return physical
                                    ? validate_folder_tree_proposal(prop_ctx, *physical)
                                    : std::nullopt;
                            });
                    };

                    if (!route_jobs.empty()) {
                        auto route_outcomes = BoundedWorkExecutor::run_batch(
                            route_jobs,
                            clients,
                            stop_flag,
                            [&](std::unique_ptr<ILLMClient>& worker, std::size_t, const RouteJob& job) {
                                return run_route_job(*worker, job);
                            });

                        std::vector<std::size_t> backoff_route_job_indices;
                        int max_backoff_seconds = 0;
                        for (std::size_t j = 0; j < route_jobs.size(); ++j) {
                            const std::size_t idx = route_jobs[j].item_index;
                            if (!route_outcomes[j].attempted()) {
                                route_cancelled[idx] = true;
                                continue;
                            }
                            if (route_outcomes[j].error) {
                                try {
                                    std::rethrow_exception(route_outcomes[j].error);
                                } catch (const BackoffError& backoff) {
                                    const int wait_seconds =
                                        backoff.retry_after_seconds() > 0 ? backoff.retry_after_seconds() : 60;
                                    max_backoff_seconds = std::max(max_backoff_seconds, wait_seconds);
                                    backoff_route_job_indices.push_back(j);
                                } catch (const std::exception& ex) {
                                    if (core_logger) {
                                        core_logger->warn("Folder-tree routing LLM failed for '{}': {}",
                                                          items[idx].entry.file_name, ex.what());
                                    }
                                } catch (...) {
                                    items[idx].fatal_error_ptr = route_outcomes[j].error;
                                }
                                continue;
                            }
                            routed_selections[idx] = *route_outcomes[j].value;
                        }

                        if (!backoff_route_job_indices.empty()) {
                            const auto& first_job = route_jobs[backoff_route_job_indices.front()];
                            if (!wait_for_backoff(max_backoff_seconds,
                                                  items[first_job.item_index].entry.file_name,
                                                  stop_flag, progress_callback, core_logger)) {
                                for (const std::size_t j : backoff_route_job_indices) {
                                    route_cancelled[route_jobs[j].item_index] = true;
                                }
                            } else {
                                for (const std::size_t j : backoff_route_job_indices) {
                                    const auto& job = route_jobs[j];
                                    const std::size_t idx = job.item_index;
                                    if (stop_flag.load()) {
                                        route_cancelled[idx] = true;
                                        continue;
                                    }
                                    try {
                                        routed_selections[idx] = run_route_job(*clients.front(), job);
                                    } catch (const BackoffError& ex) {
                                        if (core_logger) {
                                            core_logger->warn("Folder-tree routing hit rate limit again for '{}': {}",
                                                              items[idx].entry.file_name, ex.what());
                                        }
                                        items[idx].fatal_error_ptr = std::current_exception();
                                        break;
                                    } catch (const std::exception& ex) {
                                        if (core_logger) {
                                            core_logger->warn("Folder-tree routing LLM failed for '{}': {}",
                                                              items[idx].entry.file_name, ex.what());
                                        }
                                    } catch (...) {
                                        items[idx].fatal_error_ptr = std::current_exception();
                                        break;
                                    }
                                }
                            }
                        }
                    }

                    // Commit routing results sequentially on coordinator thread
                    for (std::size_t i = 0; i < items.size(); ++i) {
                        auto& item = items[i];
                        if (!item.needs_route || !item.resolved || item.resolved->taxonomy_id == -1 ||
                            item.resolved->category.empty() || item.fatal_error_ptr) {
                            continue;
                        }
                        if (route_cancelled[i]) {
                            item.resolved.reset();
                            item.cancelled = true;
                            continue;
                        }
                        if (!routed_selections[i]) {
                            if (progress_callback) {
                                progress_callback(fmt::format("[LLM-ERROR] {} (no valid target folder)",
                                                              item.entry.file_name));
                            }
                            item.resolved = DatabaseManager::ResolvedCategory{-1, "", ""};
                            continue;
                        }
                        const std::string analysis_root =
                            settings.get_sort_folder().empty() ? item.dir_path : settings.get_sort_folder();
                        const std::string destination_root =
                            settings.get_effective_destination_folder(analysis_root);
                        const auto& catalog = catalogs.at(destination_root);
                        const auto& structure_profile = structure_profiles.at(destination_root);
                        const auto current_planning = allow_new_folders
                            ? reservations.planning_catalog(destination_root, catalog)
                            : catalog;
                        const FolderTreeProposalContext prop_ctx{
                            destination_root, current_planning, catalog, structure_profile,
                            reservations, allow_new_folders, core_logger, item.entry.file_name};
                        const auto validated = validate_folder_tree_proposal(
                            prop_ctx, *routed_selections[i]);
                        if (!validated) {
                            if (progress_callback) {
                                progress_callback(fmt::format("[LLM-ERROR] {} (no valid target folder)",
                                                              item.entry.file_name));
                            }
                            item.resolved = DatabaseManager::ResolvedCategory{-1, "", ""};
                            continue;
                        }
                        auto selection = *validated;
                        if (allow_new_folders && selection.suggested_new) {
                            reservations.reserve(destination_root, selection.relative_path);
                        }
                        const auto best_existing = FolderTreeCatalog::best_semantic_match(
                            catalog, item.resolved->category, item.resolved->subcategory);
                        DatabaseManager::FolderTreeRoutingRecord record;
                        record.destination_root = destination_root;
                        record.tree_fingerprint = catalog.fingerprint();
                        record.allow_new_folders = allow_new_folders;
                        record.semantic_category = item.resolved->category;
                        record.semantic_subcategory = item.resolved->subcategory;
                        record.semantic_target_folder = FolderTreeCatalog::semantic_target_path(
                            item.resolved->category, item.resolved->subcategory);
                        if (best_existing) {
                            record.best_existing_folder = best_existing->entry.relative_path;
                            record.best_existing_score = best_existing->score;
                        }
                        record.target_folder_relative_path = selection.relative_path;
                        record.target_folder_suggested_new = selection.suggested_new;
                        record.target_folder_exists = selection.exists;
                        db_manager.insert_or_update_folder_tree_routing(
                            item.entry.file_name, file_type_cache_label(item.entry.type),
                            item.dir_path, record);

                        auto routed = semantic_for_selected_folder(db_manager, *item.resolved, selection);
                        routed.target_folder_relative_path = selection.relative_path;
                        routed.folder_tree_routing_explanation = FolderTreeRoutingExplanation::build({
                            routed.category, routed.subcategory,
                            FolderTreeCatalog::semantic_target_path(routed.category, routed.subcategory),
                            selection, best_existing, structure_profile
                        });
                        routed.folder_tree_mode = true;
                        routed.target_folder_suggested_new = selection.suggested_new;
                        routed.target_folder_exists = selection.exists;
                        routed.folder_tree_allow_new_folders = allow_new_folders;
                        item.resolved = std::move(routed);
                        emit_progress_message(progress_callback,
                                              route_cache_hits[i] ? "ROUTE-CACHE" : "ROUTE",
                                              item.entry.file_name, *item.resolved,
                                              item.display_path, item.prompt_path_display);
                    }
                }

                // Commit storage, callbacks, and results in input order
                for (auto& item : items) {
                    if (item.fatal_error_ptr) {
                        std::rethrow_exception(item.fatal_error_ptr);
                    }
                    if (!item.resolved) {
                        if (!item.cancelled && completion_callback) {
                            completion_callback(item.entry);
                        }
                        continue;
                    }
                    const auto& resolved = *item.resolved;
                    if (auto retry = handle_empty_result(item.entry, item.dir_path, resolved,
                                                         use_consistency_hints, is_local_llm,
                                                         recategorization_callback)) {
                        categorized.push_back(*retry);
                        if (result_callback) {
                            result_callback(*retry);
                        }
                        if (completion_callback) {
                            completion_callback(item.entry);
                        }
                        continue;
                    }
                    if (resolved.taxonomy_id != -1 && !resolved.category.empty() && !resolved.subcategory.empty()) {
                        update_storage_with_result(item.entry, item.dir_path, resolved,
                                                   use_consistency_hints, item.suggested_name, session_history);
                    }
                    const auto display_resolved =
                        db_manager.localize_category(resolved, settings.get_category_language());
                    CategorizedFile result{item.dir_path, item.entry.file_name, item.entry.type,
                                           display_resolved.category, display_resolved.subcategory,
                                           resolved.taxonomy_id};
                    result.used_consistency_hints = use_consistency_hints;
                    result.suggested_name = item.suggested_name;
                    result.canonical_category = resolved.category;
                    result.canonical_subcategory = resolved.subcategory;
                    result.learning_context = extract_learning_context_text(item.prompt_path);
                    result.target_folder_relative_path = resolved.target_folder_relative_path;
                    result.folder_tree_routing_explanation = resolved.folder_tree_routing_explanation;
                    result.folder_tree_mode = resolved.folder_tree_mode;
                    result.target_folder_suggested_new = resolved.target_folder_suggested_new;
                    result.target_folder_exists = resolved.target_folder_exists;
                    result.folder_tree_allow_new_folders = resolved.folder_tree_allow_new_folders;
                    categorized.push_back(std::move(result));
                    if (result_callback) {
                        result_callback(categorized.back());
                    }
                    if (completion_callback) {
                        completion_callback(item.entry);
                    }
                }
            }

            return categorized;
        }
        llm = std::move(clients.front());
    }
    std::chrono::steady_clock::time_point next_remote_request = std::chrono::steady_clock::now();
    RemoteThrottleCallback remote_throttle_callback;
    if (remote_requests_per_minute > 0) {
        const auto interval_ms = std::chrono::milliseconds(
            std::max(1, (60000 + remote_requests_per_minute - 1) / remote_requests_per_minute));
        remote_throttle_callback = [&](const std::string& item_name) {
            auto now = std::chrono::steady_clock::now();
            if (now < next_remote_request) {
                const auto wait_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    next_remote_request - now).count();
                if (progress_callback && wait_ms >= 1000) {
                    progress_callback(fmt::format(
                        "[REMOTE] Waiting {:.1f}s to respect the configured request limit before {}...",
                        static_cast<double>(wait_ms) / 1000.0,
                        item_name));
                }
                while (now < next_remote_request) {
                    if (stop_flag.load()) {
                        return false;
                    }
                    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                        next_remote_request - now);
                    sleep_for_categorization(std::min(remaining, std::chrono::milliseconds(250)));
                    now = std::chrono::steady_clock::now();
                }
            }
            next_remote_request = std::chrono::steady_clock::now() + interval_ms;
            return true;
        };
    }

    for (const auto& entry : files) {
        if (stop_flag.load()) {
            break;
        }

        if (queue_callback) {
            queue_callback(entry);
        }

        const std::string suggested_name = suggested_name_provider
            ? suggested_name_provider(entry)
            : std::string();
        const auto override_value = prompt_override ? prompt_override(entry) : std::nullopt;
        if (auto categorized_entry = categorize_single_entry(*llm,
                                                             is_local_llm,
                                                             entry,
                                                             override_value,
                                                             suggested_name,
                                                             stop_flag,
                                                             progress_callback,
                                                              recategorization_callback,
                                                              session_history,
                                                              remote_throttle_callback,
                                                              reservations)) {
            categorized.push_back(*categorized_entry);
            if (result_callback) {
                result_callback(*categorized_entry);
            }
        }

        if (completion_callback) {
            completion_callback(entry);
        }
    }

    return categorized;
}

std::string CategorizationService::build_whitelist_context() const
{
    std::ostringstream oss;
    const auto raw_cats = settings.get_allowed_categories();
    const auto subs = settings.get_allowed_subcategories();
    const auto subcategories_by_category = settings.get_allowed_subcategories_by_category();
    const auto cats = allowed_categories_for_whitelist(raw_cats, subcategories_by_category);
    if (whitelist_constraint_count(raw_cats, subs, subcategories_by_category) == 0) {
        return "Category and subcategory labels are unrestricted.";
    }
    oss << LLMPrompt::kCategoryWhitelistHeader << kWhitelistInstructions;
    if (!cats.empty()) {
        oss << "Allowed main categories (pick exactly one label from the numbered list):\n";
        for (size_t i = 0; i < cats.size(); ++i) {
            oss << (i + 1) << ") " << cats[i] << "\n";
        }
    }
    if (!subcategories_by_category.empty()) {
        oss << "Allowed subcategories by main category (use only labels listed for the chosen main category):\n";
        std::size_t row = 1;
        for (const auto& category : cats.empty() ? category_map_keys(subcategories_by_category) : cats) {
            const auto mapped = explicit_subcategories_for_category(category, subcategories_by_category);
            if (!mapped || mapped->empty()) {
                continue;
            }
            oss << row++ << ") " << category << " : " << join_label_list(*mapped) << "\n";
        }
        if (!subs.empty()) {
            oss << "For categories not listed above, allowed subcategories are: "
                << join_label_list(subs) << "\n";
        } else {
            oss << "For categories not listed above, subcategories are unrestricted; use a concise descriptive label.";
        }
        return oss.str();
    }
    if (!subs.empty()) {
        oss << "Allowed subcategories (pick exactly one label from the numbered list):\n";
        for (size_t i = 0; i < subs.size(); ++i) {
            oss << (i + 1) << ") " << subs[i] << "\n";
        }
    } else {
        oss << "Allowed subcategories: any concise descriptive label.";
    }
    return oss.str();
}

std::string CategorizationService::build_main_category_candidate_context(const std::string& prompt_name,
                                                                         FileType file_type) const
{
    if (settings.get_effective_use_whitelist()) {
        return std::string();
    }

    const auto selection = FileCategoryPolicy::determine_main_category_selection(prompt_name, file_type);
    if (selection.categories.empty()) {
        return std::string();
    }

    std::ostringstream oss;
    oss << "Allowed main categories (pick exactly one label from the numbered list):\n";
    for (std::size_t i = 0; i < selection.categories.size(); ++i) {
        oss << (i + 1) << ") " << selection.categories[i] << "\n";
    }

    if (std::find(selection.categories.begin(), selection.categories.end(), "Other") !=
        selection.categories.end()) {
        oss << "Use Other only when none of the listed family categories clearly fits the file.\n";
    }

    oss << "Allowed subcategories: any (pick a specific, relevant subcategory; do not repeat the main category).";
    return oss.str();
}

std::string CategorizationService::build_whitelist_context_for_prompt(const std::string& prompt_name,
                                                                      const std::string& prompt_path) const
{
    const auto cats = settings.get_allowed_categories();
    const auto subs = settings.get_allowed_subcategories();
    const auto subcategories_by_category = settings.get_allowed_subcategories_by_category();
    if (whitelist_constraint_count(cats, subs, subcategories_by_category) <= kLargeWhitelistPromptThreshold) {
        return build_whitelist_context();
    }
    return build_large_whitelist_candidate_context(prompt_name, prompt_path);
}

std::string CategorizationService::build_large_whitelist_candidate_context(const std::string& prompt_name,
                                                                          const std::string& prompt_path) const
{
    const auto cats = settings.get_allowed_categories();
    const auto subs = settings.get_allowed_subcategories();
    const auto subcategories_by_category = settings.get_allowed_subcategories_by_category();
    const auto effective_cats = allowed_categories_for_whitelist(cats, subcategories_by_category);
    if (effective_cats.empty()) {
        return build_whitelist_context();
    }

    std::string query = prompt_name;
    if (!prompt_path.empty()) {
        query += "\n";
        query += prompt_path;
    }

    std::vector<CategoryPair> candidates;
    candidates.reserve(kMaxLargeWhitelistPromptCandidates);
    const auto allowed_contains = [](const std::string& value, const std::vector<std::string>& allowed) {
        if (allowed.empty()) {
            return true;
        }
        const std::string normalized = to_lower_copy_str(value);
        return std::any_of(allowed.begin(), allowed.end(), [&normalized](const std::string& entry) {
            return to_lower_copy_str(entry) == normalized;
        });
    };
    const auto append_candidate = [&](std::string category, std::string subcategory) {
        category = Utils::sanitize_path_label(std::move(category));
        subcategory = Utils::sanitize_path_label(std::move(subcategory));
        if (category.empty() || !allowed_contains(category, effective_cats)) {
            return;
        }
        if (!subcategory.empty() &&
            !is_allowed_subcategory_for_category(category, subcategory, subs, subcategories_by_category)) {
            subcategory.clear();
        }
        const CategoryPair pair{category, subcategory};
        if (std::find(candidates.begin(), candidates.end(), pair) == candidates.end()) {
            candidates.push_back(pair);
        }
    };

    if (user_learning_store_ && user_learning_store_->is_open()) {
        for (const auto& candidate :
             user_learning_store_->retrieve_taxonomy_candidates(query, kMaxLargeWhitelistPromptCandidates * 2)) {
            append_candidate(candidate.category, candidate.subcategory);
            if (candidates.size() == kMaxLargeWhitelistPromptCandidates) {
                break;
            }
        }
    }

    if (candidates.size() < kMaxLargeWhitelistPromptCandidates) {
        for (const auto& category :
             rank_allowed_labels_for_query(effective_cats, query, kMaxLargeWhitelistPromptCandidates)) {
            append_candidate(category, {});
            if (candidates.size() == kMaxLargeWhitelistPromptCandidates) {
                break;
            }
        }
    }

    std::ostringstream oss;
    oss << LLMPrompt::kCategoryWhitelistHeader << kWhitelistInstructions;
    oss << "Selected whitelist is large; the following lists are a retrieved subset of its allowed labels.\n";
    if (!candidates.empty()) {
        oss << "Allowed main categories (retrieved subset; choose a suitable label or NO_MATCH):\n";
        const auto categories = unique_categories_from_pairs(candidates);
        for (std::size_t i = 0; i < categories.size(); ++i) {
            oss << (i + 1) << ") " << categories[i] << "\n";
        }
    } else {
        oss << "No allowed main-category candidates are available for this file. Reply NO_MATCH; "
               "the app will leave it unassigned for review.\n";
    }

    if (!subcategories_by_category.empty()) {
        const auto candidate_categories = unique_categories_from_pairs(candidates);
        if (!candidate_categories.empty()) {
            oss << "Allowed subcategories by main category:\n";
            for (const auto& category : candidate_categories) {
                const auto allowed = effective_subcategories_for_category(category,
                                                                          subs,
                                                                          subcategories_by_category);
                if (allowed.empty()) {
                    oss << "- " << category
                        << ": any concise descriptive label\n";
                } else {
                    oss << "- " << category << ": " << join_label_list(allowed) << "\n";
                }
            }
        }
    } else if (!subs.empty()) {
        const auto ranked_subs = rank_allowed_labels_for_query(subs, query, kMaxLargeWhitelistPromptCandidates);
        if (!ranked_subs.empty()) {
            oss << "Allowed subcategories (retrieved subset):\n";
            for (std::size_t i = 0; i < ranked_subs.size(); ++i) {
                oss << (i + 1) << ") " << ranked_subs[i] << "\n";
            }
        } else {
            oss << "No allowed subcategory candidates are available for this file. Reply NO_MATCH.\n";
        }
    } else {
        oss << "Allowed subcategories: any concise descriptive label.";
    }

    bool examples = false;
    for (const auto& candidate : candidates) {
        if (candidate.second.empty()) continue;
        if (!examples) oss << "\nPermitted example pairs (optional clues; obey the allowed lists):\n";
        oss << "- " << candidate.first << " : " << candidate.second << "\n";
        examples = true;
    }
    return oss.str();
}

std::string CategorizationService::build_learned_candidate_context(const std::string& prompt_name,
                                                                   const std::string& prompt_path,
                                                                   FileType file_type) const
{
    if (!user_learning_store_ || !user_learning_store_->is_open()) {
        return std::string();
    }

    const bool prefer_stable_taxonomy = settings.get_use_consistency_hints();
    std::string query = prompt_name;
    if (!prompt_path.empty()) {
        query += "\n";
        query += prompt_path;
    }

    const auto candidates = user_learning_store_->retrieve_taxonomy_candidates(query, 5);
    std::ostringstream oss;
    const auto family_selection =
        (settings.get_effective_use_whitelist() || !prefer_stable_taxonomy)
            ? FileCategoryPolicy::MainCategorySelection{}
            : FileCategoryPolicy::determine_main_category_selection(prompt_name, file_type);
    const auto whitelist_subcategories_by_category = settings.get_allowed_subcategories_by_category();
    const auto whitelist_categories =
        allowed_categories_for_whitelist(settings.get_allowed_categories(), whitelist_subcategories_by_category);
    const auto normalize_candidate_for_prompt = [&](std::string category, std::string subcategory) {
        std::tie(category, subcategory) = normalize_image_category_labels(prompt_name,
                                                                          file_type,
                                                                          category,
                                                                          subcategory,
                                                                          settings.get_effective_use_whitelist(),
                                                                          whitelist_categories,
                                                                          prefer_stable_taxonomy);
        std::tie(category, subcategory) = normalize_document_category_labels(prompt_name,
                                                                             file_type,
                                                                             category,
                                                                             subcategory,
                                                                             settings.get_effective_use_whitelist(),
                                                                             prefer_stable_taxonomy);
        std::tie(category, subcategory) = normalize_artifact_category_labels(prompt_name,
                                                                             file_type,
                                                                             category,
                                                                             subcategory,
                                                                             settings.get_effective_use_whitelist());
        return CategoryPair{std::move(category), std::move(subcategory)};
    };

    std::size_t emitted = 0;
    for (const auto& candidate : candidates) {
        if (is_whitelist_learning_source(candidate.source)) {
            continue;
        }
        if (candidate.score < kMinimumLearnedPreferenceScore) {
            continue;
        }
        auto [normalized_category, normalized_subcategory] =
            normalize_candidate_for_prompt(candidate.category, candidate.subcategory);
        if (!match_whitelist_labels(normalized_category, normalized_subcategory, settings)) continue;
        if (!family_selection.categories.empty() &&
            !is_allowed(normalized_category, family_selection.categories)) {
            continue;
        }
        if (emitted == 0) {
            oss << "User-learned category candidates from approved behavior:\n";
        }
        oss << (emitted + 1) << ") " << normalized_category;
        if (!normalized_subcategory.empty()) {
            oss << " : " << normalized_subcategory;
        } else {
            oss << " : choose a specific relevant subcategory";
        }
        oss << "\n";
        ++emitted;
    }

    if (emitted == 0) {
        return std::string();
    }

    oss << "Prefer these examples when they fit, subject to the allowed labels. ";
    if (settings.get_effective_use_whitelist() && whitelist_constraint_count(settings.get_allowed_categories(),
            settings.get_allowed_subcategories(), settings.get_allowed_subcategories_by_category()) > 0) {
        oss << "If none fits, use another permitted pair or reply NO_MATCH.";
    } else {
        oss << "If none fits, choose another concise category and subcategory that describe the file.";
    }
    return oss.str();
}

DatabaseManager::ResolvedCategory CategorizationService::prefer_learned_candidate_for_generic_result(
    const DatabaseManager::ResolvedCategory& resolved,
    const std::string& prompt_name,
    const std::string& prompt_path,
    FileType file_type) const
{
    // The model already compared the filtered examples with the explicit allowed labels.
    if (settings.get_effective_use_whitelist()) return resolved;
    if (!user_learning_store_ || !user_learning_store_->is_open()) {
        return resolved;
    }

    const bool prefer_stable_taxonomy = settings.get_use_consistency_hints();
    std::string query = prompt_name;
    if (!prompt_path.empty()) {
        query += "\n";
        query += prompt_path;
    }

    const auto candidates = user_learning_store_->retrieve_taxonomy_candidates(query, 1);
    if (candidates.empty() ||
        is_whitelist_learning_source(candidates.front().source) ||
        candidates.front().score < kMinimumLearnedPreferenceScore) {
        return resolved;
    }

    auto candidate = candidates.front();
    const auto allowed_subcategories_by_category = settings.get_allowed_subcategories_by_category();
    const auto allowed_categories =
        allowed_categories_for_whitelist(settings.get_allowed_categories(), allowed_subcategories_by_category);
    std::tie(candidate.category, candidate.subcategory) = normalize_image_category_labels(prompt_name,
                                                                                          file_type,
                                                                                          candidate.category,
                                                                                          candidate.subcategory,
                                                                                          settings.get_effective_use_whitelist(),
                                                                                          allowed_categories,
                                                                                          prefer_stable_taxonomy);
    std::tie(candidate.category, candidate.subcategory) = normalize_document_category_labels(prompt_name,
                                                                                             file_type,
                                                                                             candidate.category,
                                                                                             candidate.subcategory,
                                                                                             settings.get_effective_use_whitelist(),
                                                                                             prefer_stable_taxonomy);
    std::tie(candidate.category, candidate.subcategory) = normalize_artifact_category_labels(prompt_name,
                                                                                             file_type,
                                                                                             candidate.category,
                                                                                             candidate.subcategory,
                                                                                             settings.get_effective_use_whitelist());
    const auto allowed_subcategories = settings.get_allowed_subcategories();
    if (!settings.get_effective_use_whitelist() && prefer_stable_taxonomy) {
        const auto family_selection =
            FileCategoryPolicy::determine_main_category_selection(prompt_name, file_type);
        if (!family_selection.categories.empty() &&
            !is_allowed(candidate.category, family_selection.categories)) {
            return resolved;
        }
    }
    if (settings.get_effective_use_whitelist() && !is_allowed(candidate.category, allowed_categories)) {
        return resolved;
    }
    if (settings.get_effective_use_whitelist() &&
        !candidate.subcategory.empty() &&
        !is_allowed_subcategory_for_category(candidate.category,
                                             candidate.subcategory,
                                             allowed_subcategories,
                                             allowed_subcategories_by_category)) {
        return resolved;
    }

    const bool generic_category = is_low_information_label(resolved.category);
    const bool same_category = to_lower_copy_str(resolved.category) ==
                               to_lower_copy_str(candidate.category);
    const bool generic_subcategory =
        is_low_information_label(resolved.subcategory) ||
        to_lower_copy_str(resolved.category) == to_lower_copy_str(resolved.subcategory);
    if (!generic_category && !(same_category && generic_subcategory)) {
        return resolved;
    }

    std::string learned_subcategory = candidate.subcategory;
    if (learned_subcategory.empty()) {
        learned_subcategory = resolved.subcategory.empty() ? "General" : resolved.subcategory;
    }
    if (to_lower_copy_str(candidate.category) == to_lower_copy_str(learned_subcategory)) {
        learned_subcategory = "General";
    }

    auto learned = db_manager.resolve_category(candidate.category, learned_subcategory);
    if (core_logger) {
        core_logger->info("Preferred learned category '{}'/'{}' over generic result '{}'/'{}'",
                          learned.category,
                          learned.subcategory,
                          resolved.category,
                          resolved.subcategory);
    }
    return learned;
}

std::string CategorizationService::build_category_language_context() const
{
    const CategoryLanguage lang = settings.get_category_language();
    const std::string name = categoryLanguageDisplay(lang);
    return fmt::format(
        "Write unrestricted category and subcategory labels in English. "
        "Copy any provided allowed labels literally, preserving their language, proper nouns and identifiers. "
        "The app handles {} display translations separately from the allowed-list identities.",
        name);
}

std::string CategorizationService::whitelist_cache_policy() const
{
    const auto context = build_whitelist_context() + (settings.get_use_consistency_hints() ? "consistent" : "refined");
    return "literal-whitelist-v1:" + QCryptographicHash::hash(QByteArray::fromStdString(context),
        QCryptographicHash::Sha256).toHex().toStdString();
}

std::optional<DatabaseManager::ResolvedCategory> CategorizationService::try_cached_categorization(
    const std::string& item_name,
    const std::string& current_path,
    const std::string& categorization_path,
    const std::string& dir_path,
    FileType file_type,
    const ProgressCallback& progress_callback) const
{
    const auto cached = db_manager.get_categorized_file(dir_path, item_name, file_type);
    if (!cached) {
        return std::nullopt;
    }
    if (settings.get_effective_use_whitelist() &&
        db_manager.get_categorization_policy(dir_path, item_name, file_type) != whitelist_cache_policy()) {
        return std::nullopt;
    }

    const std::string sanitized_category = Utils::sanitize_path_label(cached->category);
    const std::string sanitized_subcategory = Utils::sanitize_path_label(cached->subcategory);
    if (sanitized_category.empty() || sanitized_subcategory.empty()) {
        if (core_logger) {
            core_logger->warn("Ignoring cached categorization with empty values for '{}'", item_name);
        }
        return std::nullopt;
    }
    const auto validation = CategorizationResponseParser::validate_labels(sanitized_category,
                                                                          sanitized_subcategory);
    if (!validation.valid) {
        if (core_logger) {
            core_logger->warn("Ignoring cached categorization for '{}' due to validation error: {} (cat='{}', sub='{}')",
                              item_name,
                              validation.error,
                              sanitized_category,
                              sanitized_subcategory);
        }
        return std::nullopt;
    }

    auto category = sanitized_category;
    auto subcategory = sanitized_subcategory;
    if (!match_whitelist_labels(category, subcategory, settings)) return std::nullopt;

    (void)item_name;
    (void)current_path;
    (void)categorization_path;
    (void)progress_callback;
    return settings.get_effective_use_whitelist()
        ? db_manager.resolve_literal_category(category, subcategory)
        : db_manager.resolve_category(category, subcategory);
}

std::vector<FolderStructurePluginProfile> CategorizationService::folder_structure_profiles() const
{
    if (!folder_structure_profile_provider_) {
        return {};
    }
    return folder_structure_profile_provider_();
}

DatabaseManager::ResolvedCategory CategorizationService::route_semantic_category_to_folder_tree(
    ILLMClient& llm,
    bool is_local_llm,
    const std::string& display_name,
    const std::string& display_path,
    const std::string& dir_path,
    const std::string& prompt_name,
    const std::string& prompt_path,
    FileType file_type,
    const DatabaseManager::ResolvedCategory& semantic,
    const ProgressCallback& progress_callback,
    const RemoteThrottleCallback& remote_throttle_callback,
    FolderTreeRoutingPlan& routing_plan) const
{
    const bool allow_new = settings.get_suggest_new_folders();
    const std::string analysis_root =
        settings.get_sort_folder().empty() ? dir_path : settings.get_sort_folder();
    const std::string destination_root =
        settings.get_effective_destination_folder(analysis_root);
    const auto catalog = FolderTreeCatalog::Catalog::scan(Utils::utf8_to_path(destination_root));
    const auto planning_catalog = allow_new ? routing_plan.planning_catalog(destination_root, catalog) : catalog;
    const std::string fingerprint = catalog.fingerprint();
    const std::string semantic_target =
        FolderTreeCatalog::semantic_target_path(semantic.category, semantic.subcategory);
    const auto best_existing =
        FolderTreeCatalog::best_semantic_match(catalog, semantic.category, semantic.subcategory);
    const auto plugin_profiles = folder_structure_profiles();
    const auto structure_profile = FolderStructurePattern::infer_profile(catalog, plugin_profiles);

    auto reuse_pending_proposal = [&](FolderTreeCatalog::Selection selection) {
        if (!allow_new || !selection.suggested_new) {
            return selection;
        }
        const auto equivalent = routing_plan.find_equivalent_proposal(
            destination_root, selection.relative_path, structure_profile.has_recognized_conventions);
        if (!equivalent) {
            return selection;
        }
        const auto reused = FolderTreeCatalog::resolve_target_path(*equivalent, catalog, true);
        if (reused && reused->relative_path != selection.relative_path && core_logger) {
            core_logger->info("Reusing proposed folder '{}' instead of '{}' for '{}'",
                              reused->relative_path, selection.relative_path, display_name);
        }
        return reused.value_or(selection);
    };

    auto attach_selection = [&](const FolderTreeCatalog::Selection& selection) {
        if (selection.suggested_new) {
            routing_plan.reserve(destination_root, selection.relative_path);
        }
        auto routed = semantic_for_selected_folder(db_manager, semantic, selection);
        routed.target_folder_relative_path = selection.relative_path;
        routed.folder_tree_routing_explanation = FolderTreeRoutingExplanation::build({
            routed.category,
            routed.subcategory,
            FolderTreeCatalog::semantic_target_path(routed.category, routed.subcategory),
            selection,
            best_existing,
            structure_profile
        });
        routed.folder_tree_mode = true;
        routed.target_folder_suggested_new = selection.suggested_new;
        routed.target_folder_exists = selection.exists;
        routed.folder_tree_allow_new_folders = allow_new;
        return routed;
    };

    auto persist_route = [&](const FolderTreeCatalog::Selection& selection) {
        DatabaseManager::FolderTreeRoutingRecord record;
        record.destination_root = destination_root;
        record.tree_fingerprint = fingerprint;
        record.allow_new_folders = allow_new;
        record.semantic_category = semantic.category;
        record.semantic_subcategory = semantic.subcategory;
        record.semantic_target_folder = semantic_target;
        if (best_existing) {
            record.best_existing_folder = best_existing->entry.relative_path;
            record.best_existing_score = best_existing->score;
        }
        record.target_folder_relative_path = selection.relative_path;
        record.target_folder_suggested_new = selection.suggested_new;
        record.target_folder_exists = selection.exists;
        db_manager.insert_or_update_folder_tree_routing(display_name,
                                                        file_type_cache_label(file_type),
                                                        dir_path,
                                                        record);
    };

    auto validate_proposal = [&](FolderTreeCatalog::Selection selection)
        -> std::optional<FolderTreeCatalog::Selection> {
        const FolderTreeProposalContext prop_ctx{
            destination_root, planning_catalog, catalog, structure_profile,
            routing_plan, allow_new, core_logger, display_name};
        return validate_folder_tree_proposal(prop_ctx, std::move(selection));
    };

    if (auto cached = db_manager.get_folder_tree_routing(display_name,
                                                         file_type,
                                                         dir_path,
                                                         destination_root,
                                                         fingerprint,
                                                         allow_new,
                                                         semantic.category,
                                                         semantic.subcategory)) {
        if (auto selection = FolderTreeCatalog::resolve_target_path(cached->target_folder_relative_path,
                                                                    catalog,
                                                                    allow_new)) {
            if (const auto selected = validate_proposal(*selection)) {
                persist_route(*selected);
                auto routed = attach_selection(*selected);
                emit_progress_message(progress_callback, "ROUTE-CACHE", display_name, routed, display_path, prompt_path);
                return routed;
            }
        }
    }

    std::optional<FolderTreeCatalog::Selection> selection;

    try {
        selection = FolderTreeLLMRouter::select(planning_catalog, allow_new,
            semantic.category, semantic.subcategory, plugin_profiles,
            [&](const std::string& context, const LLMResponseConstraint& constraint) {
                if (!is_local_llm &&
                    (!ensure_remote_credentials_for_request(display_name, progress_callback) ||
                     (remote_throttle_callback && !remote_throttle_callback(display_name)))) {
                    throw std::runtime_error("Folder routing request was not authorized");
                }
                return run_llm_with_timeout(llm, prompt_name, prompt_path, file_type, is_local_llm,
                                            context, &constraint);
            }, [&](FolderTreeCatalog::Selection candidate) -> std::optional<FolderTreeCatalog::Selection> {
                // Planning entries include uncreated proposals; validate physical flags and numbering before retry ends.
                const auto physical = FolderTreeCatalog::resolve_target_path(candidate.relative_path, catalog, allow_new);
                return physical ? validate_proposal(*physical) : std::nullopt;
            });
    } catch (const std::exception& ex) {
        if (core_logger) {
            core_logger->warn("Folder-tree routing LLM failed for '{}': {}", display_name, ex.what());
        }
    }
    if (!selection) {
        if (progress_callback) {
            progress_callback(fmt::format("[LLM-ERROR] {} (no valid target folder)", display_name));
        }
        return DatabaseManager::ResolvedCategory{-1, "", ""};
    }

    *selection = reuse_pending_proposal(*selection);
    persist_route(*selection);
    auto routed = attach_selection(*selection);
    emit_progress_message(progress_callback, "ROUTE", display_name, routed, display_path, prompt_path);
    return routed;
}

bool CategorizationService::ensure_remote_credentials_for_request(
    const std::string& item_name,
    const ProgressCallback& progress_callback) const
{
    if (!is_remote_choice(settings.get_llm_choice())) {
        return true;
    }

    const LLMChoice choice = settings.get_llm_choice();
    if (choice == LLMChoice::Remote_Custom) {
        const auto id = settings.get_active_custom_api_id();
        const CustomApiEndpoint endpoint = settings.find_custom_api_endpoint(id);
        if (is_valid_custom_api_endpoint(endpoint)) {
            return true;
        }
        const std::string err_msg = fmt::format("[REMOTE] {} (missing custom API settings)", item_name);
        if (progress_callback) {
            progress_callback(err_msg);
        }
        if (core_logger) {
            core_logger->error("{}", err_msg);
        }
        return false;
    }

    const bool has_key = (choice == LLMChoice::Remote_OpenAI)
        ? !settings.get_openai_api_key().empty()
        : !settings.get_gemini_api_key().empty();
    if (has_key) {
        return true;
    }

    const std::string provider = choice == LLMChoice::Remote_OpenAI ? "OpenAI" : "Gemini";
    const std::string err_msg = fmt::format("[REMOTE] {} (missing {} API key)", item_name, provider);
    if (progress_callback) {
        progress_callback(err_msg);
    }
    if (core_logger) {
        core_logger->error("{}", err_msg);
    }
    return false;
}

DatabaseManager::ResolvedCategory CategorizationService::categorize_via_llm(
    ILLMClient& llm,
    bool is_local_llm,
    const std::string& display_name,
    const std::string& display_path,
    const std::string& prompt_name,
    const std::string& prompt_path,
    FileType file_type,
    const ProgressCallback& progress_callback,
    const std::string& consistency_context) const
{
    try {
        const std::string category_subcategory =
            run_llm_with_timeout(llm, prompt_name, prompt_path, file_type, is_local_llm, consistency_context);
        const auto apply_learned = [&](const DatabaseManager::ResolvedCategory& candidate) {
            return prefer_learned_candidate_for_generic_result(
                candidate, prompt_name, prompt_path, file_type);
        };
        const LlmResponseValidationContext ctx{
            display_name, prompt_name, file_type,
            settings, db_manager, core_logger, progress_callback, apply_learned};
        auto resolved = normalize_and_validate_llm_response(ctx, category_subcategory);
        if (resolved.taxonomy_id == -1) {
            return resolved;
        }
        const auto display_resolved = localize_resolved_category(llm, resolved);
        emit_progress_message(progress_callback, "AI", display_name, display_resolved, display_path, prompt_path);
        return resolved;
    } catch (const std::exception& ex) {
        const std::string err_msg = fmt::format("[LLM-ERROR] {} ({})", display_name, ex.what());
        if (progress_callback) {
            progress_callback(err_msg);
        }
        if (core_logger) {
            core_logger->error("LLM error while categorizing '{}': {}", display_name, ex.what());
        }
        throw;
    }
}

void CategorizationService::emit_progress_message(const ProgressCallback& progress_callback,
                                                  std::string_view source,
                                                  const std::string& item_name,
                                                  const DatabaseManager::ResolvedCategory& resolved,
                                                  const std::string& current_path,
                                                  const std::string& categorization_path) const
{
    if (!progress_callback) {
        return;
    }
    if (resolved.folder_tree_mode) {
        const std::string current_path_display = current_path.empty() ? "-" : current_path;
        const std::string target =
            resolved.target_folder_relative_path.empty() ? "-" : resolved.target_folder_relative_path;
        progress_callback(fmt::format(
            "[{}] {}\n"
            "    Target folder       : {}\n"
            "    New folder          : {}\n"
            "    Current Path        : {}{}",
            source,
            item_name,
            target,
            resolved.target_folder_suggested_new ? "yes" : "no",
            current_path_display,
            resolved.folder_tree_routing_explanation.empty()
                ? ""
                : fmt::format("\n    Why                : {}",
                              resolved.folder_tree_routing_explanation)));
        return;
    }
    const std::string sub = resolved.subcategory.empty() ? "-" : resolved.subcategory;
    const std::string current_path_display = current_path.empty() ? "-" : current_path;
    const std::string categorization_path_display =
        categorization_path.empty() ? current_path_display : first_line_copy(categorization_path);

    progress_callback(fmt::format(
        "[{}] {}\n"
        "    Category            : {}\n"
        "    Subcat              : {}\n"
        "    Current Path        : {}\n"
        "    Categorization Path : {}",
        source, item_name, resolved.category, sub, current_path_display, categorization_path_display));
}

DatabaseManager::ResolvedCategory CategorizationService::categorize_with_cache(
    ILLMClient& llm,
    bool is_local_llm,
    const std::string& display_name,
    const std::string& display_path,
    const std::string& dir_path,
    const std::string& prompt_name,
    const std::string& prompt_path,
    FileType file_type,
    const ProgressCallback& progress_callback,
    const std::string& consistency_context,
    const RemoteThrottleCallback& remote_throttle_callback,
    FolderTreeRoutingPlan& routing_plan) const
{
    const bool folder_tree_sorting = settings.get_sorting_mode() == SortingMode::ExistingFolderTree;
    if (auto cached = try_cached_categorization(display_name,
                                                display_path,
                                                prompt_path,
                                                dir_path,
                                                file_type,
                                                progress_callback)) {
        const auto display_resolved = localize_resolved_category(llm, *cached);
        emit_progress_message(progress_callback, "CACHE", display_name, display_resolved, display_path, prompt_path);
        if (folder_tree_sorting) {
            return route_semantic_category_to_folder_tree(llm,
                                                          is_local_llm,
                                                          display_name,
                                                          display_path,
                                                          dir_path,
                                                          prompt_name,
                                                          prompt_path,
                                                          file_type,
                                                          *cached,
                                                          progress_callback,
                                                          remote_throttle_callback,
                                                          routing_plan);
        }
        return *cached;
    }

    if (!is_local_llm && !ensure_remote_credentials_for_request(display_name, progress_callback)) {
        return DatabaseManager::ResolvedCategory{-1, "", ""};
    }

    if (!is_local_llm && remote_throttle_callback && !remote_throttle_callback(display_name)) {
        return DatabaseManager::ResolvedCategory{-1, "", ""};
    }

    auto semantic = categorize_via_llm(llm,
                                       is_local_llm,
                                       display_name,
                                       display_path,
                                       prompt_name,
                                       prompt_path,
                                       file_type,
                                       progress_callback,
                                       consistency_context);
    if (folder_tree_sorting) {
        return route_semantic_category_to_folder_tree(llm,
                                                      is_local_llm,
                                                      display_name,
                                                      display_path,
                                                      dir_path,
                                                      prompt_name,
                                                      prompt_path,
                                                      file_type,
                                                      semantic,
                                                      progress_callback,
                                                      remote_throttle_callback,
                                                      routing_plan);
    }
    return semantic;
}

std::optional<CategorizedFile> CategorizationService::categorize_single_entry(
    ILLMClient& llm,
    bool is_local_llm,
    const FileEntry& entry,
    const std::optional<PromptOverride>& prompt_override,
    const std::string& suggested_name,
    std::atomic<bool>& stop_flag,
    const ProgressCallback& progress_callback,
    const RecategorizationCallback& recategorization_callback,
    SessionHistoryMap& session_history,
    const RemoteThrottleCallback& remote_throttle_callback,
    FolderTreeRoutingPlan& routing_plan) const
{
    const std::filesystem::path entry_path = Utils::utf8_to_path(entry.full_path);
    const std::string dir_path = Utils::path_to_utf8(entry_path.parent_path());
    const std::string display_path = Utils::abbreviate_user_path(entry.full_path);
    const std::string prompt_name = prompt_override ? prompt_override->name : entry.file_name;
    const std::string prompt_path = prompt_override ? prompt_override->path : entry.full_path;
    const auto base_prompt_path = extract_base_prompt_path(prompt_path);
    const std::string prompt_path_display = Utils::abbreviate_user_path(base_prompt_path) +
                                          prompt_path.substr(base_prompt_path.size());
    const bool use_consistency_hints = settings.get_use_consistency_hints();
    const bool rich_image_context = has_image_description_context(prompt_path);
    const std::string extension = extract_extension(entry.file_name);
    const std::string signature = make_file_signature(entry.type, extension);
    std::string hint_block;
    if (use_consistency_hints && !rich_image_context) {
        const auto hints = collect_consistency_hints(signature, session_history, extension, entry.type);
        hint_block = format_hint_block(hints);
    }
    const std::string combined_context = build_combined_context(hint_block,
                                                                prompt_name,
                                                                prompt_name + "\n" + extract_learning_context_text(prompt_path),
                                                                entry.type);

    DatabaseManager::ResolvedCategory resolved;
    bool retried_after_backoff = false;
    while (true) {
        try {
            resolved = run_categorization_with_cache(llm,
                                                     is_local_llm,
                                                     entry,
                                                     display_path,
                                                     dir_path,
                                                     prompt_name,
                                                      prompt_path_display,
                                                      progress_callback,
                                                      combined_context,
                                                      remote_throttle_callback,
                                                      routing_plan);
            break;
        } catch (const BackoffError& backoff) {
            if (!wait_for_backoff(backoff.retry_after_seconds(), entry.file_name,
                                  stop_flag, progress_callback, core_logger)) {
                return std::nullopt;
            }
            if (retried_after_backoff) {
                throw;
            }
            retried_after_backoff = true;
        }
    }

    if (auto retry = handle_empty_result(entry,
                                         dir_path,
                                         resolved,
                                         use_consistency_hints,
                                         is_local_llm,
                                         recategorization_callback)) {
        return retry;
    }

    // An unassigned review row must not become a cached categorization or a learned hint.
    if (resolved.taxonomy_id != -1 && !resolved.category.empty() && !resolved.subcategory.empty()) {
        update_storage_with_result(entry,
                                   dir_path,
                                   resolved,
                                   use_consistency_hints,
                                   suggested_name,
                                   session_history);
    }

    const auto display_resolved = db_manager.localize_category(resolved, settings.get_category_language());
    CategorizedFile result{dir_path, entry.file_name, entry.type,
                           display_resolved.category, display_resolved.subcategory, resolved.taxonomy_id};
    result.used_consistency_hints = use_consistency_hints;
    result.suggested_name = suggested_name;
    result.canonical_category = resolved.category;
    result.canonical_subcategory = resolved.subcategory;
    result.learning_context = extract_learning_context_text(prompt_path);
    result.target_folder_relative_path = resolved.target_folder_relative_path;
    result.folder_tree_routing_explanation = resolved.folder_tree_routing_explanation;
    result.folder_tree_mode = resolved.folder_tree_mode;
    result.target_folder_suggested_new = resolved.target_folder_suggested_new;
    result.target_folder_exists = resolved.target_folder_exists;
    result.folder_tree_allow_new_folders = resolved.folder_tree_allow_new_folders;
    return result;
}

std::string CategorizationService::build_combined_context(const std::string& hint_block,
                                                          const std::string& prompt_name,
                                                          const std::string& prompt_path,
                                                          FileType file_type) const
{
    std::string combined_context;
    const bool prefer_stable_taxonomy = settings.get_use_consistency_hints();
    const auto allowed_categories = settings.get_allowed_categories();
    const auto allowed_subcategories = settings.get_allowed_subcategories();
    const auto allowed_subcategories_by_category = settings.get_allowed_subcategories_by_category();
    const bool image_context = is_image_prompt_context(prompt_name, file_type);
    const bool document_context = is_document_prompt_context(prompt_name, file_type);
    const bool use_specialized_prompt_context = image_context || document_context;
    const bool large_whitelist =
        settings.get_effective_use_whitelist() &&
        whitelist_constraint_count(allowed_categories,
                                   allowed_subcategories,
                                   allowed_subcategories_by_category) > kLargeWhitelistPromptThreshold;
    std::string sorting_style_block;
    const std::string whitelist_block = settings.get_effective_use_whitelist()
        ? build_whitelist_context_for_prompt(prompt_name, prompt_path)
        : std::string();
    const std::string learned_candidate_block = (!use_specialized_prompt_context || large_whitelist)
        ? std::string()
        : build_learned_candidate_context(prompt_name, prompt_path, file_type);
    const std::string language_block = build_category_language_context();
    const std::string family_candidate_block = (use_specialized_prompt_context && prefer_stable_taxonomy)
        ? build_main_category_candidate_context(prompt_name, file_type)
        : std::string();
    const bool rich_image_context =
        image_context && has_image_description_context(prompt_path);
    std::string image_block;
    std::string document_block;

    if (use_specialized_prompt_context) {
        std::ostringstream style_guidance;
        style_guidance << (prefer_stable_taxonomy ? kConsistentSortingStyleMarker
                                                  : kRefinedSortingStyleMarker)
                       << "\n";
        if (settings.get_effective_use_whitelist()) {
            style_guidance << "- Apply this sorting style only to unrestricted labels; copy allowed labels literally.\n";
        } else if (prefer_stable_taxonomy) {
            style_guidance
                << "- Favor stable, filesystem-oriented main categories when they fit.\n"
                << "- Keep similar files aligned to the same broad taxonomy when the evidence is close.\n";
        } else {
            style_guidance
                << "- Favor the most semantically accurate category and subcategory pair for this specific item.\n";
            if (document_context) {
                style_guidance
                    << "- You may use a topic-specific main category instead of forcing the file into Documents, Presentations, Spreadsheets, Data Exports, or Configs when a more precise main category is clearly better.\n";
            }
            if (image_context) {
                style_guidance
                    << "- You may use a content-specific main category instead of forcing the file into Images when that clearly improves organization, but avoid artifact families like Software or Operating Systems for ordinary screenshots and photos.\n";
            }
        }
        sorting_style_block = style_guidance.str();
    }

    if (image_context && !settings.get_effective_use_whitelist()) {
        std::ostringstream image_guidance;
        image_guidance
            << "Image categorization guidance:\n"
            << "- Categorize the subject matter shown in the image, not merely the file format.\n";

        if (prefer_stable_taxonomy) {
            image_guidance
                << "- Keep the main category stable and filesystem-oriented.\n"
                << "- Always use Images as the main category, and put the depicted subject, scene, or on-screen content in the subcategory.\n";
        } else {
            image_guidance
                << "- Use Images as the main category when media-type grouping is the best fit, but you may choose a more semantically specific main category when that clearly improves organization.\n"
                << "- Put the depicted subject, scene, or on-screen content in the subcategory when that creates the clearest folder label.\n";
        }

        image_guidance
            << "- Keep the subcategory concise and leaf-like: prefer labels such as Pets, Small Mammals, Wildlife, Landscapes, or Dashboard Interfaces, and do not prefix them with Images.\n"
            << "- Treat screenshots, webpage captures, dashboards, forms, mockups, and app interfaces as images depicting content.\n"
            << "- Do not classify a PNG/JPG/WebP screenshot as Software, Operating Systems, Installers, Databases, or similar artifact categories unless the file itself is actually such an artifact.\n"
            << "- Use the filename and extension as supporting clues.\n";

        if (rich_image_context) {
            image_guidance
                << "- Use the image description as the primary evidence when it is available.\n";
        }

        if (is_screenshot_like_image_context(prompt_name, prompt_path)) {
            image_guidance
                << "- For UI-like screenshots, prefer labels that describe what is on screen over generic software or operating-system buckets.\n"
                << "- A screenshot of software is usually not the installer, package, ISO, or operating system itself.\n";
        }

        image_block = image_guidance.str();
    }

    if (document_context && !settings.get_effective_use_whitelist()) {
        std::ostringstream document_guidance;
        document_guidance
            << "Document categorization guidance:\n"
            << "- Categorize the document by its subject matter and content, not merely by its file extension or the application that may have created it.\n"
            << "- Use any provided document summary as the primary evidence when available, and use the filename and extension only as supporting clues.\n";

        if (prefer_stable_taxonomy) {
            document_guidance
                << "- Keep the main category stable and filesystem-oriented.\n"
                << "- Prefer one of these main categories when it clearly fits: Documents, Presentations, Spreadsheets, Data Exports, Configs.\n"
                << "- Default to Documents for ordinary PDFs, word-processing files, notes, manuals, letters, brochures, certificates, policies, reports, and articles.\n"
                << "- Use Presentations only for slide decks, Spreadsheets only for workbook-like tabular files, Data Exports only for export-style tabular data files, and Configs only for configuration files.\n"
                << "- Keep the subcategory concise and leaf-like: prefer labels such as PCI DSS, Financial Documents, Camera Guides, or Vendor Services, and do not prefix them with Documents.\n"
                << "- Put the specific topic or subject matter in the subcategory instead of inventing a topical main category like Security, Marketing, or Computing.\n";
        } else {
            document_guidance
                << "- Use the most semantically accurate main category and subcategory pair for the document.\n"
                << "- Broad filesystem buckets like Documents, Presentations, Spreadsheets, Data Exports, and Configs remain valid when they are the best fit, but do not force every file into them.\n"
                << "- If a more topic-specific main category such as Finance, Security, Marketing, Legal, Research, or Manuals is clearly better, use it.\n"
                << "- Keep the subcategory concise and leaf-like: prefer labels such as PCI DSS, Financial Documents, Camera Guides, or Vendor Services, and avoid simply repeating the main category.\n";
        }

        document_block = document_guidance.str();
    }

    if (!language_block.empty()) {
        combined_context += language_block;
    }
    if (!sorting_style_block.empty()) {
        if (!combined_context.empty()) {
            combined_context += "\n\n";
        }
        combined_context += sorting_style_block;
    }
    if (!image_block.empty()) {
        if (!combined_context.empty()) {
            combined_context += "\n\n";
        }
        combined_context += image_block;
    }
    if (!document_block.empty()) {
        if (!combined_context.empty()) {
            combined_context += "\n\n";
        }
        combined_context += document_block;
    }
    if (!family_candidate_block.empty()) {
        if (!combined_context.empty()) {
            combined_context += "\n\n";
        }
        combined_context += family_candidate_block;
    }
    if (settings.get_effective_use_whitelist() && !whitelist_block.empty()) {
        if (core_logger) {
            core_logger->debug("Applying category whitelist ({} cats, {} flat subs, {} mapped cats)",
                               allowed_categories.size(),
                               allowed_subcategories.size(),
                               allowed_subcategories_by_category.size());
        }
        if (!combined_context.empty()) {
            combined_context += "\n\n";
        }
        combined_context += whitelist_block;
    }
    if (!learned_candidate_block.empty()) {
        if (!combined_context.empty()) {
            combined_context += "\n\n";
        }
        combined_context += learned_candidate_block;
    }
    if (!hint_block.empty()) {
        if (!combined_context.empty()) {
            combined_context += "\n\n";
        }
        combined_context += hint_block;
    }
    return combined_context;
}

DatabaseManager::ResolvedCategory CategorizationService::localize_resolved_category(
    ILLMClient& llm,
    const DatabaseManager::ResolvedCategory& resolved) const
{
    const CategoryLanguage language = settings.get_category_language();
    if (language == CategoryLanguage::English || resolved.taxonomy_id <= 0) {
        return resolved;
    }

    if (!db_manager.get_category_translation(resolved.taxonomy_id, language)) {
        if (const auto translated = translate_resolved_category(llm, resolved)) {
            db_manager.upsert_category_translation(resolved.taxonomy_id,
                                                  language,
                                                  translated->category,
                                                  translated->subcategory);
        }
    }

    return db_manager.localize_category(resolved, language);
}

std::optional<DatabaseManager::ResolvedCategory> CategorizationService::translate_resolved_category(
    ILLMClient& llm,
    const DatabaseManager::ResolvedCategory& resolved) const
{
    const CategoryLanguage language = settings.get_category_language();
    if (language == CategoryLanguage::English || resolved.taxonomy_id <= 0 ||
        resolved.category.empty() || resolved.subcategory.empty()) {
        return std::nullopt;
    }

    const std::string language_name = categoryLanguageDisplay(language);
    const std::string prompt = fmt::format(
        "Translate the following taxonomy labels into {}.\n"
        "Return only JSON in this exact shape: {{\"category\":\"...\",\"subcategory\":\"...\"}}\n"
        "Rules:\n"
        "- Keep the meaning precise.\n"
        "- Translate descriptive words; preserve proper nouns, acronyms and identifiers.\n"
        "- No parentheses.\n"
        "- No explanations.\n"
        "- No trailing periods.\n"
        "- Preserve each label's meaning and level of detail; do not recategorize it.\n\n"
        "category: {}\n"
        "subcategory: {}",
        language_name,
        resolved.category,
        resolved.subcategory);

    try {
        const std::string response =
            llm.complete_prompt(prompt, kCategoryTranslationCompletionTokens);
        const auto translated = CategorizationResponseParser::parse_translated_category_response(response);
        if (!translated) {
            return std::nullopt;
        }

        DatabaseManager::ResolvedCategory translated_resolved{
            resolved.taxonomy_id,
            translated->first,
            translated->second
        };
        const auto validation =
            CategorizationResponseParser::validate_labels(translated_resolved.category,
                                                          translated_resolved.subcategory);
        if (!validation.valid) {
            if (core_logger) {
                core_logger->warn("Ignoring invalid translated category pair for taxonomy {}: {} (cat='{}', sub='{}')",
                                  resolved.taxonomy_id,
                                  validation.error,
                                  translated_resolved.category,
                                  translated_resolved.subcategory);
            }
            return std::nullopt;
        }
        return translated_resolved;
    } catch (const std::exception& ex) {
        if (core_logger) {
            core_logger->warn("Category translation failed for taxonomy {} to {}: {}",
                              resolved.taxonomy_id,
                              language_name,
                              ex.what());
        }
        return std::nullopt;
    }
}

DatabaseManager::ResolvedCategory CategorizationService::run_categorization_with_cache(
    ILLMClient& llm,
    bool is_local_llm,
    const FileEntry& entry,
    const std::string& display_path,
    const std::string& dir_path,
    const std::string& prompt_name,
    const std::string& prompt_path,
    const ProgressCallback& progress_callback,
    const std::string& combined_context,
    const RemoteThrottleCallback& remote_throttle_callback,
    FolderTreeRoutingPlan& routing_plan) const
{
    return categorize_with_cache(llm,
                                 is_local_llm,
                                 entry.file_name,
                                 display_path,
                                 dir_path,
                                 prompt_name,
                                 prompt_path,
                                 entry.type,
                                 progress_callback,
                                 combined_context,
                                 remote_throttle_callback,
                                 routing_plan);
}

std::optional<CategorizedFile> CategorizationService::handle_empty_result(
    const FileEntry& entry,
    const std::string& dir_path,
    const DatabaseManager::ResolvedCategory& resolved,
    bool used_consistency_hints,
    bool is_local_llm,
    const RecategorizationCallback& recategorization_callback) const
{
    const bool invalid = resolved.taxonomy_id == -1;
    if (!resolved.category.empty() && !resolved.subcategory.empty() && !invalid) {
        return std::nullopt;
    }

    const std::string reason = invalid
        ? "Categorization returned invalid category/subcategory and was skipped."
        : "Categorization returned no result.";

    if (core_logger) {
        core_logger->warn("{} for '{}'.", reason, entry.file_name);
    }

    db_manager.remove_file_categorization(dir_path, entry.file_name, entry.type);

    if (recategorization_callback) {
        CategorizedFile retry_entry{dir_path,
                                    entry.file_name,
                                    entry.type,
                                    resolved.category,
                                    resolved.subcategory,
                                    resolved.taxonomy_id};
        retry_entry.used_consistency_hints = used_consistency_hints;
        recategorization_callback(retry_entry, reason);
    }
    return std::nullopt;
}

void CategorizationService::update_storage_with_result(const FileEntry& entry,
                                                       const std::string& dir_path,
                                                       const DatabaseManager::ResolvedCategory& resolved,
                                                       bool used_consistency_hints,
                                                       const std::string& suggested_name,
                                                       SessionHistoryMap& session_history) const
{
    if (core_logger) {
        core_logger->info("Categorized '{}' as '{} / {}'.",
                          entry.file_name,
                          resolved.category,
                          resolved.subcategory.empty() ? "<none>" : resolved.subcategory);
    }

    const bool stored = db_manager.insert_or_update_file_with_categorization(
        entry.file_name,
        entry.type == FileType::File ? "F" : "D",
        dir_path,
        resolved,
        used_consistency_hints,
        suggested_name);
    if (stored && settings.get_effective_use_whitelist()) {
        db_manager.set_categorization_policy(dir_path, entry.file_name, entry.type, whitelist_cache_policy());
    }

    const std::string signature = make_file_signature(entry.type, extract_extension(entry.file_name));
    if (!signature.empty()) {
        record_session_assignment(session_history[signature], {resolved.category, resolved.subcategory});
    }
}

std::string CategorizationService::run_llm_with_timeout(
    ILLMClient& llm,
    const std::string& item_name,
    const std::string& item_path,
    FileType file_type,
    bool is_local_llm,
    const std::string& consistency_context,
    const LLMResponseConstraint* constraint) const
{
    const int timeout_seconds = resolve_llm_timeout(is_local_llm);

    const std::string evidence = extract_learning_context_text(item_path);
    // Source folders are storage/cache identity, not evidence about the item's subject.
    // Keep the filename for backend prompt specialization without exposing its parent path.
    const std::string request_path = item_name;
    const std::string request_context = LocalLLMPromptBuilder::build_request_context(evidence, consistency_context);
    const auto response_constraint = constraint ? std::optional(*constraint) : std::nullopt;
    return LLMRequestRunner::run(llm, [&llm, item_name, request_path, file_type, request_context, response_constraint] {
        if (response_constraint) {
            return llm.categorize_file_constrained(item_name, request_path, file_type, request_context,
                                                  *response_constraint);
        }
        return llm.categorize_file(item_name, request_path, file_type, request_context);
    }, std::chrono::seconds(timeout_seconds), core_logger);
}

int CategorizationService::resolve_llm_timeout(bool is_local_llm) const
{
    int timeout_seconds = is_local_llm ? 60 : 10;
    const char* timeout_env = std::getenv(is_local_llm ? kLocalTimeoutEnv : kRemoteTimeoutEnv);
    if (!is_local_llm && settings.get_llm_choice() == LLMChoice::Remote_Custom) {
        timeout_seconds = 60;
        timeout_env = std::getenv(kCustomTimeoutEnv);
    }
    if (!timeout_env || *timeout_env == '\0') {
        return timeout_seconds;
    }

    try {
        const int parsed = std::stoi(timeout_env);
        if (parsed > 0) {
            timeout_seconds = parsed;
        } else if (core_logger) {
            core_logger->warn("Ignoring non-positive LLM timeout '{}'", timeout_env);
        }
    } catch (const std::exception& ex) {
        if (core_logger) {
            core_logger->warn("Failed to parse LLM timeout '{}': {}", timeout_env, ex.what());
        }
    }

    if (core_logger) {
        core_logger->debug("Using {} LLM timeout of {} second(s)",
                           is_local_llm ? "local" : "remote",
                           timeout_seconds);
    }

    return timeout_seconds;
}

int CategorizationService::resolve_remote_requests_per_minute() const
{
    int requests_per_minute = settings.get_remote_requests_per_minute();
    const char* limit_env = std::getenv(kRemoteRequestsPerMinuteEnv);
    if (limit_env && *limit_env != '\0') {
        try {
            requests_per_minute = std::max(0, std::stoi(limit_env));
        } catch (const std::exception& ex) {
            if (core_logger) {
                core_logger->warn("Failed to parse remote request limit '{}': {}", limit_env, ex.what());
            }
        }
    }

    if (requests_per_minute > 0 && core_logger) {
        core_logger->debug("Using remote LLM request limit of {} request(s) per minute",
                           requests_per_minute);
    }
    return requests_per_minute;
}

std::vector<CategorizationService::CategoryPair> CategorizationService::collect_consistency_hints(
    const std::string& signature,
    const SessionHistoryMap& session_history,
    const std::string& extension,
    FileType file_type) const
{
    std::vector<CategoryPair> hints;
    if (signature.empty()) {
        return hints;
    }

    if (auto it = session_history.find(signature); it != session_history.end()) {
        for (const auto& entry : it->second) {
            if (append_unique_hint(hints, entry) && hints.size() == kMaxConsistencyHints) {
                return hints;
            }
        }
    }

    if (hints.size() < kMaxConsistencyHints) {
        const size_t remaining = kMaxConsistencyHints - hints.size();
        const auto db_hints = db_manager.get_recent_categories_for_extension(extension, file_type, remaining);
        for (const auto& entry : db_hints) {
            if (append_unique_hint(hints, entry) && hints.size() == kMaxConsistencyHints) {
                break;
            }
        }
    }

    return hints;
}

std::string CategorizationService::make_file_signature(FileType file_type, const std::string& extension)
{
    const std::string type_tag = (file_type == FileType::Directory) ? "DIR" : "FILE";
    const std::string normalized_extension = extension.empty() ? std::string("<none>") : extension;
    return type_tag + ":" + normalized_extension;
}

std::string CategorizationService::extract_extension(const std::string& file_name)
{
    const auto pos = file_name.find_last_of('.');
    if (pos == std::string::npos || pos + 1 >= file_name.size()) {
        return std::string();
    }
    std::string ext = file_name.substr(pos);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
        return static_cast<char>(TextEncoding::ascii_lower(ch));
    });
    return ext;
}

bool CategorizationService::append_unique_hint(std::vector<CategoryPair>& target, const CategoryPair& candidate)
{
    CategoryPair normalized{Utils::sanitize_path_label(candidate.first), Utils::sanitize_path_label(candidate.second)};
    if (normalized.first.empty()) {
        return false;
    }
    if (normalized.second.empty()) {
        normalized.second = normalized.first;
    }
    for (const auto& existing : target) {
        if (existing.first == normalized.first && existing.second == normalized.second) {
            return false;
        }
    }
    target.push_back(std::move(normalized));
    return true;
}

void CategorizationService::record_session_assignment(HintHistory& history, const CategoryPair& assignment)
{
    CategoryPair normalized{Utils::sanitize_path_label(assignment.first), Utils::sanitize_path_label(assignment.second)};
    if (normalized.first.empty()) {
        return;
    }
    if (normalized.second.empty()) {
        normalized.second = normalized.first;
    }

    history.erase(std::remove(history.begin(), history.end(), normalized), history.end());
    history.push_front(normalized);
    if (history.size() > kMaxConsistencyHints) {
        history.pop_back();
    }
}

std::string CategorizationService::format_hint_block(const std::vector<CategoryPair>& hints) const
{
    if (hints.empty()) {
        return std::string();
    }

    std::ostringstream oss;
    oss << "Recent assignments for similar items:\n";
    std::size_t emitted = 0;
    for (const auto& hint : hints) {
        auto category = hint.first;
        auto subcategory = hint.second.empty() ? hint.first : hint.second;
        if (!match_whitelist_labels(category, subcategory, settings)) continue;
        oss << "- " << category << " : " << subcategory << "\n";
        ++emitted;
    }
    if (emitted == 0) return {};
    oss << "Use these examples only when they fit and obey the allowed labels; otherwise choose another "
           "permitted pair or reply NO_MATCH.";
    return oss.str();
}

#ifdef AI_FILE_SORTER_TEST_BUILD
namespace TestHooks {

void set_categorization_sleep_probe(CategorizationSleepProbe probe)
{
    categorization_sleep_probe() = std::move(probe);
}

void reset_categorization_sleep_probe()
{
    categorization_sleep_probe() = CategorizationSleepProbe{};
}

} // namespace TestHooks
#endif
