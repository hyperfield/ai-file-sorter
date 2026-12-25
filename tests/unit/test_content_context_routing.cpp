#include "AnalysisCoordinator.hpp"
#include "ImageMetadataTestFixtures.hpp"
#include "ChatCompletionTestServer.hpp"
#include "VisualModelCatalog.hpp"
#include "ContentAnalysisUnavailable.hpp"
#include "CategorizationService.hpp"
#include "DatabaseManager.hpp"
#include "DocumentTextAnalyzer.hpp"
#include "FolderStructurePattern.hpp"
#include "FolderTreeRoutingPlan.hpp"
#include "FolderTreeSelectionContract.hpp"
#include "FolderPurposeMetadata.hpp"
#include "ILLMClient.hpp"
#include "JohnnyDecimalValidator.hpp"
#include "LocalFsProvider.hpp"
#include "PdfOcrTestFixtures.hpp"
#include "ResultsCoordinator.hpp"
#include "Settings.hpp"
#include "TestHelpers.hpp"
#include "Utils.hpp"

#include <atomic>
#include <QImage>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <limits>
#include <spdlog/sinks/null_sink.h>
#include <spdlog/spdlog.h>
#include <sqlite3.h>
#include <vector>

namespace {
struct Request {
    std::string name;
    std::string path;
    std::string context;
    std::string schema;
};

class RoutingLLM : public ILLMClient {
public:
    RoutingLLM(std::shared_ptr<std::vector<Request>> requests,
               std::function<std::string(const Request&)> respond,
               std::function<std::string()> complete = {},
               std::function<void(const std::string&)> observe_completion = {})
        : requests_(std::move(requests)), respond_(std::move(respond)), complete_(std::move(complete)),
          observe_completion_(std::move(observe_completion)) {}

    std::string categorize_file(const std::string& name, const std::string& path,
                                FileType, const std::string& context) override
    {
        requests_->push_back({name, path, context, {}});
        return respond_(requests_->back());
    }
    std::string categorize_file_constrained(const std::string& name, const std::string& path,
        FileType, const std::string& context, const LLMResponseConstraint& constraint) override
    {
        requests_->push_back({name, path, context, constraint.json_schema});
        return respond_(requests_->back());
    }
    std::string complete_prompt(const std::string& prompt, int) override
    {
        if (observe_completion_) observe_completion_(prompt);
        return complete_ ? complete_() : std::string();
    }
    void set_prompt_logging_enabled(bool) override {}

private:
    std::shared_ptr<std::vector<Request>> requests_;
    std::function<std::string(const Request&)> respond_;
    std::function<std::string()> complete_;
    std::function<void(const std::string&)> observe_completion_;
};

struct WorkflowResult {
    AnalysisRunResult result;
    std::vector<CategorizedFile> review;
};

struct WorkflowHooks {
    std::shared_ptr<std::atomic<int>> clients;
    std::function<std::string()> complete;
    std::function<void(AnalysisWorkflowContext&)> configure;
    std::function<void(const std::string&)> observe_completion;
};

WorkflowResult run_cached_image_workflow(Settings& settings, DatabaseManager& database,
    const std::filesystem::path& source, const std::shared_ptr<std::vector<Request>>& requests,
    WorkflowHooks hooks = {})
{
    LocalFsProvider provider;
    ResultsCoordinator results(provider);
    CategorizationService service(settings, database, nullptr);
    bool local = true;
    std::vector<CategorizedFile> cached, categorized, review;
    std::vector<FileEntry> pending;
    std::atomic<bool> stop{false};
    std::optional<bool> fallback;
    auto logger = std::make_shared<spdlog::logger>("content-workflow-test",
        std::make_shared<spdlog::sinks::null_sink_mt>());
    AnalysisWorkflowContext context{settings, database, service, results, logger, local,
                                    cached, categorized, pending, review, stop, fallback};
    const auto ignore = [](auto&&...) {};
    context.get_folder_path = [&] { return source.string(); };
    context.tr = [](const char* text) { return QString::fromUtf8(text); };
    context.should_abort_analysis = [&] { return stop.load(); };
    context.append_progress = ignore;
    context.prune_empty_cached_entries_for = [&](const std::string& path) { database.remove_empty_categorizations(path); };
    context.log_cached_highlights = ignore;
    context.log_pending_queue = ignore;
    context.effective_scan_options = [] { return FileScanOptions::Files; };
    context.filter_file_entries = ignore;
    context.notify_review_preview_changed = ignore;
    context.suggest_johnny_decimal_plugin = [] { return false; };
    context.configure_progress_stages = ignore;
    context.set_progress_stage_items = ignore;
    context.set_progress_active_stage = ignore;
    context.mark_progress_stage_item_in_progress = ignore;
    context.mark_progress_stage_item_completed = ignore;
    context.mark_progress_stage_item_skipped = ignore;
    context.should_log_prompts = [] { return false; };
    context.localize_suggested_names = false;
    context.prompt_visual_cpu_fallback = [](const std::string&) { return false; };
    context.prompt_continue_without_visual_analysis = [](const std::string&) { return false; };
    context.notify_recategorization_reset = ignore;
    context.make_llm_client = [requests, hooks] {
        if (hooks.clients) ++*hooks.clients;
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            return request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos
                ? std::string("Legal : Data Protection")
                : std::string(R"({"targetFolder":"Legal/Data Protection","createFolder":false})");
        }, hooks.complete, hooks.observe_completion);
    };
    if (hooks.configure) hooks.configure(context);
    const auto result = AnalysisCoordinator(std::move(context)).execute();
    return {result, std::move(review)};
}
} // namespace

TEST_CASE("AnalysisCoordinator revalidates destination depth before routing", "[destination-depth][content-routing]")
{
    TempDir config, source, destination;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_categorize_files(true);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_destination_folder(destination.path().string());
    DatabaseManager database(settings.get_config_dir());
    const auto requests = std::make_shared<std::vector<Request>>();
    const auto clients = std::make_shared<std::atomic<int>>(0);
    REQUIRE(FolderTreeCatalog::validate_depth(destination.path()).status ==
            FolderTreeCatalog::DepthValidationStatus::Valid);
    std::filesystem::path relative;
    for (int i = 0; i <= FolderTreeCatalog::kDefaultMaxDepth; ++i) relative /= "Nested";
    std::filesystem::create_directories(destination.path() / relative);
    const auto run = run_cached_image_workflow(settings, database, source.path(), requests, {clients});
    CHECK(run.result.status == AnalysisRunStatus::Failed);
    CHECK(run.result.error_message.find(relative.generic_string()) != std::string::npos);
    CHECK(clients->load() == 0);
    CHECK(requests->empty());
    CHECK(run.review.empty());
}

TEST_CASE("Existing-folder sorting ignores saved category whitelists", "[content-routing][whitelist-mode]")
{
    const bool cached = GENERATE(false, true);
    const bool large = GENERATE(false, true);
    const std::string name = GENERATE("input.bin", "policy.pdf", "IMG_0001.png");
    CAPTURE(cached, large, name);
    TempDir config, source, destination;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    std::filesystem::create_directories(destination.path() / "Legal" / "Data Protection");
    std::ofstream(source.path() / name) << "Synthetic privacy policy";
    Settings settings;
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_destination_folder(destination.path().string());
    settings.set_suggest_new_folders(false);
    settings.set_use_consistency_hints(false);
    settings.set_use_whitelist(true);
    settings.set_active_whitelist("Saved category list");
    constexpr int kLargeWhitelistCategoryCount = 40;
    std::vector<std::string> allowed;
    for (int index = 0; index < (large ? kLargeWhitelistCategoryCount : 1); ++index) {
        allowed.push_back("WhitelistOnly" + std::to_string(index));
    }
    settings.set_allowed_categories(allowed);
    settings.set_allowed_subcategories({"WhitelistOnlyChild"});
    settings.set_allowed_subcategories_by_category({{allowed.front(), {"WhitelistOnlyChild"}}});
    REQUIRE(settings.save());
    REQUIRE(settings.load());
    DatabaseManager database(settings.get_config_dir());
    if (cached) {
        REQUIRE(database.insert_or_update_file_with_categorization(
            name, "F", source.path().string(), database.resolve_category("Legal", "Data Protection"), false));
    }
    const auto requests = std::make_shared<std::vector<Request>>();
    auto factory = [requests] {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            return request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos
                ? std::string("Legal : Data Protection")
                : std::string(R"({"targetFolder":"Legal/Data Protection","createFolder":false})");
        });
    };
    CategorizationService service(settings, database, nullptr);
    std::atomic<bool> stop{false};
    const auto result = service.categorize_entries(
        {{(source.path() / name).string(), name, FileType::File}}, true, stop, {}, {}, {}, {}, factory);
    REQUIRE(result.size() == 1);
    CHECK(result.front().category == "Legal");
    CHECK(result.front().subcategory == "Data Protection");
    CHECK(result.front().target_folder_relative_path == "Legal/Data Protection");
    CHECK(result.front().target_folder_exists);
    CHECK(requests->size() == (cached ? 1 : 2));
    for (const auto& request : *requests) {
        CHECK(request.context.find("WhitelistOnly") == std::string::npos);
    }
    CHECK(database.get_categorization_policy(source.path().string(), name, FileType::File).empty());
    CHECK(settings.get_use_whitelist());
    CHECK(settings.get_active_whitelist() == "Saved category list");
    CHECK(settings.get_allowed_categories() == allowed);

    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    requests->clear();
    const std::string category_name = "WhitelistOnly0.bin";
    std::ofstream(source.path() / category_name) << "Synthetic privacy policy";
    const auto restricted = service.categorize_entries(
        {{(source.path() / category_name).string(), category_name, FileType::File}},
        true, stop, {}, {}, {}, {}, factory);
    REQUIRE(restricted.size() == 1);
    CHECK(restricted.front().category.empty());
    CHECK(restricted.front().subcategory.empty());
    REQUIRE_FALSE(requests->empty());
    CHECK(requests->front().context.find("WhitelistOnly") != std::string::npos);
    CHECK(settings.get_use_whitelist());
    CHECK(settings.get_allowed_categories() == allowed);
}

