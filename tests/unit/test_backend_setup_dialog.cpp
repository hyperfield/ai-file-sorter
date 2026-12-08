#include "BackendPackCatalog.hpp"
#include "BackendSetupDialog.hpp"
#include "BackendManagementDialog.hpp"
#include "BackendMaintenance.hpp"
#include "DownloadProgressStyle.hpp"
#include "LLMSelectionDialog.hpp"
#include "LLMSelectionDialogTestAccess.hpp"
#include "TestHelpers.hpp"
#include "OptionalBackendTestSupport.hpp"

#include <QComboBox>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <catch2/catch_test_macros.hpp>
#include <zip.h>

class BackendSetupDialogTestAccess {
public:
    static void install_archive(BackendSetupDialog& dialog, const std::filesystem::path& archive)
    {
        dialog.install_archive(archive);
    }
};

namespace {
constexpr int kUiTimeoutMilliseconds = 15000;
constexpr int kFixturePayloadBytes = 2048;

bool wait_until(const std::function<bool()>& condition, int timeout = kUiTimeoutMilliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < timeout) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    return condition();
}

class BackendHttpServer {
public:
    QTcpServer server;
    QByteArray body;
    bool hold_headers{false};
    int requests{0};
    QByteArray last_path;

    explicit BackendHttpServer(QByteArray data) : body(std::move(data))
    {
        if (!server.listen(QHostAddress::LocalHost)) throw std::runtime_error("Cannot start loopback backend server.");
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            auto* socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                auto request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n") || socket->property("handled").toBool()) return;
                socket->setProperty("handled", true);
                ++requests;
                last_path = request.split(' ').value(1);
                if (hold_headers) return;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n");
                if (request.startsWith("HEAD ")) {
                    socket->disconnectFromHost();
                    return;
                }
                auto* timer = new QTimer(socket);
                constexpr int kChunkIntervalMilliseconds = 25;
                QObject::connect(timer, &QTimer::timeout, socket, [socket, timer, bytes = body, offset = qsizetype{0}]() mutable {
                    constexpr qsizetype kChunkBytes = 512;
                    const auto chunk = bytes.mid(offset, kChunkBytes);
                    socket->write(chunk);
                    offset += chunk.size();
                    if (offset >= bytes.size()) {
                        timer->stop();
                        socket->disconnectFromHost();
                    }
                });
                timer->start(kChunkIntervalMilliseconds);
            });
        });
    }

    QString base_url() const { return QStringLiteral("http://127.0.0.1:%1/download/backends").arg(server.serverPort()); }
};

class BackendFixture {
public:
#ifdef _WIN32
    static constexpr const char* library_name = "llama.dll";
    static constexpr const char* architecture = "windows-x64";
#elif defined(__APPLE__)
    static constexpr const char* library_name = "libllama.dylib";
#if defined(__arm64__)
    static constexpr const char* architecture = "macos-arm64";
#else
    static constexpr const char* architecture = "macos-x64";
#endif
#elif defined(__aarch64__)
    static constexpr const char* library_name = "libllama.so.0";
    static constexpr const char* architecture = "linux-arm64";
#else
    static constexpr const char* library_name = "libllama.so.0";
    static constexpr const char* architecture = "linux-x64";
#endif
    TempDir temp;
    std::filesystem::path app = temp.path() / Utils::utf8_to_path("application été Иван 東京");
    std::filesystem::path archive = temp.path() / "cpu.zip";
    QByteArray manifest;
    QByteArray zip_bytes;

