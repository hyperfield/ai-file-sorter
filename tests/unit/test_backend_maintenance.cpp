#include "BackendMaintenance.hpp"
#include "BackendHardwarePolicy.hpp"
#include "BackendPackCatalog.hpp"
#include "TestHelpers.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <catch2/catch_test_macros.hpp>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace {
class MaintenanceFixture {
public:
    TempDir temporary;
    std::filesystem::path app = temporary.path() / "app";
    std::filesystem::path root = temporary.path() / "storage";
    BackendMaintenance maintenance{app, root};
    const QByteArray data{"verified-runtime"};
    QByteArray manifest;

    MaintenanceFixture()
    {
        std::filesystem::create_directories(app);
        const QJsonArray entries{QJsonObject{{"name", "fixture.bin"}, {"size", data.size()},
            {"sha256", QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex())}}};
        manifest = QJsonDocument(QJsonObject{{"schema_version", 1}, {"architecture", "windows-x64"},
            {"runtimes", QJsonObject{{"wocuda", entries}, {"wcuda", entries}, {"wvulkan", entries}}}}).toJson();
        write(app / "BackendPacks.json", manifest);
    }

    static void write(const std::filesystem::path& path, const QByteArray& data)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file.write(data.constData(), data.size());
        if (!file) throw std::runtime_error("Cannot write maintenance fixture.");
    }

    static QByteArray read(const std::filesystem::path& path)
    {
        QFile file(QString::fromStdString(Utils::path_to_utf8(path)));
        if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read maintenance fixture.");
        return file.readAll();
    }

    std::filesystem::path runtime(const QString& id) const
    {
        return root / "lib/ggml" / BackendMaintenance::runtime_name(id).toStdString();
    }

    void installed(const QString& id) const { write(runtime(id) / "fixture.bin", "original-runtime"); }

    std::filesystem::path stage(const QString& id)
    {
        const auto directory = maintenance.create_staging_directory();
        for (const auto& backend : QStringList{"cpu", id})
            write(directory / "lib/ggml" / BackendMaintenance::runtime_name(backend).toStdString() / "fixture.bin", data);
        maintenance.schedule_install(id, directory);
        return directory;
    }
};
}

TEST_CASE("Backend maintenance applies verified replacements only on the next launch", "[backend-management]")
{
    MaintenanceFixture fixture;
    fixture.installed("cpu");
    MaintenanceFixture::write(fixture.root / "models/local.gguf", "keep-model");
    MaintenanceFixture::write(fixture.root / "config.ini", "keep-settings");
    fixture.stage("vulkan");
    CHECK(fixture.maintenance.pending("cpu") == BackendMaintenance::Pending::Install);
    CHECK(fixture.maintenance.pending("vulkan") == BackendMaintenance::Pending::Install);
    CHECK(MaintenanceFixture::read(fixture.runtime("cpu") / "fixture.bin") == "original-runtime");
    CHECK_FALSE(fixture.maintenance.installed("vulkan"));
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    CHECK(MaintenanceFixture::read(fixture.runtime("vulkan") / "fixture.bin") == fixture.data);
    CHECK(MaintenanceFixture::read(fixture.runtime("cpu") / "fixture.bin") == fixture.data);
    CHECK(MaintenanceFixture::read(fixture.root / "models/local.gguf") == "keep-model");
    CHECK(MaintenanceFixture::read(fixture.root / "config.ini") == "keep-settings");
    CHECK_FALSE(fixture.maintenance.has_pending());
}

TEST_CASE("Backend removal retains CPU fallback and supports removal of all runtimes", "[backend-management]")
{
    MaintenanceFixture fixture;
    fixture.installed("cpu");
    fixture.installed("cuda");
    fixture.installed("vulkan");
    CHECK_THROWS(fixture.maintenance.schedule_remove("cpu"));
    CHECK_FALSE(fixture.maintenance.has_pending());
    fixture.maintenance.schedule_remove("cuda");
    CHECK(fixture.maintenance.installed("cuda"));
    fixture.maintenance.cancel_pending();
    CHECK(fixture.maintenance.installed("cuda"));
    CHECK_FALSE(fixture.maintenance.has_pending());
    fixture.maintenance.schedule_remove("cuda");
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    CHECK_FALSE(fixture.maintenance.installed("cuda"));
    CHECK(fixture.maintenance.installed("cpu"));
    CHECK(fixture.maintenance.installed("vulkan"));
    fixture.maintenance.schedule_remove("all");
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    for (const auto& id : BackendMaintenance::backend_ids()) CHECK_FALSE(fixture.maintenance.installed(id));
}