TEST_CASE("AnalysisCoordinator suppresses cached renames when content analysis is off", "[content-routing][cached-renames]")
{
    const bool image = GENERATE(false, true);
    const bool remembered_rename_only = GENERATE(false, true);
    CAPTURE(image, remembered_rename_only);
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    settings.set_categorize_files(true);
    settings.set_analyze_images_by_content(false);
    settings.set_analyze_documents_by_content(false);
    settings.set_offer_rename_images(true);
    settings.set_offer_rename_documents(true);
    settings.set_rename_images_only(remembered_rename_only);
    settings.set_rename_documents_only(remembered_rename_only);
    settings.set_add_audio_video_metadata_to_filename(false);
    settings.set_use_consistency_hints(false);
    const std::string extension = image ? ".png" : ".txt";
    const auto cached_name = "cached" + extension;
    const auto fresh_name = "fresh" + extension;
    const auto suggestion = "clearer_record" + extension;
    for (const auto& name : {cached_name, fresh_name}) {
        std::ofstream(source.path() / name) << "Synthetic content for filename-only sorting";
    }
    DatabaseManager database(settings.get_config_dir());
    REQUIRE(database.insert_or_update_file_with_categorization(
        cached_name, "F", source.path().string(), database.resolve_category("Legal", "Data Protection"),
        false, suggestion, remembered_rename_only));
    const auto requests = std::make_shared<std::vector<Request>>();
    std::vector<AnalysisProgressStagePlan> planned;
    WorkflowHooks hooks;
    hooks.configure = [&](AnalysisWorkflowContext& context) {
        context.configure_progress_stages = [&](const auto& stages) { planned = stages; };
    };
    const auto run = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    REQUIRE(planned.size() == 1);
    CHECK(planned.front().id == AnalysisProgressStageId::Categorization);
    REQUIRE(planned.front().items.size() == 1);
    CHECK(planned.front().items.front().file_name == fresh_name);
    INFO(run.result.error_message);
    REQUIRE(run.result.status == AnalysisRunStatus::Completed);
    REQUIRE(run.review.size() == 2);
    for (const auto& entry : run.review) {
        CAPTURE(entry.file_name);
        CHECK(entry.suggested_name.empty());
        CHECK_FALSE(entry.rename_only);
        CHECK_FALSE(entry.category.empty());
        CHECK(std::filesystem::exists(source.path() / entry.file_name));
    }
    REQUIRE(requests->size() == 1);
    CHECK(requests->front().name == fresh_name);
    const auto cached = database.get_categorized_file(source.path().string(), cached_name, FileType::File);
    REQUIRE(cached);
    CHECK(cached->suggested_name == suggestion);
    CHECK(cached->rename_only == remembered_rename_only);
}

TEST_CASE("Image date-only and disabled place settings never geocode or prefix filenames", "[geolocation][content-routing]")
{
    const bool date_category = GENERATE(false, true);
    const bool rename = GENERATE(false, true);
    const bool unavailable = GENERATE(false, true);
    QtAppContext qt;
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    ChatCompletionTestServer geocoder;
    EnvVarGuard endpoint("AI_FILE_SORTER_NOMINATIM_URL", geocoder.url());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    settings.set_analyze_images_by_content(true);
    settings.set_analyze_documents_by_content(false);
    settings.set_offer_rename_images(rename);
    settings.set_add_image_date_place_to_filename(false);
    settings.set_add_image_date_to_category(date_category);
    settings.set_use_consistency_hints(false);
    settings.set_visual_model_id("custom:offline-photo-metadata-test");
    const auto photo = source.path() / "gps.png";
    ImageMetadataTestFixtures::write_gps_png(photo, 10.1234567, 20.7654321);
    DatabaseManager database(settings.get_config_dir());
    const auto key = ContentAnalysisCache::make_key(photo, "image-v2:" + settings.get_visual_model_id());
    REQUIRE(key);
    if (unavailable) {
        REQUIRE(database.content_analysis_cache().store_unavailable(*key, "Synthetic unavailable image"));
    } else {
        REQUIRE(database.content_analysis_cache().store(*key, {"privacy_photo.png", "A synthetic photo."}));
    }
    const auto requests = std::make_shared<std::vector<Request>>();
    const auto result = geocoder.run([&] {
        return run_cached_image_workflow(settings, database, source.path(), requests);
    });
    INFO(result.result.error_message);
    REQUIRE(result.result.status == AnalysisRunStatus::Completed);
    REQUIRE(result.review.size() == 1);
    CHECK(geocoder.requests.empty());
    const auto& entry = result.review.front();
    CHECK(entry.suggested_name.find("2020-01-02") == std::string::npos);
    if (rename && !unavailable) CHECK(entry.suggested_name == "privacy_photo.png");
    CHECK((entry.category.find("2020-01-02") != std::string::npos) == date_category);
}

TEST_CASE("Shared image workflow uploads through the selected API and refreshes changed endpoint models", "[http-vision][content-routing]")
{
    QtAppContext qt;
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_analyze_images_by_content(true);
    settings.set_analyze_documents_by_content(false);
    settings.set_offer_rename_images(true);
    settings.set_use_consistency_hints(false);
    settings.set_sort_folder(source.path().string());
    ChatCompletionTestServer server;
    CustomApiEndpoint endpoint{"vision", "Image server", "", server.url(), "", "first-model", true};
    endpoint.id = settings.upsert_custom_api_endpoint(endpoint);
    settings.set_visual_model_id(http_visual_model_id(endpoint.id));
    const bool unicode_filename = GENERATE(false, true);
    const auto filename = unicode_filename
        ? QStringLiteral("IMG_0001_東京_été.png") : QStringLiteral("IMG_0001.png");
    const auto path = source.path() / Utils::utf8_to_path(filename.toUtf8().toStdString());
    QImage image(16, 16, QImage::Format_RGB32);
    image.fill(Qt::red);
    REQUIRE(image.save(QString::fromStdString(Utils::path_to_utf8(path))));
    server.respond = [](const auto& request) {
        const auto content = request.json.value("messages").toArray()[0].toObject().value("content");
        return ChatCompletionTestServer::answer(content.isArray()
            ? QStringLiteral("A red boat crosses a quiet lake.") : QStringLiteral("red_boat_lake"));
    };
    DatabaseManager database(settings.get_config_dir());
    auto requests = std::make_shared<std::vector<Request>>();
    const auto run = [&] { return server.run([&] { return run_cached_image_workflow(settings, database, source.path(), requests); }); };
    const auto first = run();
    INFO(first.result.error_message);
    REQUIRE(first.result.status == AnalysisRunStatus::Completed);
    REQUIRE(first.review.size() == 1);
    CHECK(first.review.front().suggested_name == "red_boat_lake.png");
    REQUIRE_FALSE(requests->empty());
    CHECK(requests->front().context.find("red boat") != std::string::npos);
    CHECK(server.requests.size() == 2);
    const auto resumed = run();
    REQUIRE(resumed.result.status == AnalysisRunStatus::Completed);
    CHECK(server.requests.size() == 2);
    endpoint.model = "replacement-model";
    settings.upsert_custom_api_endpoint(endpoint);
    const auto changed = run();
    INFO(changed.result.error_message);
    REQUIRE(changed.result.status == AnalysisRunStatus::Completed);
    REQUIRE(server.requests.size() == 4);
    CHECK(server.requests[2].json.value("model").toString() == QStringLiteral("replacement-model"));
    CHECK(std::filesystem::exists(path));
}