    explicit BackendFixture(bool corrupt = false)
    {
        std::filesystem::create_directories(app);
        QJsonArray files;
        std::vector<QByteArray> payloads;
#ifdef _WIN32
        const QStringList names = {"llama.dll", "llama-common.dll", "ggml.dll", "ggml-base.dll", "ggml-cpu.dll", "mtmd.dll"};
#elif defined(__APPLE__)
        const QStringList names = {"libllama.dylib", "libllama-common.dylib", "libggml.dylib", "libggml-base.dylib", "libggml-cpu.dylib", "libmtmd.dylib", "libaifs-chat.dylib"};
#else
        const QStringList names = {"libllama.so.0", "libllama-common.so", "libggml.so.0", "libggml-base.so.0", "libggml-cpu.so", "libmtmd.so.0", "libaifs-chat.so"};
#endif
        int error = 0;
        zip_t* zip = zip_open(Utils::path_to_utf8(archive).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &error);
        if (!zip) throw std::runtime_error("Cannot create backend ZIP fixture.");
        for (const auto& name : names) {
            payloads.push_back(QByteArray(kFixturePayloadBytes, 'x'));
            const auto& data = payloads.back();
            files.append(QJsonObject{{"name", name}, {"size", data.size()},
                {"sha256", QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex())}});
            if (corrupt && name == library_name) payloads.back()[0] = 'y';
            auto* source = zip_source_buffer(zip, data.constData(), static_cast<zip_uint64_t>(data.size()), 0);
            const auto index = zip_file_add(zip, ("wocuda/" + name).toUtf8().constData(), source, ZIP_FL_ENC_UTF_8);
            if (index < 0 || zip_set_file_compression(zip, static_cast<zip_uint64_t>(index), ZIP_CM_STORE, 0) != 0) {
                zip_discard(zip);
                throw std::runtime_error("Cannot write backend ZIP fixture.");
            }
        }
        if (zip_close(zip) != 0) throw std::runtime_error("Cannot finish backend ZIP fixture.");
        QJsonArray cuda_files = files;
        cuda_files.append(QJsonObject{{"name", "cudart64_13.dll"}, {"size", 1},
            {"sha256", QString::fromLatin1(QCryptographicHash::hash("x", QCryptographicHash::Sha256).toHex())}});
        manifest = QJsonDocument(QJsonObject{{"schema_version", 1}, {"architecture", architecture},
            {"runtimes", QJsonObject{{"wocuda", files}, {"wcuda", cuda_files}, {"wvulkan", files}, {"wmetal", files}}}}).toJson();
        QFile manifest_file(QString::fromStdString(Utils::path_to_utf8(app / "BackendPacks.json")));
        if (!manifest_file.open(QIODevice::WriteOnly) || manifest_file.write(manifest) != manifest.size()) {
            throw std::runtime_error("Cannot write backend manifest fixture.");
        }
        QFile archive_file(QString::fromStdString(Utils::path_to_utf8(archive)));
        if (!archive_file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read backend ZIP fixture.");
        zip_bytes = archive_file.readAll();
        const auto source_root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
#ifdef _WIN32
        std::filesystem::copy_file(source_root / "app/scripts/Install-LocalBackends.ps1", app / "Install-LocalBackends.ps1");
#else
        std::filesystem::copy_file(source_root / "app/scripts/install_local_backends.py", app / "install_local_backends.py");
#endif
    }

    void apply_native_pending(const std::filesystem::path& directory = {}) const
    {
#ifdef __APPLE__
        REQUIRE(BackendMaintenance(app, directory.empty() ? app : directory).apply_pending().isEmpty());
#endif
    }

    BackendSetupDialog::Options options(QString url, BackendHardwareSupport support = {}) const
    {
        return {app, temp.path() / "cache", std::move(url), support, app};
    }
};
} // namespace

