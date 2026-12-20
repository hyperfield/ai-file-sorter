#include "ContentAnalysisCache.hpp"
#include "ImageDecodeUtils.hpp"
#include "ChatCompletionTestServer.hpp"
#include "Settings.hpp"
#include "VisualModelCatalog.hpp"
#include <QJsonArray>
#include <QScopeGuard>
#include "HeadlessAnalysisCommand.hpp"
#include "HeadlessCommandBoundary.hpp"
#include "HeadlessStatusJson.hpp"
#include "HeadlessOutputPaths.hpp"
#include "HeadlessReviewApplyService.hpp"
#include "LocalFsProvider.hpp"
#include "StorageProviderRegistry.hpp"
#include "TestHelpers.hpp"
#include "TiffTestFixtures.hpp"
#include "UndoManager.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <fstream>
#include <sstream>

TEST_CASE("Content reviews reject damaged images while filename-only renames remain available", "[validation-port][headless][image-decode]")
{
    QtAppContext qt;
    TempDir folder, undo;
    const auto extension = GENERATE(".jpg", ".png", ".tif", ".tiff");
    const auto source = folder.path() / (std::string("source") + extension);
    { std::ofstream stream(source, std::ios::binary); stream << "damaged image"; }
    const auto before = ContentAnalysisCache::make_key(source, "test");
    REQUIRE(before);
    const auto modified = std::filesystem::last_write_time(source);
    CategorizedFile entry;
    entry.file_path = Utils::path_to_utf8(folder.path());
    entry.file_name = Utils::path_to_utf8(source.filename());
    entry.type = FileType::File;
    entry.suggested_name = std::string("reviewed") + extension;
    entry.rename_only = true;
    entry.learning_context = "Image description: a photo";
    LocalFsProvider provider;
    HeadlessReviewApplyService service(nullptr, provider, nullptr);
    HeadlessReviewApplyService::Options options;
    options.base_dir = entry.file_path;
    options.undo_dir = Utils::path_to_utf8(undo.path());
    options.apply_suggested_names = true;
    options.move_categorized_entries = false;
    const auto rejected = service.apply({entry}, options);
    CHECK(rejected.skipped_count == 1);
    CHECK(rejected.renamed_count == 0);
    CHECK(ContentAnalysisCache::make_key(source, "test")->sha256 == before->sha256);
    CHECK(std::filesystem::last_write_time(source) == modified);
    entry.learning_context.clear();
    const auto renamed = service.apply({entry}, options);
    CHECK(renamed.renamed_count == 1);
    CHECK(renamed.undo_plan_saved);
}

TEST_CASE("Image move rename and persistent undo preserve bytes metadata and Unicode paths", "[validation-port][headless][tiff]")
{
    QtAppContext qt;
    TempDir root, undo;
    const auto extension = GENERATE(".jpg", ".png", ".tif", ".tiff");
    const auto folder = root.path() / Utils::utf8_to_path("photos_\u00e9t\u00e9_\u6771\u4eac");
    std::filesystem::create_directory(folder);
    const auto source = folder / (std::string("source") + extension);
    if (std::string(extension).starts_with(".tif")) {
        TiffTestFixtures::write(source, {TiffTestFixtures::Page{}}, std::string(extension) == ".tiff");
        TiffTestFixtures::annotate(source);
    } else {
        QImage pixels(8, 6, QImage::Format_RGB32);
        pixels.fill(Qt::red);
        pixels.setText("Comment", "metadata fixture");
        REQUIRE(pixels.save(QString::fromStdString(Utils::path_to_utf8(source))));
    }
    const auto before = ContentAnalysisCache::make_key(source, "test");
    REQUIRE(before);
    const auto modified = std::filesystem::last_write_time(source);
    CategorizedFile entry;
    entry.file_path = Utils::path_to_utf8(folder);
    entry.file_name = Utils::path_to_utf8(source.filename());
    entry.type = FileType::File;
    entry.category = "Photos";
    entry.suggested_name = std::string("reviewed") + extension;
    entry.learning_context = "Image description: red photo";
    auto provider = std::make_shared<LocalFsProvider>();
    HeadlessReviewApplyService::Options options;
    options.base_dir = entry.file_path;
    options.undo_dir = Utils::path_to_utf8(undo.path());
    options.apply_suggested_names = true;
    options.use_subcategories = false;
    std::filesystem::path destination;
    {
        HeadlessReviewApplyService service(nullptr, *provider, nullptr);
        const auto moved = service.apply({entry}, options);
        REQUIRE(moved.moved_count == 1);
        REQUIRE(moved.renamed_count == 1);
        REQUIRE(moved.undo_plan_saved);
        destination = Utils::utf8_to_path(moved.entries.front().destination);
    }
    CHECK(ContentAnalysisCache::make_key(destination, "test")->sha256 == before->sha256);
    CHECK(std::filesystem::last_write_time(destination) == modified);
    StorageProviderRegistry registry;
    registry.register_builtin(provider);
    UndoManager restarted(options.undo_dir, &registry);
    const auto plan = restarted.latest_plan_path();
    REQUIRE(plan);
    const auto restored = restarted.undo_plan(*plan);
    REQUIRE(restored.restored == 1);
    CHECK(restored.skipped == 0);
    CHECK(ContentAnalysisCache::make_key(source, "test")->sha256 == before->sha256);
    CHECK(std::filesystem::last_write_time(source) == modified);
}