TEST_CASE("Content evidence reaches classification and routing independently of renaming", "[content-routing]")
{
    const bool allow_new = GENERATE(false, true);
    const bool image = GENERATE(false, true);
    const bool broad_category = GENERATE(false, true);
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_offer_rename_documents(false);
    settings.set_offer_rename_images(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(allow_new);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "80-89 Legal" / "82 Data Protection");
    std::filesystem::create_directories(archive.path() / "50-59 Engineering" / "51 Roadmaps");
    if (broad_category) {
        std::filesystem::create_directories(archive.path() / "Documents" / "Policies");
    }
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    const auto name = image ? "IMG_0001.png" : "Document1.pdf";
    const auto suggested = image ? "policy_changes.png" : "policy_changes.pdf";
    const auto path = source.path() / name;
    std::ofstream(path) << "Privacy policy and customer data deletion requirements";
    const auto key = ContentAnalysisCache::make_key(path, image ? "image:test-v1" : "document:test-v1");
    REQUIRE(key);
    REQUIRE(database.content_analysis_cache().store(*key, {suggested, "Customer data protection and privacy obligations."}));
    const auto evidence = database.content_analysis_cache().find(*key);
    REQUIRE(evidence);
    const auto prompt_path = image
        ? AnalysisCoordinator::build_image_prompt_path(path.string(), evidence->suggested_name, evidence->description)
        : AnalysisCoordinator::build_document_prompt_path(path.string(), evidence->suggested_name, evidence->description);
    auto requests = std::make_shared<std::vector<Request>>();
    auto factory = [requests, broad_category]() {
        return std::make_unique<RoutingLLM>(requests, [broad_category](const Request& request) {
            if (request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos) {
                return broad_category ? std::string("Documents : Policies") : std::string("Legal : Data Protection");
            }
            return std::string(R"({"targetFolder":"80-89 Legal/82 Data Protection","createFolder":false})");
        });
    };
    CategorizationService service(settings, database, nullptr);
    std::atomic<bool> stop{false};
    const auto result = service.categorize_entries(
        {{path.string(), name, FileType::File}}, true, stop, {}, {}, {}, {}, factory,
        [&](const FileEntry&) { return CategorizationService::PromptOverride{suggested, prompt_path}; });
    REQUIRE(result.size() == 1);
    CHECK(result.front().target_folder_relative_path == "80-89 Legal/82 Data Protection");
    CHECK(result.front().target_folder_exists);
    CHECK_FALSE(result.front().target_folder_suggested_new);
    CHECK(result.front().suggested_name.empty());
    REQUIRE(requests->size() == 2);
    CHECK(requests->front().schema.empty());
    CHECK_FALSE(requests->back().schema.empty());
    CHECK(requests->back().schema.find("80-89 Legal/82 Data Protection") != std::string::npos);
    for (const auto& request : *requests) {
        CHECK(request.context.find(evidence->description) != std::string::npos);
        CHECK(request.context.find("Content evidence (primary") != std::string::npos);
        CHECK(request.path.find('\n') == std::string::npos);
        CHECK(request.path == suggested);
        CHECK(request.path.find(source.path().string()) == std::string::npos);
        CHECK(request.context.find(source.path().string()) == std::string::npos);
    }
}

TEST_CASE("Source directories do not affect classification or routing requests", "[content-routing][source-independent]")
{
    const bool image = GENERATE(false, true);
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(false);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Legal" / "Data Protection");
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests] {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            return request.schema.empty() ? std::string("Legal : Data Protection")
                : std::string(R"({"targetFolder":"Legal/Data Protection","createFolder":false})");
        });
    };
    const std::string name = image ? "policy.png" : "policy.pdf";
    const std::string evidence = "Customer data protection and privacy obligations.";
    for (const auto* folder : {"Travel downloads", "Accounting archive"}) {
        const auto parent = source.path() / folder;
        std::filesystem::create_directories(parent);
        const auto path = parent / name;
        std::ofstream(path) << "identical file content";
        settings.set_sort_folder(parent.string());
        const auto payload = image
            ? AnalysisCoordinator::build_image_prompt_path(path.string(), name, evidence)
            : AnalysisCoordinator::build_document_prompt_path(path.string(), name, evidence);
        std::atomic<bool> stop{false};
        const auto result = service.categorize_entries(
            {{path.string(), name, FileType::File}}, true, stop, {}, {}, {}, {}, factory,
            [&](const FileEntry&) { return CategorizationService::PromptOverride{name, payload}; });
        REQUIRE(result.size() == 1);
        CHECK_FALSE(result.front().from_cache);
        CHECK(result.front().file_path == parent.string());
        CHECK(result.front().target_folder_relative_path == "Legal/Data Protection");
    }
    REQUIRE(requests->size() == 4);
    for (size_t index = 0; index < 2; ++index) {
        const auto& first = (*requests)[index];
        const auto& second = (*requests)[index + 2];
        CHECK(first.name == second.name);
        CHECK(first.path == name);
        CHECK(second.path == first.path);
        CHECK(second.context == first.context);
        CHECK(second.schema == first.schema);
        CHECK(first.context.find(evidence) != std::string::npos);
        CHECK(first.context.find(source.path().string()) == std::string::npos);
        CHECK(first.context.find("source directory") == std::string::npos);
    }
}

TEST_CASE("Review plan reserves new numbers across batches and reuses proposed destinations", "[content-routing]")
{
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "10-19 Finance" / "11 Invoices");
    std::filesystem::create_directories(archive.path() / "10-19 Finance" / "12 Banking");
    std::filesystem::create_directories(archive.path() / "20-29 Work" / "21 Projects");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    FolderTreeRoutingPlan plan;
    auto requests = std::make_shared<std::vector<Request>>();
    auto factory = [requests]() {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            if (request.context.find(FolderTreeCatalog::kPromptMarker) != std::string::npos) {
                if (request.context.find(FolderTreeSelectionContract::kProposalMarker) == std::string::npos) {
                    if (request.name.find("budget") != std::string::npos &&
                        request.context.find("10-19 Finance/13 Budgets\n") != std::string::npos) {
                        return std::string(R"({"targetFolder":"10-19 Finance/13 Budgets","createFolder":false})");
                    }
                    return std::string(R"({"targetFolder":null,"createFolder":false})");
                }
                return request.name.find("forecast") != std::string::npos
                    ? std::string(R"({"targetFolder":"10-19 Finance/13 Forecasts","createFolder":true})")
                    : std::string(R"({"targetFolder":"10-19 Finance/13 Budgets","createFolder":true})");
            }
            return request.name.find("forecast") != std::string::npos
                ? std::string("Finance : Forecasts") : std::string("Finance : Budgets");
        });
    };
    std::vector<std::string> targets;
    std::atomic<bool> stop{false};
    for (const auto* name : {"budget.pdf", "forecast.pdf", "budget_update.pdf"}) {
        const auto result = service.categorize_entries(
            {{(source.path() / name).string(), name, FileType::File}},
            true, stop, {}, {}, {}, {}, factory, {}, {}, {}, &plan);
        REQUIRE(result.size() == 1);
        CHECK(result.front().target_folder_suggested_new);
        CHECK_FALSE(result.front().target_folder_exists);
        targets.push_back(result.front().target_folder_relative_path);
    }
    CHECK(targets == std::vector<std::string>{"10-19 Finance/13 Budgets", "10-19 Finance/14 Forecasts",
                                            "10-19 Finance/13 Budgets"});
    CHECK_FALSE(std::filesystem::exists(archive.path() / "10-19 Finance" / "13 Budgets"));
    CHECK_FALSE(plan.reserve(archive.path().string(), "../outside"));
    CHECK(plan.planning_catalog("another-root", FolderTreeCatalog::Catalog{}).empty());
}