#if defined(__APPLE__) && defined(AI_FILE_SORTER_LIGHT)
TEST_CASE("Native GUI maintenance stages changes while the signed CPU runtime is loaded", "[backend-live-management][gui]")
{
    const auto* application = std::getenv("AIFS_TEST_BACKEND_APPLICATION");
    const auto* archive = std::getenv("AIFS_TEST_CPU_PACK");
    if (!application || !archive) SKIP("Requires isolated installed CPU packs and AIFS_TEST_CPU_PACK.");
    QtAppContext qt;
    require_optional_test_runtime();
    TempDir temporary;
    BackendSetupDialog::Options options;
    options.application_directory = Utils::utf8_to_path(application);
    options.cache_directory = temporary.path();
    options.hardware = BackendHardwareSupport{};
    BackendMaintenance maintenance(options.application_directory);
    const auto installed = maintenance.runtime_directory() / "lib/ggml/wocuda/libllama.dylib";
    REQUIRE(std::filesystem::is_regular_file(installed));
    const auto original_time = std::filesystem::last_write_time(installed);
    BackendManagementDialog manager(options);
    auto* inventory = manager.findChild<QTreeWidget*>("backendInventory");
    REQUIRE(inventory->topLevelItemCount() == 2);
    inventory->setCurrentItem(inventory->topLevelItem(0));
    bool submitted = false;
    bool completed = false;
    QElapsedTimer deadline;
    deadline.start();
    QTimer automation;
    constexpr int kPollMilliseconds = 10;
    QObject::connect(&automation, &QTimer::timeout, &manager, [&] {
        for (auto* dialog : manager.findChildren<QDialog*>()) {
            auto* setup = dynamic_cast<BackendSetupDialog*>(dialog);
            if (!setup) continue;
            if (!submitted) {
                submitted = true;
                BackendSetupDialogTestAccess::install_archive(*setup, Utils::utf8_to_path(archive));
            }
            if (setup->installation_ready()) {
                completed = true;
                setup->findChild<QPushButton*>("backendRestartLaterButton")->click();
            } else if (deadline.elapsed() > kUiTimeoutMilliseconds) setup->close();
        }
    });
    automation.start(kPollMilliseconds);
    {
        EnvVarGuard no_developer_tools("PATH", "/no-developer-tools");
        manager.findChild<QPushButton*>("backendManageInstall")->click();
    }
    automation.stop();
    REQUIRE(completed);
    CHECK(maintenance.pending("cpu") == BackendMaintenance::Pending::Install);
    CHECK((std::filesystem::last_write_time(installed) == original_time));
    CHECK_FALSE(maintenance.apply_pending().isEmpty());
    manager.findChild<QPushButton*>("backendCancelPending")->click();
    CHECK_FALSE(maintenance.has_pending());
    maintenance.schedule_remove("all");
    CHECK(std::filesystem::is_regular_file(installed));
    CHECK_FALSE(maintenance.apply_pending().isEmpty());
    maintenance.cancel_pending();
    CHECK(LocalBackendRuntime::available());
    CHECK((std::filesystem::last_write_time(installed) == original_time));
}
#endif

TEST_CASE("Backend catalog binds download URLs to the bundled manifest and includes CPU fallback", "[backend-setup]")
{
    BackendFixture fixture;
    const BackendPackCatalog catalog(fixture.app, "http://localhost:8000/download/backends/");
    #ifdef __APPLE__
    REQUIRE(catalog.packs().size() == 2);
    CHECK(catalog.backend_ids() == QStringList{"cpu", "metal"});
#else
    REQUIRE(catalog.packs().size() == 3);
#endif
    const auto expected = QString::fromLatin1(QCryptographicHash::hash(fixture.manifest, QCryptographicHash::Sha256).toHex());
    CHECK(catalog.build_id() == expected);
    CHECK(catalog.packs()[0].download_url.endsWith("/" + QString::fromLatin1(BackendFixture::architecture) + "/" + expected + "/cpu.zip"));
#ifdef __APPLE__
    CHECK(catalog.packs()[1].id == "metal");
    CHECK(catalog.packs()[1].installed_bytes == 2 * catalog.packs()[0].installed_bytes);
#else
    CHECK(catalog.packs()[1].installed_bytes == 2 * catalog.packs()[0].installed_bytes + 1);
    CHECK(catalog.packs()[1].minimum_cuda_driver == 13000);
#endif
}