TEST_CASE("Headless output aliases cannot replace source review or settings files", "[validation-port][headless]")
{
    QtAppContext qt;
    TempDir root;
    const auto source = root.path() / "source.txt";
    { std::ofstream(source) << "original bytes"; }
    HeadlessAnalysisCommand::Options options;
    options.operation = HeadlessAnalysisCommand::Operation::Categorize;
    options.paths = {source};
    options.status_file = source;
    std::ostringstream out, err;
    CHECK(HeadlessAnalysisCommand::run(options, root.path() / "runtime", out, err) == HeadlessAnalysisCommand::Usage);
    CHECK(std::filesystem::file_size(source) == 14);
    CHECK_FALSE(std::filesystem::exists(root.path() / "runtime"));
    const auto alias = root.path() / "alias.txt";
    std::filesystem::create_hard_link(source, alias);
    options.status_file = alias;
    CHECK(HeadlessOutputPaths::validate(options));
    options.paths.clear();
    options.review_file = source;
    CHECK(HeadlessOutputPaths::validate(options));
    options.review_file.reset();
    options.settings_overrides_file = source;
    CHECK(HeadlessOutputPaths::validate(options));
    options.status_file = root.path() / "status.json";
    CHECK_FALSE(HeadlessOutputPaths::validate(options));
}

TEST_CASE("Headless initialization failure updates the validated terminal status file", "[validation-port][headless]")
{
    QtAppContext qt;
    TempDir root;
    HeadlessAnalysisCommand::Options options;
    options.operation = HeadlessAnalysisCommand::Operation::Categorize;
    options.status_file = root.path() / "status.json";
    std::ostringstream out, err;
    const auto initialize = [&]() -> int {
        HeadlessStatusJson::emit_status(options, "running", "Starting", {}, std::nullopt, out, err);
        throw std::runtime_error("Initialization failure fixture");
    };
    CHECK(HeadlessCommandBoundary::run(options, initialize, out, err) == HeadlessAnalysisCommand::Failure);
    QFile status(QString::fromStdString(Utils::path_to_utf8(*options.status_file)));
    REQUIRE(status.open(QIODevice::ReadOnly));
    const auto document = QJsonDocument::fromJson(status.readAll());
    REQUIRE(document.isObject());
    CHECK(document.object().value("status").toString() == "failed");
    CHECK(document.object().value("error").toString().contains("Initialization failure fixture"));
    CHECK(out.str().find("\"status\":\"failed\"") != std::string::npos);
}