TEST_CASE("Automatic folder allocation checks occupied IDs beyond the routing catalog", "[content-routing][folder-plan][folder-allocation]")
{
    const bool cached_routes = GENERATE(false, true);
    const bool item_ids = GENERATE(false, true);
    TempDir config, source, archive;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    std::filesystem::create_directories(archive.path() / "00-09 System/01 Index");
    std::filesystem::create_directories(archive.path() / "10-19 Admin/11 Finance");
    const auto current = archive.path() / "20-29 Work/21 Projects/21.01 Current";
    constexpr int kLargeFolderCount = 510;
    for (int i = 0; i < kLargeFolderCount; ++i) {
        std::filesystem::create_directories(current / ("Notes " + std::to_string(i)));
    }
    std::filesystem::create_directories(archive.path() / "20-29 Work/22 Existing");
    std::filesystem::create_directories(archive.path() / "20-29 Work/21 Projects/21.02 Existing");
    const std::string parent = item_ids ? "20-29 Work/21 Projects" : "20-29 Work";
    const std::string first_id = item_ids ? "21.03" : "23";
    const std::string second_id = item_ids ? "21.04" : "24";
    const std::string stale_id = item_ids ? "21.02" : "22";
    const auto catalog = FolderTreeCatalog::Catalog::scan(archive.path());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    FolderTreeRoutingPlan plan;
    const auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests, parent] {
        return std::make_unique<RoutingLLM>(requests, [parent](const Request& request) {
            const std::string label = request.name == "contracts.txt" ? "Contracts" : "Proposals";
            if (request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos) {
                return std::string("Work : ") + label;
            }
            if (request.context.find(FolderTreeSelectionContract::kProposalMarker) != std::string::npos) {
                return std::string("{\"targetFolder\":\"") + parent + "/" + label + "\",\"createFolder\":true}";
            }
            return std::string(R"({"targetFolder":null,"createFolder":false})");
        });
    };
    std::atomic<bool> stop{false};
    std::vector<std::string> targets;
    for (const auto* name : {"proposal.txt", "contracts.txt", "proposal_update.txt"}) {
        const std::string label = std::string(name) == "contracts.txt" ? "Contracts" : "Proposals";
        if (cached_routes) {
            REQUIRE(database.insert_or_update_file_with_categorization(
                name, "F", source.path().string(), {0, "Work", label}, false, ""));
            DatabaseManager::FolderTreeRoutingRecord route;
            route.destination_root = archive.path().string();
            route.tree_fingerprint = catalog.fingerprint();
            route.allow_new_folders = true;
            route.semantic_category = "Work";
            route.semantic_subcategory = label;
            route.target_folder_relative_path = parent + "/" + stale_id + " " + label;
            route.target_folder_suggested_new = true;
            REQUIRE(database.insert_or_update_folder_tree_routing(name, "F", source.path().string(), route));
        }
        const auto result = service.categorize_entries(
            {{(source.path() / name).string(), name, FileType::File}}, true, stop,
            {}, {}, {}, {}, factory, {}, {}, {}, &plan);
        REQUIRE(result.size() == 1);
        CHECK(result.front().target_folder_suggested_new);
        CHECK_FALSE(result.front().target_folder_exists);
        targets.push_back(result.front().target_folder_relative_path);
    }
    CHECK(targets == std::vector<std::string>{parent + "/" + first_id + " Proposals",
        parent + "/" + second_id + " Contracts", parent + "/" + first_id + " Proposals"});
    CHECK_FALSE(std::filesystem::exists(archive.path() / parent / (first_id + " Proposals")));
    for (const auto& target : targets) std::filesystem::create_directories(archive.path() / target);
    const auto validation = JohnnyDecimalValidator::validate_archive(archive.path(),
        JohnnyDecimalValidator::Scope::Items, FolderTreeCatalog::kDefaultMaxDepth,
        std::numeric_limits<std::size_t>::max());
    INFO(JohnnyDecimalValidator::format_report(validation));
    CHECK_FALSE(validation.has_errors());
    const auto existing = service.categorize_entries(
        {{(source.path() / "proposal.txt").string(), "proposal.txt", FileType::File}}, true, stop,
        {}, {}, {}, {}, factory, {}, {}, {}, &plan);
    REQUIRE(existing.size() == 1);
    CHECK(existing.front().target_folder_relative_path == parent + "/" + first_id + " Proposals");
    CHECK(existing.front().target_folder_exists);
    CHECK_FALSE(existing.front().target_folder_suggested_new);
}

TEST_CASE("Review plan matches pending labels only within the same literal parent", "[content-routing][folder-plan]")
{
    FolderTreeRoutingPlan plan;
    const std::string root = "archive";
    const std::string first = "70-79 Media & Design/75 Landscape";
    REQUIRE(plan.reserve(root, first));
    CHECK(plan.find_equivalent_proposal(root, "70-79 Media & Design/76   LANDSCAPE", true) == first);
    CHECK(plan.find_proposed_child(root, "70-79 Media & Design", "landscape", true) == first);
    CHECK_FALSE(plan.find_equivalent_proposal("another-archive", first, true));
    CHECK_FALSE(plan.find_equivalent_proposal(root, "60-69 Research/65 Landscape", true));
    CHECK_FALSE(plan.find_equivalent_proposal(root, "70-79 Media & Design/76 Landscape Paintings", true));
    CHECK_FALSE(plan.find_equivalent_proposal(root, "../75 Landscape", true));
    CHECK_FALSE(plan.find_proposed_child(root, "70-79 Media & Design", "../Landscape", true));
    CHECK_FALSE(plan.find_proposed_child(root, "70-79 Media & Design", "", true));

    REQUIRE(plan.reserve(root, "Projects/21 Alpha/21.01 Notes"));
    CHECK(plan.find_equivalent_proposal(root, "Projects/21 Alpha/21.02 Notes", true) ==
          "Projects/21 Alpha/21.01 Notes");
    CHECK_FALSE(plan.find_equivalent_proposal(root, "Projects/22 Alpha/22.02 Notes", true));
    REQUIRE(plan.reserve(root, "Media/75 Caf\xc3\xa9"));
    CHECK(plan.find_proposed_child(root, "Media", "cafe\xcc\x81", true) == "Media/75 Caf\xc3\xa9");
}

TEST_CASE("Content evidence and response constraints survive abstention and proposal retries", "[content-routing]")
{
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Finance/Payroll");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests] {
        return std::make_unique<RoutingLLM>(requests, [attempt = 0](const Request& request) mutable {
            if (request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos) {
                return std::string("Photography : Landscapes");
            }
            if (request.context.find(FolderTreeSelectionContract::kProposalMarker) == std::string::npos) {
                return std::string(R"({"targetFolder":null,"createFolder":false})");
            }
            return ++attempt == 1 ? std::string(R"({"targetFolder":"../outside","createFolder":true})")
                                  : std::string(R"({"targetFolder":"Photography/Landscapes","createFolder":true})");
        });
    };
    const std::string evidence = "Mountain landscape photography collection.\nCopyright notes: https://example.org/photos?q=mountain";
    const auto path = (source.path() / "unhelpful-name.pdf").string();
    const auto prompt_path = AnalysisCoordinator::build_document_prompt_path(path, "mountain_landscape.pdf", evidence);
    std::atomic<bool> stop{false};
    const auto result = service.categorize_entries({{path, "unhelpful-name.pdf", FileType::File}},
        true, stop, {}, {}, {}, {}, factory,
        [&](const FileEntry&) { return CategorizationService::PromptOverride{"mountain_landscape.pdf", prompt_path}; });
    REQUIRE(result.size() == 1);
    CHECK(result.front().target_folder_relative_path == "Photography/Landscapes");
    CHECK(result.front().target_folder_suggested_new);
    CHECK_FALSE(std::filesystem::exists(archive.path() / "Photography"));
    REQUIRE(requests->size() == 4);
    for (std::size_t i = 0; i < requests->size(); ++i) {
        const auto& request = requests->at(i);
        CHECK(request.context.find(evidence) != std::string::npos);
        CHECK(request.path.find('\n') == std::string::npos);
        CHECK(request.schema.empty() == (i == 0));
        CHECK((request.context.find(FolderTreeSelectionContract::kProposalMarker) != std::string::npos) == (i >= 2));
    }
    CHECK(requests->at(1).schema.find("enum") != std::string::npos);
    CHECK(requests->at(2).schema == requests->at(3).schema);
    CHECK(requests->at(3).context.find("Invalid proposal") != std::string::npos);
}

TEST_CASE("Review plan preserves meaningful numbers in literal and human labels", "[content-routing][folder-plan]")
{
    FolderTreeRoutingPlan plan;
    REQUIRE(plan.reserve("archive", "Reports/2024 Taxes"));
    CHECK(plan.find_equivalent_proposal("archive", "Reports/2024 taxes", false) == "Reports/2024 Taxes");
    CHECK_FALSE(plan.find_equivalent_proposal("archive", "Reports/2025 Taxes", false));
    REQUIRE(plan.reserve("archive", "Projects/75"));
    CHECK_FALSE(plan.find_equivalent_proposal("archive", "Projects/76", true));
    REQUIRE(plan.reserve("archive", "Finance/15 2024 Taxes"));
    CHECK(plan.find_proposed_child("archive", "Finance", "2024 Taxes", true) == "Finance/15 2024 Taxes");
    CHECK_FALSE(plan.find_proposed_child("archive", "Finance", "2025 Taxes", true));
}