TEST_CASE("Backend dialog offers supported hardware and reuses the model download bar style", "[backend-setup][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    BackendSetupDialog cpu(fixture.options("https://example.test/backends"));
    auto* choices = cpu.findChild<QComboBox*>("backendPackCombo");
    REQUIRE(choices);
    REQUIRE(choices->count() == 1);
    CHECK(choices->currentData().toString() == "cpu");
    BackendSetupDialog gpu(fixture.options("https://example.test/backends", {true, true, 13000, true}));
    choices = gpu.findChild<QComboBox*>("backendPackCombo");
#ifdef __APPLE__
    REQUIRE(choices->count() == 2);
    CHECK(choices->currentData().toString() == "metal");
#else
    REQUIRE(choices->count() == 3);
    CHECK(choices->currentData().toString() == "cuda");
#endif
    BackendSetupDialog older_driver(fixture.options("https://example.test/backends", {true, true, 12000, true}));
    auto* fallback_choices = older_driver.findChild<QComboBox*>("backendPackCombo");
    REQUIRE(fallback_choices->count() == 2);
#ifdef __APPLE__
    CHECK(fallback_choices->currentData().toString() == "metal");
#else
    CHECK(fallback_choices->currentData().toString() == "vulkan");
#endif
    QProgressBar reference;
    DownloadProgressStyle::configure(&reference);
    auto* progress = gpu.findChild<QProgressBar*>("backendDownloadProgress");
    REQUIRE(progress);
    CHECK(progress->styleSheet() == reference.styleSheet());
    CHECK(progress->minimumHeight() == reference.minimumHeight());
    CHECK(progress->minimumWidth() == reference.minimumWidth());
}

TEST_CASE("LLM confirmation offers backend setup for local models and respects cancellation", "[backend-setup][gui]")
{
    QtAppContext qt;
    TempDir temp;
    EnvVarGuard configuration("AI_FILE_SORTER_CONFIG_DIR", Utils::path_to_utf8(temp.path()));
    Settings settings;
    const auto original_storage = Utils::get_llm_storage_directory_override();
    const auto restore_storage = qScopeGuard([&] { Utils::set_llm_storage_directory_override(original_storage); });
    settings.set_analyze_images_by_content(false);
    settings.set_llm_storage_dir(Utils::path_to_utf8(temp.path() / "models"));
    const auto model = temp.path() / "model.gguf";
    std::ofstream(model, std::ios::binary) << "GGUF";
    CustomLLM custom;
    custom.name = "Fixture";
    custom.path = Utils::path_to_utf8(model);
    settings.set_active_custom_llm_id(settings.upsert_custom_llm(custom));
    settings.set_llm_choice(LLMChoice::Custom);
    LLMSelectionDialog dialog(settings);
    int offers = 0;
    LLMSelectionDialogTestAccess::set_backend_setup_handler(dialog, [&] { ++offers; return false; });
    dialog.show();
    LLMSelectionDialogTestAccess::confirm(dialog);
    CHECK(offers == 1);
    CHECK(dialog.isVisible());
    CHECK(dialog.result() != QDialog::Accepted);
    LLMSelectionDialogTestAccess::set_backend_setup_handler(dialog, [&] { ++offers; return true; });
    LLMSelectionDialogTestAccess::confirm(dialog);
    CHECK(dialog.result() == QDialog::Accepted);
    settings.set_llm_choice(LLMChoice::Remote_OpenAI);
    settings.set_openai_api_key("fixture");
    LLMSelectionDialog api(settings);
    LLMSelectionDialogTestAccess::set_backend_setup_handler(api, [&] { ++offers; return false; });
    LLMSelectionDialogTestAccess::confirm(api);
    CHECK(offers == 2);
    CHECK(api.result() == QDialog::Accepted);
}

TEST_CASE("Backend setup guidance and actions follow the selected interface language", "[backend-setup][gui][translation]")
{
    QtAppContext qt;
    BackendFixture fixture;
    TranslationManager::instance().set_language(Language::French);
    const auto restore_language = qScopeGuard([] { TranslationManager::instance().set_language(Language::English); });
    BackendSetupDialog dialog(fixture.options("https://example.test/backends"));
    CHECK(dialog.windowTitle() == QStringLiteral("Moteurs des modèles locaux"));
    CHECK(dialog.findChild<QPushButton*>("backendDownloadButton")->text() == QStringLiteral("Télécharger et installer"));
    CHECK(dialog.findChild<QComboBox*>("backendPackCombo")->currentText().contains(QStringLiteral("Processeur")));
    CHECK(dialog.findChild<QPushButton*>("backendRestartButton")->text() == QString::fromUtf8("Redémarrer AI File Sorter"));
    CHECK(QCoreApplication::translate("BackendSetupDialog", "Restart later") == QString::fromUtf8("Redémarrer plus tard"));
    BackendManagementDialog manager(fixture.options("https://example.test/backends"));
    CHECK(manager.windowTitle() == QString::fromUtf8("Gérer les moteurs locaux..."));
    CHECK(manager.findChild<QPushButton*>("backendRecheckHardware")->text() == QString::fromUtf8("Détecter à nouveau le matériel"));
}