TEST_CASE("Visual headless review excludes damaged JPEG PNG TIFF and BigTIFF sources", "[validation-port][headless][image-decode]")
{
    QtAppContext qt;
    TempDir root, profile;
    EnvVarGuard config("AI_FILE_SORTER_CONFIG_DIR", Utils::path_to_utf8(profile.path()));
    const auto previous_storage = Utils::get_llm_storage_directory_override();
    const auto restore = qScopeGuard([&] { Utils::set_llm_storage_directory_override(previous_storage); });
    ChatCompletionTestServer server;
    server.respond = [](const auto& request) {
        const auto body = QJsonDocument(request.json).toJson();
        return ChatCompletionTestServer::answer(body.contains("image_url") ? "A red rectangle." : "red_rectangle");
    };
    const auto valid_extension = GENERATE(".png", ".jpg", ".tif", ".tiff");
    const auto valid = root.path() / (std::string("valid") + valid_extension);
    if (std::string(valid_extension).starts_with(".tif")) {
        TiffTestFixtures::write(valid, {TiffTestFixtures::Page{}}, std::string(valid_extension) == ".tiff");
    } else {
        QImage pixels(4,4,QImage::Format_RGB32);
        pixels.fill(Qt::red);
        REQUIRE(pixels.save(QString::fromStdString(Utils::path_to_utf8(valid))));
    }
    for (const auto name : {"broken.jpg", "broken.png", "broken.tif", "broken_big.tiff"}) {
        std::ofstream(root.path() / name, std::ios::binary) << "damaged image";
    }
    const auto broken_big = root.path() / "broken_big.tiff";
    TiffTestFixtures::write(broken_big, {TiffTestFixtures::Page{}}, true);
    std::filesystem::resize_file(broken_big, 12);
    Settings settings;
    const auto endpoint = settings.upsert_custom_api_endpoint(
        {"validation-vision", "Loopback vision", "", server.url(), "", "vision-model", true});
    settings.set_active_custom_api_id(endpoint);
    settings.set_llm_choice(LLMChoice::Remote_Custom);
    settings.set_visual_model_id(http_visual_model_id(endpoint));
    settings.set_analyze_images_by_content(true);
    settings.set_analyze_documents_by_content(false);
    settings.set_offer_rename_images(true);
    settings.set_use_consistency_hints(false);
    REQUIRE(settings.save());
    HeadlessAnalysisCommand::Options options;
    options.operation = HeadlessAnalysisCommand::Operation::Rename;
    options.apply_mode = HeadlessAnalysisCommand::ApplyMode::ReviewOnly;
    options.paths = {root.path()};
    options.status_file = profile.path() / "status.json";
    options.review_file = profile.path() / "review.json";
    std::ostringstream out,err;
    const auto code = server.run([&] {
        return HeadlessAnalysisCommand::run(options,profile.path()/"runtime",out,err);
    });
    INFO(out.str()); INFO(err.str());
    REQUIRE(code == HeadlessAnalysisCommand::Success);
    QFile file(QString::fromStdString(Utils::path_to_utf8(*options.status_file)));
    REQUIRE(file.open(QIODevice::ReadOnly));
    const auto document = QJsonDocument::fromJson(file.readAll()).object();
    REQUIRE(document.value("status").toString() == "review_required");
    const auto entries = document.value("review").toObject().value("entries").toArray();
    REQUIRE(entries.size() == 1);
    CHECK(entries.at(0).toObject().value("fileName").toString() ==
          QString::fromStdString(Utils::path_to_utf8(valid.filename())));
    CHECK(std::filesystem::exists(valid));
}

TEST_CASE("Shared pixel validation preserves other local-backend image formats", "[validation-port][image-decode]")
{
    CHECK(ImageDecodeUtils::supports_content_validation("image.jpg"));
    CHECK(ImageDecodeUtils::supports_content_validation("image.png"));
    CHECK(ImageDecodeUtils::supports_content_validation("image.TIFF"));
    CHECK(ImageDecodeUtils::supports_content_validation("image.webp"));
    CHECK_FALSE(ImageDecodeUtils::supports_content_validation("image.unknown-format"));
}