TEST_CASE("CategorizationService reuses weak Landscape proposals even when the range fills", "[content-routing][folder-plan]")
{
    const bool cached_routes = GENERATE(false, true);
    const bool last_slot = GENERATE(false, true);
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);
    TempDir source;
    TempDir archive;
    const std::string parent = "70-79 Media & Design";
    const int first_available = last_slot ? 79 : 75;
    for (int number = 71; number < first_available; ++number) {
        std::filesystem::create_directories(archive.path() / parent / (std::to_string(number) + " Existing"));
    }
    std::filesystem::create_directories(archive.path() / "60-69 Research & Knowledge" / "64 Notes");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    const auto catalog = FolderTreeCatalog::Catalog::scan(archive.path());
    const auto expected = parent + "/" + std::to_string(first_available) + " Landscape";
    CHECK_FALSE(FolderTreeCatalog::is_strong_semantic_match(
        FolderTreeCatalog::semantic_match_score(expected, "Images", "Landscape")));
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    FolderTreeRoutingPlan plan;
    const auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests, parent, expected, &settings] {
        return std::make_unique<RoutingLLM>(requests, [parent, expected, &settings](const Request& request) {
            if (!settings.get_suggest_new_folders() &&
                request.context.find(FolderTreeCatalog::kPromptMarker) != std::string::npos) {
                return "{\"targetFolder\":\"" + parent + "\",\"createFolder\":false}";
            }
            if (request.context.find(FolderTreeCatalog::kPromptMarker) != std::string::npos &&
                request.context.find(FolderTreeSelectionContract::kProposalMarker) == std::string::npos) {
                if (request.context.find(expected + "\n") != std::string::npos) {
                    return "{\"targetFolder\":\"" + expected + "\",\"createFolder\":false}";
                }
                return std::string(R"({"targetFolder":null,"createFolder":false})");
            }
            return request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos
                ? std::string("Images : Landscape")
                : "{\"targetFolder\":\"" + parent + "/75 Landscape\",\"createFolder\":true}";
        });
    };
    std::atomic<bool> stop{false};
    int index = 0;
    for (const auto* name : {"first.tiff", "second.heic", "third.avif"}) {
        if (cached_routes) {
            REQUIRE(database.insert_or_update_file_with_categorization(
                name, "F", source.path().string(), {0, "Images", "Landscape"}, false, ""));
            DatabaseManager::FolderTreeRoutingRecord route;
            route.destination_root = archive.path().string();
            route.tree_fingerprint = catalog.fingerprint();
            route.allow_new_folders = true;
            route.semantic_category = "Images";
            route.semantic_subcategory = "Landscape";
            route.target_folder_relative_path = parent + "/" + std::to_string(first_available + index) + " Landscape";
            route.target_folder_suggested_new = true;
            REQUIRE(database.insert_or_update_folder_tree_routing(name, "F", source.path().string(), route));
        }
        const auto result = service.categorize_entries(
            {{(source.path() / name).string(), name, FileType::File}},
            true, stop, {}, {}, {}, {}, factory, {}, {}, {}, &plan);
        REQUIRE(result.size() == 1);
        CHECK(result.front().target_folder_relative_path == expected);
        CHECK(result.front().target_folder_suggested_new);
        CHECK_FALSE(result.front().target_folder_exists);
        const auto stored = database.get_folder_tree_routing(name, FileType::File, source.path().string(),
            archive.path().string(), catalog.fingerprint(), true, "Images", "Landscape");
        REQUIRE(stored);
        CHECK(stored->target_folder_relative_path == expected);
        ++index;
    }
    CHECK(plan.planning_catalog(archive.path().string(), catalog).entries().size() == catalog.entries().size() + 1);
    CHECK_FALSE(std::filesystem::exists(archive.path() / expected));
    if (cached_routes) {
        CHECK(requests->empty());
    }

    settings.set_suggest_new_folders(false);
    const auto existing_only = service.categorize_entries(
        {{(source.path() / "first.tiff").string(), "first.tiff", FileType::File}},
        true, stop, {}, {}, {}, {}, factory, {}, {}, {}, &plan);
    REQUIRE(existing_only.size() == 1);
    CHECK(existing_only.front().target_folder_exists);
    CHECK_FALSE(existing_only.front().target_folder_suggested_new);
    CHECK(existing_only.front().target_folder_relative_path != expected);
}

TEST_CASE("CategorizationService preserves model destinations over preliminary lexical matches", "[content-routing][llm-routing]")
{
    const bool allow_new = GENERATE(false, true);
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(allow_new);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Documents" / "Reports");
    std::filesystem::create_directories(archive.path() / "Clients" / "Delivery");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    auto requests = std::make_shared<std::vector<Request>>();
    auto factory = [requests] {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            return request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos
                ? std::string("Documents : Reports")
                : std::string(R"({"targetFolder":"Clients/Delivery","createFolder":false})");
        });
    };
    std::atomic<bool> stop{false};
    for (int repeat = 0; repeat < 2; ++repeat) {
        const auto result = service.categorize_entries({{(source.path() / "monthly.pdf").string(), "monthly.pdf", FileType::File}},
            true, stop, {}, {}, {}, {}, factory);
        REQUIRE(result.size() == 1);
        CHECK(result.front().target_folder_relative_path == "Clients/Delivery");
    }
    // The second review uses the model-owned route cache without a lexical override.
    CHECK(requests->size() == 2);
}

TEST_CASE("CategorizationService leaves failed model routing unresolved instead of guessing", "[content-routing][llm-routing]")
{
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(false);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Documents" / "Reports");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    auto requests = std::make_shared<std::vector<Request>>();
    auto factory = [requests] {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            return request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos
                ? std::string("Documents : Reports") : std::string("invalid response");
        });
    };
    std::atomic<bool> stop{false};
    const auto result = service.categorize_entries({{(source.path() / "monthly.pdf").string(), "monthly.pdf", FileType::File}},
        true, stop, {}, {}, {}, {}, factory);
    CHECK(std::all_of(result.begin(), result.end(), [](const auto& entry) {
        return entry.target_folder_relative_path.empty() && entry.category.empty();
    }));
    CHECK(requests->size() == 3);
}

TEST_CASE("Folder route cache excludes legacy lexical-policy decisions", "[content-routing][llm-routing]")
{
    const std::string old_fingerprint = GENERATE("tree-hash", "content-llm-v2:tree-hash", "staged-constrained-llm-v3:tree-hash", "purpose-aware-llm-v4:tree-hash", "described-path-llm-v5:tree-hash", "stage-specific-llm-v6:tree-hash", "compact-production-llm-v7:tree-hash");
    TempDir config;
    DatabaseManager database(config.path().string());
    DatabaseManager::FolderTreeRoutingRecord route;
    route.destination_root = "archive";
    route.tree_fingerprint = "tree-hash";
    route.semantic_category = "Documents";
    route.semantic_subcategory = "Reports";
    route.target_folder_relative_path = "Clients/Delivery";
    route.target_folder_exists = true;
    REQUIRE(database.insert_or_update_folder_tree_routing("monthly.pdf", "F", "inbox", route));
    const auto lookup = [&] {
        return database.get_folder_tree_routing("monthly.pdf", FileType::File, "inbox", "archive",
            "tree-hash", false, "Documents", "Reports");
    };
    REQUIRE(lookup());
    CHECK(lookup()->tree_fingerprint == "tree-hash");
    sqlite3* raw = nullptr;
    const auto file = (config.path() / "categorization_results.db").string();
    REQUIRE(sqlite3_open(file.c_str(), &raw) == SQLITE_OK);
    sqlite3_stmt* statement = nullptr;
    REQUIRE(sqlite3_prepare_v2(raw, "UPDATE folder_tree_routing SET tree_fingerprint = ?", -1, &statement, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_bind_text(statement, 1, old_fingerprint.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK);
    const auto updated = sqlite3_step(statement);
    sqlite3_finalize(statement);
    sqlite3_close(raw);
    REQUIRE(updated == SQLITE_DONE);
    CHECK_FALSE(lookup());
    REQUIRE(database.insert_or_update_folder_tree_routing("monthly.pdf", "F", "inbox", route));
    REQUIRE(lookup());
    CHECK(lookup()->target_folder_relative_path == "Clients/Delivery");
}

TEST_CASE("Folder-purpose edits invalidate cached semantic routes without losing evidence", "[content-routing][folder-purpose]")
{
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Reports");
    std::filesystem::create_directories(archive.path() / "Presentations");
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    const auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests] {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            if (request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos) return std::string("Business : Launch");
            if (request.context.find(FolderTreeSelectionContract::kProposalMarker) != std::string::npos) {
                return std::string(R"({"targetFolder":"Presentations","createFolder":true})");
            }
            return request.context.find("Launch talks and slide decks") == std::string::npos
                ? std::string(R"({"targetFolder":"Reports","createFolder":false})")
                : std::string(R"({"targetFolder":null,"createFolder":false})");
        });
    };
    const auto path = (source.path() / "launch.pptx").string();
    const std::string evidence = "A launch presentation with demo screenshots and presenter notes.";
    const auto prompt = AnalysisCoordinator::build_document_prompt_path(path, "launch.pptx", evidence);
    std::atomic<bool> stop{false};
    const auto run = [&] {
        return service.categorize_entries({{path, "launch.pptx", FileType::File}}, true, stop, {}, {}, {}, {}, factory,
            [&](const FileEntry&) { return CategorizationService::PromptOverride{"launch.pptx", prompt}; });
    };
    const auto first = run();
    REQUIRE(first.size() == 1);
    CHECK(first.front().target_folder_relative_path == "Reports");
    const auto cached = run();
    REQUIRE(cached.size() == 1);
    CHECK(cached.front().target_folder_relative_path == "Reports");
    CHECK(requests->size() == 2);
    {
        std::ofstream file(archive.path() / FolderPurposeMetadata::kFileName);
        file << R"({"version":1,"folders":{"Reports":"Board reports","Presentations":"Launch talks and slide decks"}})";
    }
    const auto reconsidered = run();
    REQUIRE(reconsidered.size() == 1);
    CHECK(reconsidered.front().target_folder_relative_path == "Presentations");
    CHECK(reconsidered.front().target_folder_exists);
    CHECK_FALSE(reconsidered.front().target_folder_suggested_new);
    REQUIRE(requests->size() == 4);
    for (const auto& request : *requests) {
        CHECK(request.context.find(evidence) != std::string::npos);
        CHECK(request.context.find(FolderTreeSelectionContract::kReconsiderationMarker) == std::string::npos);
        CHECK(request.context.find("Purpose-aware comparison") == std::string::npos);
    }
    CHECK(requests->back().context.find(FolderTreeSelectionContract::kProposalMarker) != std::string::npos);
    CHECK_FALSE(requests->back().schema.empty());
}