TEST_CASE("Explicit CPU setup acknowledges hardware without requesting an immediate upgrade", "[backend-management][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    auto options = fixture.options("https://example.test/backends", {true, true, 13000, true});
    options.preferred_backend = "cpu";
    BackendSetupDialog setup(std::move(options));
    CHECK(setup.findChild<QComboBox*>("backendPackCombo")->currentData().toString() == "cpu");
    BackendMaintenance maintenance(fixture.app, fixture.app);
#ifdef __APPLE__
    CHECK_FALSE(maintenance.observe_hardware("metal,cpu", true));
#else
    CHECK_FALSE(maintenance.observe_hardware("cuda,vulkan,cpu", true));
#endif
}

TEST_CASE("Backend management lists unsupported installs and queues cancellable removal", "[backend-management][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    std::filesystem::create_directories(fixture.app / "lib/ggml/wocuda");
#ifdef __APPLE__
    const QString gpu = "metal";
#else
    const QString gpu = "cuda";
#endif
    std::filesystem::create_directories(fixture.app / "lib/ggml" / BackendMaintenance::runtime_name(gpu).toStdString());
    BackendMaintenance maintenance(fixture.app, fixture.app);
    BackendManagementDialog manager(fixture.options("https://example.test/backends", {false, true, 0}));
    manager.show();
    auto* inventory = manager.findChild<QTreeWidget*>("backendInventory");
    REQUIRE(inventory->topLevelItemCount() == BackendPackCatalog(fixture.app).backend_ids().size());
    inventory->setCurrentItem(inventory->topLevelItem(0));
    CHECK_FALSE(manager.findChild<QPushButton*>("backendManageRemove")->isEnabled());
    inventory->setCurrentItem(inventory->topLevelItem(1));
    CHECK(inventory->currentItem()->text(2) == "Not supported on this computer");
    CHECK_FALSE(manager.findChild<QPushButton*>("backendManageInstall")->isEnabled());
    REQUIRE(manager.findChild<QPushButton*>("backendManageRemove")->isEnabled());
    QTimer confirmation;
    confirmation.setSingleShot(true);
    QObject::connect(&confirmation, &QTimer::timeout, &manager, [] {
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* box = qobject_cast<QMessageBox*>(widget)) box->button(QMessageBox::Yes)->click();
        }
    });
    confirmation.start(0);
    manager.findChild<QPushButton*>("backendManageRemove")->click();
    CHECK(maintenance.pending(gpu) == BackendMaintenance::Pending::Remove);
    CHECK(maintenance.installed(gpu));
    CHECK(manager.findChild<QPushButton*>("backendManagementRestart")->isVisible());
    manager.findChild<QPushButton*>("backendCancelPending")->click();
    CHECK_FALSE(maintenance.has_pending());
    CHECK(maintenance.installed(gpu));
    CHECK_FALSE(manager.findChild<QPushButton*>("backendManagementRestart")->isVisible());
}

TEST_CASE("Backend management opens reinstall setup even when a backend already exists", "[backend-management][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    std::filesystem::create_directories(fixture.app / "lib/ggml/wocuda");
    BackendManagementDialog manager(fixture.options("https://example.test/backends"));
    auto* inventory = manager.findChild<QTreeWidget*>("backendInventory");
    inventory->setCurrentItem(inventory->topLevelItem(0));
    CHECK(manager.findChild<QPushButton*>("backendManageInstall")->text() == "Reinstall...");
    bool opened = false;
    QTimer dismissal;
    dismissal.setSingleShot(true);
    QObject::connect(&dismissal, &QTimer::timeout, &manager, [&] {
        for (auto* child : manager.findChildren<QDialog*>()) {
            if (auto* setup = dynamic_cast<BackendSetupDialog*>(child)) {
                opened = true;
                CHECK_FALSE(setup->installation_ready());
                CHECK(setup->findChild<QComboBox*>("backendPackCombo")->currentData().toString() == "cpu");
                setup->close();
            }
        }
    });
    dismissal.start(0);
    manager.findChild<QPushButton*>("backendManageInstall")->click();
    CHECK(opened);
    CHECK_FALSE(manager.restart_requested());
}