TEST_CASE("Queued backend verification failures preserve existing files and allow retry", "[backend-management]")
{
    MaintenanceFixture fixture;
    fixture.installed("cpu");
    const auto stage = fixture.stage("cpu");
    const auto payload = stage / "lib/ggml/wocuda/fixture.bin";
    MaintenanceFixture::write(payload, "corrupt-runtime");
    CHECK_FALSE(fixture.maintenance.apply_pending().isEmpty());
    CHECK(MaintenanceFixture::read(fixture.runtime("cpu") / "fixture.bin") == "original-runtime");
    CHECK(fixture.maintenance.has_pending());
    MaintenanceFixture::write(payload, fixture.data);
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    CHECK(MaintenanceFixture::read(fixture.runtime("cpu") / "fixture.bin") == fixture.data);
}

TEST_CASE("Backend maintenance respects active runtime locks", "[backend-management]")
{
    MaintenanceFixture fixture;
    fixture.installed("cpu");
    fixture.maintenance.schedule_remove("all");
    const auto lock_file = fixture.root / "backend-install.lock";
#ifdef _WIN32
    const auto lock = CreateFileW(lock_file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(lock != INVALID_HANDLE_VALUE);
#else
    const int lock = open(lock_file.c_str(), O_CREAT | O_RDONLY | O_CLOEXEC, 0600);
    REQUIRE(lock >= 0);
    REQUIRE(flock(lock, LOCK_SH | LOCK_NB) == 0);
#endif
    CHECK_FALSE(fixture.maintenance.apply_pending().isEmpty());
    CHECK(fixture.maintenance.installed("cpu"));
#ifdef _WIN32
    CloseHandle(lock);
#else
    close(lock);
#endif
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    CHECK_FALSE(fixture.maintenance.installed("cpu"));
}

TEST_CASE("Interrupted backend publication recovers its original runtimes and retries", "[backend-management]")
{
    MaintenanceFixture fixture;
    fixture.installed("cpu");
    const auto stage = fixture.stage("cpu");
    const auto previous = fixture.root / ".backend-maintenance/previous";
    std::filesystem::create_directories(previous);
    const auto fingerprint = QString::fromLatin1(QCryptographicHash::hash(fixture.manifest, QCryptographicHash::Sha256).toHex());
    MaintenanceFixture::write(previous / "journal.json", QJsonDocument(QJsonObject{{"schema_version", 1}, {"build_id", fingerprint},
        {"changes", QJsonObject{{"cpu", QString::fromStdString(stage.filename().string())}}}, {"originals", QJsonObject{{"cpu", true}}}}).toJson());
    std::filesystem::rename(fixture.runtime("cpu"), previous / "cpu");
    std::filesystem::rename(stage / "lib/ggml/wocuda", fixture.runtime("cpu"));
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    CHECK(MaintenanceFixture::read(fixture.runtime("cpu") / "fixture.bin") == fixture.data);
    CHECK_FALSE(std::filesystem::exists(previous));
    CHECK_FALSE(fixture.maintenance.has_pending());
}

TEST_CASE("Backend management rejects unsafe destinations and release mismatches", "[backend-management]")
{
    MaintenanceFixture fixture;
    fixture.installed("cpu");
    CHECK_THROWS(fixture.maintenance.schedule_remove("../models"));
    CHECK_THROWS(fixture.maintenance.schedule_install("cpu", fixture.root / "models"));
    fixture.maintenance.schedule_remove("all");
    MaintenanceFixture::write(fixture.app / "BackendPacks.json", fixture.manifest + " ");
    CHECK_FALSE(fixture.maintenance.apply_pending().isEmpty());
    CHECK(fixture.maintenance.installed("cpu"));
    CHECK(fixture.maintenance.has_pending());
}

TEST_CASE("Hardware changes offer backend management once without nagging API users", "[backend-management]")
{
    MaintenanceFixture fixture;
    const BackendPackCatalog catalog(fixture.app);
    CHECK_FALSE(BackendHardwarePolicy::needs_attention(fixture.maintenance, catalog, {true, true, 13000}));
    fixture.installed("cpu");
    CHECK(BackendHardwarePolicy::needs_attention(fixture.maintenance, catalog, {true, true, 13000}));
    CHECK(fixture.maintenance.observe_hardware("cuda,vulkan,cpu", true));
    CHECK_FALSE(fixture.maintenance.observe_hardware("cuda,vulkan,cpu", true));
    fixture.installed("cuda");
    CHECK_FALSE(BackendHardwarePolicy::needs_attention(fixture.maintenance, catalog, {true, true, 13000}));
    CHECK(BackendHardwarePolicy::needs_attention(fixture.maintenance, catalog, {false, true, 0}));
    CHECK(fixture.maintenance.observe_hardware("vulkan,cpu", true));
    CHECK_FALSE(fixture.maintenance.observe_hardware("vulkan,cpu", true));
}