TEST_CASE("CategorizationService reuses literal proposals without overriding existing targets", "[content-routing][folder-plan]")
{
    const bool cached_routes = GENERATE(false, true);
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(true);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Media" / "Reference");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    const auto catalog = FolderTreeCatalog::Catalog::scan(archive.path());
    REQUIRE_FALSE(FolderStructurePattern::infer_profile(catalog).has_recognized_conventions);
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    FolderTreeRoutingPlan plan;
    auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests] {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            if (request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos) {
                return std::string("Images : Landscape");
            }
            if (request.context.find(FolderTreeSelectionContract::kProposalMarker) == std::string::npos) {
                if (request.context.find("Media/LANDSCAPE\n") != std::string::npos) {
                    return std::string(R"({"targetFolder":"Media/LANDSCAPE","createFolder":false})");
                }
                if (request.context.find("Media/Landscape\n") != std::string::npos) {
                    return std::string(R"({"targetFolder":"Media/Landscape","createFolder":false})");
                }
                return std::string(R"({"targetFolder":null,"createFolder":false})");
            }
            const auto target = request.name == "first.jpg" ? "Media/Landscape" : "Media/LANDSCAPE";
            return std::string("{\"targetFolder\":\"") + target + "\",\"createFolder\":true}";
        });
    };
    std::atomic<bool> stop{false};
    for (const auto* name : {"first.jpg", "second.jpg"}) {
        if (cached_routes) {
            REQUIRE(database.insert_or_update_file_with_categorization(
                name, "F", source.path().string(), {0, "Images", "Landscape"}, false, ""));
            DatabaseManager::FolderTreeRoutingRecord route;
            route.destination_root = archive.path().string();
            route.tree_fingerprint = catalog.fingerprint();
            route.allow_new_folders = true;
            route.semantic_category = "Images";
            route.semantic_subcategory = "Landscape";
            route.target_folder_relative_path = std::string(name) == "first.jpg" ? "Media/Landscape" : "Media/LANDSCAPE";
            route.target_folder_suggested_new = true;
            REQUIRE(database.insert_or_update_folder_tree_routing(name, "F", source.path().string(), route));
        }
        const auto result = service.categorize_entries(
            {{(source.path() / name).string(), name, FileType::File}},
            true, stop, {}, {}, {}, {}, factory, {}, {}, {}, &plan);
        REQUIRE(result.size() == 1);
        CHECK(result.front().target_folder_relative_path == "Media/Landscape");
        CHECK(result.front().target_folder_suggested_new);
        CHECK_FALSE(result.front().target_folder_exists);
        const auto stored = database.get_folder_tree_routing(name, FileType::File, source.path().string(),
            archive.path().string(), catalog.fingerprint(), true, "Images", "Landscape");
        REQUIRE(stored);
        CHECK(stored->target_folder_relative_path == "Media/Landscape");
    }
    CHECK(plan.planning_catalog(archive.path().string(), catalog).entries().size() == catalog.entries().size() + 1);
    CHECK_FALSE(std::filesystem::exists(archive.path() / "Media/Landscape"));
    if (cached_routes) {
        CHECK(requests->empty());
    }

    std::filesystem::create_directories(archive.path() / "Media/LANDSCAPE");
    const auto existing = service.categorize_entries(
        {{(source.path() / "third.jpg").string(), "third.jpg", FileType::File}},
        true, stop, {}, {}, {}, {}, factory, {}, {}, {}, &plan);
    REQUIRE(existing.size() == 1);
    CHECK(existing.front().target_folder_relative_path == "Media/LANDSCAPE");
    CHECK(existing.front().target_folder_exists);
    CHECK_FALSE(existing.front().target_folder_suggested_new);
}

TEST_CASE("AnalysisCoordinator reuses complete image evidence without a visual backend", "[content-routing]")
{
    enum class EvidenceState { Missing, Legacy, Current };
    const auto state = GENERATE(EvidenceState::Missing, EvidenceState::Legacy, EvidenceState::Current);
    const bool complete = state != EvidenceState::Missing;
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_analyze_images_by_content(true);
    settings.set_analyze_documents_by_content(false);
    settings.set_offer_rename_images(false);
    settings.set_use_consistency_hints(false);
    settings.set_visual_model_id("custom:missing-cache-test-model");
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(false);
    TempDir source;
    TempDir archive;
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    std::filesystem::create_directories(archive.path() / "Legal" / "Data Protection");
    const auto image_path = source.path() / "IMG_0001.png";
    QImage image(16, 16, QImage::Format_RGB32);
    image.fill(Qt::white);
    REQUIRE(image.save(QString::fromStdString(image_path.string())));
    DatabaseManager database(settings.get_config_dir());
    REQUIRE(database.insert_or_update_file_with_categorization(
        "IMG_0001.png", "F", source.path().string(), {0, "", ""}, false, "policy_changes.png"));
    const auto version = state == EvidenceState::Current ? "image-v2:" : "image-v1:";
    const auto key = ContentAnalysisCache::make_key(image_path, version + settings.get_visual_model_id());
    REQUIRE(key);
    if (complete) {
        REQUIRE(database.content_analysis_cache().store(
            *key, {"policy_changes.png", "Customer data protection and privacy obligations."}));
    }
    const auto requests = std::make_shared<std::vector<Request>>();
    const auto run = run_cached_image_workflow(settings, database, source.path(), requests);
    INFO(run.result.error_message);
    if (state != EvidenceState::Current) {
        CHECK(run.result.status == AnalysisRunStatus::Failed);
        CHECK(requests->empty());
        REQUIRE(database.get_categorized_file(source.path().string(), "IMG_0001.png", FileType::File));
        CHECK(database.get_categorized_file(source.path().string(), "IMG_0001.png", FileType::File)->suggested_name == "policy_changes.png");
        return;
    }
    REQUIRE(run.result.status == AnalysisRunStatus::Completed);
    REQUIRE(run.review.size() == 1);
    CHECK(run.review.front().target_folder_relative_path == "Legal/Data Protection");
    REQUIRE(requests->size() == 2);
    for (const auto& request : *requests) {
        CHECK(request.context.find("Customer data protection and privacy obligations.") != std::string::npos);
    }
    const auto resumed = run_cached_image_workflow(settings, database, source.path(), requests);
    REQUIRE(resumed.result.status == AnalysisRunStatus::Completed);
    REQUIRE(resumed.review.size() == 1);
    CHECK(resumed.review.front().learning_context.find("privacy obligations") != std::string::npos);
    CHECK(requests->size() == 2);
    settings.set_image_filename_words(6);
    const auto different_word_limit = run_cached_image_workflow(settings, database, source.path(), requests);
    CHECK(different_word_limit.result.status == AnalysisRunStatus::Failed);
    CHECK(requests->size() == 2);
    settings.set_image_filename_words(3);
    image.fill(Qt::black);
    REQUIRE(image.save(QString::fromStdString(image_path.string())));
    const auto changed = run_cached_image_workflow(settings, database, source.path(), requests);
    CHECK(changed.result.status == AnalysisRunStatus::Failed);
    CHECK(requests->size() == 2);
    CHECK(std::filesystem::exists(image_path));
}