#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
TEST_CASE("Deferred backend setup stages a verified offline pack without changing active files", "[backend-management][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    const auto marker = fixture.app / "lib/ggml/wocuda/old-runtime-marker";
    std::filesystem::create_directories(marker);
    auto options = fixture.options("https://unavailable.invalid/backends");
    options.force_reinstall = true;
    options.defer_installation = true;
    BackendSetupDialog setup(std::move(options));
    setup.show();
    BackendSetupDialogTestAccess::install_archive(setup, fixture.archive);
    REQUIRE(wait_until([&] { return setup.installation_ready(); }));
    BackendMaintenance maintenance(fixture.app, fixture.app);
    CHECK(maintenance.pending("cpu") == BackendMaintenance::Pending::Install);
    CHECK(std::filesystem::exists(marker));
    CHECK_FALSE(std::filesystem::exists(fixture.app / "lib/ggml/wocuda" / BackendFixture::library_name));
    setup.findChild<QPushButton*>("backendRestartButton")->click();
    CHECK(setup.restart_requested());
    REQUIRE(maintenance.apply_pending().isEmpty());
    CHECK_FALSE(std::filesystem::exists(marker));
    CHECK(std::filesystem::exists(fixture.app / "lib/ggml/wocuda" / BackendFixture::library_name));
}

TEST_CASE("Backend dialog downloads verifies and installs a CPU pack without a terminal", "[backend-setup][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    BackendHttpServer server(fixture.zip_bytes);
    BackendSetupDialog dialog(fixture.options(server.base_url()));
    dialog.show();
    dialog.findChild<QPushButton*>("backendDownloadButton")->click();
    auto* progress = dialog.findChild<QProgressBar*>("backendDownloadProgress");
    REQUIRE(wait_until([&] { return progress->value() > 0 && progress->value() < 100; }));
    const auto preview = qEnvironmentVariable("AIFS_BACKEND_SETUP_PREVIEW");
    if (!preview.isEmpty()) dialog.grab().save(preview);
    REQUIRE(wait_until([&] { return dialog.installation_ready(); }));
    if (!preview.isEmpty()) dialog.grab().save(preview + ".complete.png");
    CHECK(progress->value() == 100);
    fixture.apply_native_pending();
    CHECK(std::filesystem::file_size(fixture.app / "lib/ggml/wocuda" / BackendFixture::library_name) == kFixturePayloadBytes);
    CHECK(server.last_path.endsWith("/cpu.zip"));
    CHECK(dialog.findChild<QLabel*>("backendSetupStatus")->text().contains("Restart"));
    CHECK(dialog.findChild<QPushButton*>("backendRestartButton")->isVisible());
    CHECK(dialog.findChild<QPushButton*>("backendRestartButton")->text() == "Restart AI File Sorter");
    auto* later = dialog.findChild<QPushButton*>("backendRestartLaterButton");
    CHECK(later->text() == "Restart later");
    later->click();
    CHECK(dialog.result() == QDialog::Accepted);
    CHECK_FALSE(dialog.restart_requested());
}

TEST_CASE("Backend dialog cancels a stalled header request and preserves the API selection workflow", "[backend-setup][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    BackendHttpServer server(fixture.zip_bytes);
    server.hold_headers = true;
    BackendSetupDialog dialog(fixture.options(server.base_url()));
    dialog.show();
    dialog.findChild<QPushButton*>("backendDownloadButton")->click();
    REQUIRE(wait_until([&] { return server.requests > 0; }));
    dialog.close();
    REQUIRE(wait_until([&] { return !dialog.isVisible(); }));
    CHECK_FALSE(dialog.installation_ready());
    CHECK_FALSE(std::filesystem::exists(fixture.app / "lib/ggml/wocuda" / BackendFixture::library_name));
    CHECK(dialog.result() == QDialog::Rejected);
}