TEST_CASE("Unreadable documents keep their categorization across scans and retry changed sources", "[content-routing][content-fallback]")
{
    const bool previously_categorized = GENERATE(false, true);
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    settings.set_analyze_documents_by_content(true);
    settings.set_analyze_images_by_content(false);
    settings.set_offer_rename_documents(previously_categorized);
    settings.set_use_consistency_hints(false);
    const auto path = source.path() / "empty.txt";
    std::ofstream(path).close();
    auto database = std::make_unique<DatabaseManager>(settings.get_config_dir());
    if (previously_categorized) {
        const auto resolved = database->resolve_category("Finance", "Receipts");
        REQUIRE(database->insert_or_update_file_with_categorization(
            "empty.txt", "F", source.path().string(), resolved, false, "saved_name.txt"));
    }
    auto requests = std::make_shared<std::vector<Request>>();
    auto clients = std::make_shared<std::atomic<int>>(0);
    int completions = 0;
    WorkflowHooks hooks{clients, [&] {
        ++completions;
        return std::string(R"({"summary":"Customer privacy and data retention requirements.","filename":"privacy_policy"})");
    }, {}};
    const auto first = run_cached_image_workflow(settings, *database, source.path(), requests, hooks);
    INFO(first.result.error_message);
    REQUIRE(first.result.status == AnalysisRunStatus::Completed);
    REQUIRE(first.review.size() == 1);
    const auto category = first.review.front().category;
    if (previously_categorized) {
        CHECK(category == "Finance");
        CHECK(first.review.front().suggested_name == "saved_name.txt");
        CHECK(requests->empty());
    } else CHECK_FALSE(category.empty());
    CHECK(completions == 0);
    const auto initial_clients = clients->load();
    const auto initial_requests = requests->size();
    database.reset();
    database = std::make_unique<DatabaseManager>(settings.get_config_dir());
    const auto repeated = run_cached_image_workflow(settings, *database, source.path(), requests, hooks);
    REQUIRE(repeated.result.status == AnalysisRunStatus::Completed);
    REQUIRE(repeated.review.size() == 1);
    CHECK(repeated.review.front().category == category);
    CHECK(clients->load() == initial_clients);
    CHECK(requests->size() == initial_requests);
    settings.set_document_filename_words(6);
    const auto changed_settings = run_cached_image_workflow(settings, *database, source.path(), requests, hooks);
    REQUIRE(changed_settings.result.status == AnalysisRunStatus::Completed);
    CHECK(changed_settings.review.front().category == category);
    CHECK(clients->load() > initial_clients);
    CHECK(requests->size() == initial_requests);
    std::ofstream(path) << "Customer privacy and data retention requirements.";
    const auto repaired = run_cached_image_workflow(settings, *database, source.path(), requests, hooks);
    REQUIRE(repaired.result.status == AnalysisRunStatus::Completed);
    REQUIRE(repaired.review.size() == 1);
    CHECK(repaired.review.front().category == "Legal");
    CHECK(completions == 1);
    CHECK(requests->size() == initial_requests + 1);
}

TEST_CASE("Previously unreadable scanned PDFs are recategorized using OCR evidence", "[pdf-ocr][content-routing]")
{
    QtAppContext qt;
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    EnvVarGuard languages("AI_FILE_SORTER_OCR_LANGUAGES", "eng");
    EnvVarGuard context_limit("AI_FILE_SORTER_DOCUMENT_MAX_CONTEXT_TOKENS", std::nullopt);
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    settings.set_categorize_files(true);
    settings.set_analyze_documents_by_content(true);
    settings.set_analyze_images_by_content(false);
    settings.set_offer_rename_documents(true);
    settings.set_document_filename_words(kDefaultDocumentAnalyzerMaxFilenameWords);
    settings.set_use_consistency_hints(false);
    const auto path = source.path() / "scan.pdf";
    copy_pdf_ocr_fixture("scanned_invoice.pdf", path);
    DatabaseManager database(settings.get_config_dir());
    REQUIRE(database.insert_or_update_file_with_categorization(
        "scan.pdf", "F", source.path().string(), database.resolve_category("Finance", "Receipts"), false));
    // Reproduce the old failure key, which predates automatic PDF OCR.
    const auto endpoint = settings.find_custom_api_endpoint(settings.get_active_custom_api_id());
    const auto custom = settings.find_custom_llm(settings.get_active_custom_llm_id());
    const auto legacy_id = "document-v2:" + std::to_string(static_cast<int>(settings.get_llm_choice())) +
        ":" + settings.get_openai_model() + ":" + settings.get_gemini_model() +
        ":" + custom.id + ":" + custom.path + ":" + endpoint.id + ":" + endpoint.base_url +
        ":" + endpoint.model + ":" + std::to_string(kDefaultDocumentAnalyzerMaxCharacters) + ":context-cap=auto";
    const auto key = ContentAnalysisCache::make_key(path, legacy_id);
    REQUIRE(key);
    REQUIRE(database.content_analysis_cache().store_unavailable(*key, "No extractable text"));

    auto requests = std::make_shared<std::vector<Request>>();
    std::vector<std::string> completions;
    WorkflowHooks hooks;
    hooks.complete = [] {
        return std::string(R"({"summary":"Orchard invoice for apple harvesting equipment.","filename":"orchard_supply_invoice"})");
    };
    hooks.observe_completion = [&](const std::string& prompt) { completions.push_back(prompt); };
    const auto first = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    INFO(first.result.error_message);
    REQUIRE(first.result.status == AnalysisRunStatus::Completed);
    REQUIRE(first.review.size() == 1);
    CHECK(first.review.front().category == "Legal");
    CHECK(first.review.front().suggested_name == "orchard_supply_invoice.pdf");
    REQUIRE(completions.size() == 1);
    CHECK(completions.front().find("ORCHARD SUPPLY INVOICE") != std::string::npos);
    REQUIRE(requests->size() == 1);
    CHECK(requests->front().context.find("Orchard invoice for apple harvesting equipment.") != std::string::npos);

    const auto second = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    REQUIRE(second.result.status == AnalysisRunStatus::Completed);
    REQUIRE(second.review.size() == 1);
    CHECK(second.review.front().suggested_name == "orchard_supply_invoice.pdf");
    CHECK(completions.size() == 1);
    CHECK(requests->size() == 1);
}

TEST_CASE("Recorded image decoding failures reuse existing categories without loading vision", "[content-routing][content-fallback]")
{
    const bool rename = GENERATE(false, true);
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    settings.set_analyze_images_by_content(true);
    settings.set_analyze_documents_by_content(false);
    settings.set_offer_rename_images(rename);
    settings.set_use_consistency_hints(false);
    settings.set_visual_model_id("custom:missing-failed-image-test");
    const auto path = source.path() / "broken.png";
    std::ofstream(path) << "Invalid image data";
    DatabaseManager database(settings.get_config_dir());
    REQUIRE(database.insert_or_update_file_with_categorization("broken.png", "F", source.path().string(),
        database.resolve_category("Finance", "Receipts"), false));
    const auto key = *ContentAnalysisCache::make_key(path, "image-v2:" + settings.get_visual_model_id());
    REQUIRE(database.content_analysis_cache().store_unavailable(key, "Image cannot be decoded"));
    auto requests = std::make_shared<std::vector<Request>>();
    for (int pass = 0; pass < 2; ++pass) {
        const auto result = run_cached_image_workflow(settings, database, source.path(), requests);
        INFO(result.result.error_message);
        REQUIRE(result.result.status == AnalysisRunStatus::Completed);
        REQUIRE(result.review.size() == 1);
        CHECK(result.review.front().category == "Finance");
        CHECK(requests->empty());
    }
}

TEST_CASE("Transient document failures preserve prior categories and remain retryable", "[content-routing][content-fallback]")
{
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    settings.set_analyze_documents_by_content(true);
    settings.set_offer_rename_documents(false);
    settings.set_use_consistency_hints(false);
    std::ofstream(source.path() / "policy.txt") << "Customer privacy and retention requirements.";
    DatabaseManager database(settings.get_config_dir());
    REQUIRE(database.insert_or_update_file_with_categorization("policy.txt", "F", source.path().string(),
        database.resolve_category("Finance", "Receipts"), false));
    auto requests = std::make_shared<std::vector<Request>>();
    int completions = 0;
    WorkflowHooks hooks{{}, [&] {
        if (++completions == 1) throw std::runtime_error("Temporary API failure");
        return std::string(R"({"summary":"Customer privacy and data retention requirements.","filename":"privacy_policy"})");
    }, {}};
    const auto failed = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    REQUIRE(failed.result.status == AnalysisRunStatus::Completed);
    REQUIRE(failed.review.size() == 1);
    CHECK(failed.review.front().category == "Finance");
    CHECK(requests->empty());
    const auto retried = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    REQUIRE(retried.result.status == AnalysisRunStatus::Completed);
    REQUIRE(retried.review.size() == 1);
    CHECK(retried.review.front().category == "Legal");
    CHECK(completions == 2);
    CHECK(requests->size() == 1);
}

TEST_CASE("Failed document extraction preserves an existing-folder route", "[content-routing][content-fallback]")
{
    TempDir config, source, destination;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(false);
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(destination.path().string());
    settings.set_analyze_documents_by_content(false);
    settings.set_offer_rename_documents(false);
    settings.set_use_consistency_hints(false);
    std::filesystem::create_directories(destination.path() / "Legal" / "Data Protection");
    std::ofstream(source.path() / "policy.txt").close();
    DatabaseManager database(settings.get_config_dir());
    auto requests = std::make_shared<std::vector<Request>>();
    auto clients = std::make_shared<std::atomic<int>>(0);
    WorkflowHooks hooks{clients, {}, {}};
    const auto original = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    REQUIRE(original.result.status == AnalysisRunStatus::Completed);
    REQUIRE(original.review.size() == 1);
    REQUIRE(original.review.front().target_folder_relative_path == "Legal/Data Protection");
    REQUIRE(requests->size() == 2);
    settings.set_analyze_documents_by_content(true);
    for (int pass = 0; pass < 2; ++pass) {
        const auto repeated = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
        INFO(repeated.result.error_message);
        REQUIRE(repeated.result.status == AnalysisRunStatus::Completed);
        REQUIRE(repeated.review.size() == 1);
        CHECK(repeated.review.front().target_folder_relative_path == "Legal/Data Protection");
        CHECK(requests->size() == 2);
    }
    CHECK(clients->load() == 2); // Initial categorization client and one extraction attempt.
}

TEST_CASE("Cancelled content analysis does not persist an unavailable outcome", "[content-routing][content-fallback]")
{
    TempDir config, source;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_sorting_mode(SortingMode::GeneratedCategories);
    settings.set_analyze_documents_by_content(true);
    settings.set_offer_rename_documents(false);
    settings.set_use_consistency_hints(false);
    std::ofstream(source.path() / "policy.txt") << "Customer privacy and retention requirements.";
    DatabaseManager database(settings.get_config_dir());
    REQUIRE(database.insert_or_update_file_with_categorization("policy.txt", "F", source.path().string(),
        database.resolve_category("Finance", "Receipts"), false));
    auto requests = std::make_shared<std::vector<Request>>();
    std::atomic<bool>* stop = nullptr;
    int completions = 0;
    WorkflowHooks hooks{{}, [&] {
        if (++completions == 1) {
            stop->store(true);
            throw ContentAnalysisUnavailable("No extractable text");
        }
        return std::string(R"({"summary":"Customer privacy and data retention requirements.","filename":"privacy_policy"})");
    }, [&](AnalysisWorkflowContext& context) { stop = &context.stop_analysis; }};
    run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    REQUIRE(database.get_categorized_file(source.path().string(), "policy.txt", FileType::File));
    CHECK(database.get_categorized_file(source.path().string(), "policy.txt", FileType::File)->category == "Finance");
    const auto retried = run_cached_image_workflow(settings, database, source.path(), requests, hooks);
    REQUIRE(retried.result.status == AnalysisRunStatus::Completed);
    REQUIRE(retried.review.size() == 1);
    CHECK(retried.review.front().category == "Legal");
    CHECK(completions == 2);
}

TEST_CASE("Numbered folder allocation stays within exhausted ranges", "[content-routing]")
{
    std::vector<FolderTreeCatalog::Entry> entries;
    for (int start = 10; start <= 90; start += 10) {
        entries.push_back({std::to_string(start) + "-" + std::to_string(start + 9) + " Area", 1});
    }
    entries.push_back({"10-19 Area/11 Existing", 2});
    entries.push_back({"30-39 Area/31 Existing", 2});
    CHECK(FolderStructurePattern::infer_profile(FolderTreeCatalog::Catalog(entries)).has_johnny_decimal_like_ranges);
    CHECK_FALSE(FolderStructurePattern::suggest_new_folder(FolderTreeCatalog::Catalog(entries), "Music", "Albums"));
    entries.erase(entries.begin() + 1);
    const auto gap = FolderStructurePattern::suggest_new_folder(FolderTreeCatalog::Catalog(entries), "Music", "Albums");
    REQUIRE(gap);
    CHECK(gap->relative_path == "20-29 Music/21 Albums");
    entries = {{"10-19 Finance", 1}, {"20-29 Work", 1}};
    for (int number = 11; number <= 19; ++number) {
        entries.push_back({"10-19 Finance/" + std::to_string(number) + " Existing", 2});
    }
    CHECK_FALSE(FolderStructurePattern::suggest_new_folder(FolderTreeCatalog::Catalog(entries), "Finance", "Budgets"));
}

TEST_CASE("Content evidence preserves multiline text URLs and literal paths end to end", "[content-routing]")
{
    const bool image = GENERATE(false, true);
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Research" / "Notes");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    const std::string evidence = "Subject: parser validation\nURL: https://example.org/files//sample?q=1\n"
                                 "Network: \\\\server\\share\nDetails:  two  spaces; ../literal/reference";
    const auto path = source.path() / (image ? "image.png" : "notes.txt");
    const auto prompt = image ? AnalysisCoordinator::build_image_prompt_path(path.string(), path.filename().string(), evidence)
                              : AnalysisCoordinator::build_document_prompt_path(path.string(), path.filename().string(), evidence);
    auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests]() {
        return std::make_unique<RoutingLLM>(requests, [](const Request& request) {
            return request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos
                ? std::string("Research : Notes")
                : std::string(R"({"targetFolder":"Research/Notes","createFolder":false})");
        });
    };
    std::atomic<bool> stop{false};
    const auto result = service.categorize_entries({{path.string(), path.filename().string(), FileType::File}},
        true, stop, {}, {}, {}, {}, factory,
        [&](const FileEntry&) { return CategorizationService::PromptOverride{path.filename().string(), prompt}; });
    REQUIRE(result.size() == 1);
    REQUIRE(requests->size() == 2);
    CHECK(result.front().target_folder_relative_path == "Research/Notes");
    for (const auto& request : *requests) {
        CHECK(request.path.find('\n') == std::string::npos);
        CHECK(request.context.find(evidence) != std::string::npos);
    }
}

TEST_CASE("Folder destination selection survives invalid preliminary categories", "[content-routing]")
{
    const std::string preliminary = GENERATE(std::string(), std::string("Utilities : Utilities"), std::string("invalid"));
    TempDir config;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config.path().string());
    Settings settings;
    settings.set_use_consistency_hints(false);
    settings.set_sorting_mode(SortingMode::ExistingFolderTree);
    settings.set_suggest_new_folders(false);
    TempDir source;
    TempDir archive;
    std::filesystem::create_directories(archive.path() / "Engineering" / "Software");
    settings.set_sort_folder(source.path().string());
    settings.set_destination_folder(archive.path().string());
    DatabaseManager database(settings.get_config_dir());
    CategorizationService service(settings, database, nullptr);
    auto requests = std::make_shared<std::vector<Request>>();
    const auto factory = [requests, preliminary]() {
        return std::make_unique<RoutingLLM>(requests, [preliminary](const Request& request) {
            return request.context.find(FolderTreeCatalog::kPromptMarker) == std::string::npos
                ? preliminary : std::string(R"({"targetFolder":"Engineering/Software","createFolder":false})");
        });
    };
    std::atomic<bool> stop{false};
    const std::string name = "application-linux.zip";
    const auto result = service.categorize_entries({{(source.path() / name).string(), name, FileType::File}},
        true, stop, {}, {}, {}, {}, factory);
    REQUIRE(result.size() == 1);
    REQUIRE(requests->size() == 2);
    CHECK(result.front().target_folder_relative_path == "Engineering/Software");
    CHECK(result.front().folder_tree_mode);
    CHECK(result.front().canonical_category == "Engineering");
    CHECK(result.front().canonical_subcategory == "Software");
    CHECK_FALSE(result.front().target_folder_suggested_new);
    CHECK_FALSE(std::filesystem::exists(archive.path() / "Utilities"));
}