TEST_CASE("Backend dialog rejects a corrupted pack and can retry a repaired download", "[backend-setup][gui]")
{
    QtAppContext qt;
    BackendFixture corrupt(true);
    BackendFixture correct;
    BackendHttpServer server(corrupt.zip_bytes);
    BackendSetupDialog dialog(corrupt.options(server.base_url()));
    dialog.show();
    auto* download = dialog.findChild<QPushButton*>("backendDownloadButton");
    auto* status = dialog.findChild<QLabel*>("backendSetupStatus");
    download->click();
    REQUIRE(wait_until([&] { return download->isEnabled() && status->text().contains("checksum mismatch"); }));
    CHECK_FALSE(dialog.installation_ready());
    CHECK_FALSE(std::filesystem::exists(corrupt.app / "lib/ggml/wocuda" / BackendFixture::library_name));
    server.body = correct.zip_bytes;
    download->click();
    REQUIRE(wait_until([&] { return dialog.installation_ready(); }));
    corrupt.apply_native_pending();
    CHECK(std::filesystem::file_size(corrupt.app / "lib/ggml/wocuda" / BackendFixture::library_name) == kFixturePayloadBytes);
}

TEST_CASE("Backend dialog installs a matching offline ZIP with no network request", "[backend-setup][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    BackendSetupDialog dialog(fixture.options("https://unavailable.invalid/backends"));
    dialog.show();
    BackendSetupDialogTestAccess::install_archive(dialog, fixture.archive);
    REQUIRE(wait_until([&] { return dialog.installation_ready(); }));
    fixture.apply_native_pending();
    CHECK(std::filesystem::exists(fixture.app / "lib/ggml/wocuda" / BackendFixture::library_name));
}

TEST_CASE("Backend dialog installs outside the application directory", "[backend-setup][gui]")
{
    QtAppContext qt;
    BackendFixture fixture;
    auto options = fixture.options("https://unavailable.invalid/backends");
    options.runtime_directory = fixture.temp.path() / "per-user backends";
    const auto destination = options.runtime_directory;
    BackendSetupDialog dialog(std::move(options));
    BackendSetupDialogTestAccess::install_archive(dialog, fixture.archive);
    REQUIRE(wait_until([&] { return dialog.installation_ready(); }));
    fixture.apply_native_pending(destination);
    CHECK(std::filesystem::exists(destination / "lib/ggml/wocuda" / BackendFixture::library_name));
    CHECK_FALSE(std::filesystem::exists(fixture.app / "lib/ggml/wocuda" / BackendFixture::library_name));
}

TEST_CASE("Backend restart choice reaches the model selection settings owner", "[backend-setup][gui][application-restart]")
{
    QtAppContext qt;
    BackendFixture fixture;
    EnvVarGuard profile("AI_FILE_SORTER_CONFIG_DIR", Utils::path_to_utf8(fixture.temp.path() / "profile"));
    Settings settings;
    settings.set_analyze_images_by_content(false);
    const auto model = fixture.temp.path() / "fixture.gguf";
    std::ofstream(model, std::ios::binary) << "GGUF";
    CustomLLM custom;
    custom.name = "Restart fixture";
    custom.path = Utils::path_to_utf8(model);
    settings.set_active_custom_llm_id(settings.upsert_custom_llm(custom));
    settings.set_llm_choice(LLMChoice::Custom);
    BackendSetupDialog setup(fixture.options("https://unavailable.invalid/backends"));
    setup.show();
    CHECK_FALSE(setup.findChild<QPushButton*>("backendRestartButton")->isVisible());
    BackendSetupDialogTestAccess::install_archive(setup, fixture.archive);
    REQUIRE(wait_until([&] { return setup.installation_ready(); }));
    setup.findChild<QPushButton*>("backendRestartButton")->click();
    CHECK(setup.result() == QDialog::Accepted);
    CHECK(setup.restart_requested());
    LLMSelectionDialog selection(settings);
    LLMSelectionDialogTestAccess::set_backend_setup_handler(selection, [&] {
        return LLMSelectionDialogTestAccess::apply_backend_setup_result(selection, setup, setup.result());
    });
    LLMSelectionDialogTestAccess::confirm(selection);
    CHECK(selection.result() == QDialog::Accepted);
    CHECK(selection.restart_requested());
}
#endif
