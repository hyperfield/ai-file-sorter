#include "BackendArchiveInstaller.hpp"
#include "BackendMaintenance.hpp"
#include "BackendInstallPaths.hpp"
#include "BackendPackCatalog.hpp"
#include "TestHelpers.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <catch2/catch_test_macros.hpp>
#include <zip.h>

namespace {
class ArchiveFixture {
public:
    TempDir temporary;
    std::filesystem::path app = temporary.path() / "app";
    std::filesystem::path archive = temporary.path() / "backend.zip";
    std::filesystem::path manifest = app / "BackendPacks.json";
    BackendMaintenance maintenance{app, temporary.path() / Utils::utf8_to_path("profile été 東京")};
    QByteArray payload{"signed-byte-identity-fixture"};
    QJsonObject metadata;
    std::atomic<bool> cancelled{false};

    ArchiveFixture()
    {
#ifdef __APPLE__
#if defined(__arm64__)
        const QString architecture = "macos-arm64";
#else
        const QString architecture = "macos-x64";
#endif
#elif defined(_WIN32)
        const QString architecture = "windows-x64";
#elif defined(__aarch64__)
        const QString architecture = "linux-arm64";
#else
        const QString architecture = "linux-x64";
#endif
        const QJsonArray entries{QJsonObject{{"name", "fixture.dylib"}, {"size", payload.size()},
            {"sha256", QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex())}}};
        metadata = {{"schema_version", 1}, {"architecture", architecture},
                    {"runtimes", QJsonObject{{"wocuda", entries}, {"wmetal", entries}}}};
        write_manifest();
        write_archive();
    }

    void write_manifest() const
    {
        std::filesystem::create_directories(app);
        QFile file(QString::fromStdString(Utils::path_to_utf8(manifest)));
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.write(QJsonDocument(metadata).toJson()) > 0);
    }

    void write_archive(const QStringList& names = {"wocuda/fixture.dylib"}, bool symlink = false) const
    {
        int error = 0;
        zip_t* output = zip_open(Utils::path_to_utf8(archive).c_str(), ZIP_CREATE | ZIP_TRUNCATE, &error);
        REQUIRE(output);
        for (const auto& name : names) {
            auto* source = zip_source_buffer(output, payload.constData(), payload.size(), 0);
            REQUIRE(source);
            const auto index = zip_file_add(output, name.toUtf8().constData(), source, ZIP_FL_ENC_UTF_8);
            REQUIRE(index >= 0);
            if (symlink) REQUIRE(zip_file_set_external_attributes(output, index, 0, ZIP_OPSYS_UNIX, 0120777u << 16) == 0);
        }
        REQUIRE(zip_close(output) == 0);
    }

    std::filesystem::path prepare(const QString& backend = "cpu")
    {
        const auto stage = maintenance.create_staging_directory();
        BackendArchiveInstaller::prepare(archive, manifest, stage, backend, cancelled);
        return stage;
    }
};
}

TEST_CASE("Native backend ZIP preparation verifies bytes and queues publication", "[backend-setup][backend-management][backend-archive]")
{
    ArchiveFixture fixture;
    const auto stage = fixture.prepare();
    CHECK_FALSE(fixture.maintenance.installed("cpu"));
    fixture.maintenance.schedule_install("cpu", stage);
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    QFile installed(QString::fromStdString(Utils::path_to_utf8(fixture.maintenance.runtime_directory() / "lib/ggml/wocuda/fixture.dylib")));
    REQUIRE(installed.open(QIODevice::ReadOnly));
    CHECK(installed.readAll() == fixture.payload);
}

TEST_CASE("Native backend ZIP preparation rejects tampering and unsafe entries", "[backend-setup][backend-archive]")
{
    ArchiveFixture fixture;
    SECTION("changed signed bytes") { fixture.payload[0] = 'X'; fixture.write_archive(); }
    SECTION("extra file") { fixture.write_archive({"wocuda/fixture.dylib", "extra"}); }
    SECTION("missing file") { fixture.write_archive({}); }
    SECTION("traversal") { fixture.write_archive({"../outside"}); }
    SECTION("absolute path") { fixture.write_archive({"/outside"}); }
    SECTION("symlink") { fixture.write_archive({"wocuda/fixture.dylib"}, true); }
    SECTION("architecture mismatch") { fixture.metadata["architecture"] = "other"; fixture.write_manifest(); }
    SECTION("duplicate metadata") {
        auto runtimes = fixture.metadata["runtimes"].toObject();
        auto entries = runtimes["wocuda"].toArray(); entries.append(entries.first());
        runtimes["wocuda"] = entries; fixture.metadata["runtimes"] = runtimes; fixture.write_manifest();
    }
    CHECK_THROWS(fixture.prepare());
    CHECK_FALSE(fixture.maintenance.has_pending());
    CHECK_FALSE(fixture.maintenance.installed("cpu"));
    CHECK_FALSE(std::filesystem::exists(fixture.temporary.path() / "outside"));
}

TEST_CASE("Native backend preparation respects cancellation and empty staging ownership", "[backend-setup][backend-archive]")
{
    ArchiveFixture fixture;
    fixture.cancelled = true;
    CHECK_THROWS(fixture.prepare());
    fixture.cancelled = false;
    const auto stage = fixture.maintenance.create_staging_directory();
    std::ofstream(stage / "existing") << "keep";
    CHECK_THROWS(BackendArchiveInstaller::prepare(fixture.archive, fixture.manifest, stage, "cpu", fixture.cancelled));
    CHECK(std::filesystem::exists(stage / "existing"));
}

#ifdef __APPLE__
TEST_CASE("macOS backend manifests resolve from sealed Resources after bundle relocation", "[backend-setup][backend-management]")
{
    ArchiveFixture fixture;
    const auto bundle = fixture.temporary.path() / "Fixture.app";
    const auto executable_directory = bundle / "Contents/MacOS";
    const auto resources = bundle / "Contents/Resources";
    std::filesystem::create_directories(executable_directory);
    std::filesystem::create_directories(resources);
    std::filesystem::copy_file(fixture.manifest, resources / "BackendPacks.json");
    CHECK(BackendInstallPaths::manifest_path(executable_directory) == resources / "BackendPacks.json");
    const BackendPackCatalog before(executable_directory);
    const auto moved = fixture.temporary.path() / Utils::utf8_to_path("relocated été 東京.app");
    std::filesystem::rename(bundle, moved);
    const auto moved_executable = moved / "Contents/MacOS";
    const BackendPackCatalog after(moved_executable);
    CHECK(before.build_id() == after.build_id());
    CHECK(BackendInstallPaths::manifest_path(moved_executable) == moved / "Contents/Resources/BackendPacks.json");
#ifdef AI_FILE_SORTER_LIGHT_USER_BACKENDS
    EnvVarGuard profile("AI_FILE_SORTER_CONFIG_DIR", Utils::path_to_utf8(fixture.temporary.path() / "profile"));
    const auto root = BackendInstallPaths::root(moved_executable);
    CHECK(root == std::filesystem::weakly_canonical(fixture.temporary.path() / "profile/backends" / before.build_id().toStdString()));
#endif
}

TEST_CASE("Native Metal archive retains CPU fallback through deferred maintenance", "[backend-management][backend-archive]")
{
    ArchiveFixture fixture;
    fixture.write_archive({"wocuda/fixture.dylib", "wmetal/fixture.dylib"});
    const auto stage = fixture.prepare("metal");
    fixture.maintenance.schedule_install("metal", stage);
    CHECK(fixture.maintenance.pending("cpu") == BackendMaintenance::Pending::Install);
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    CHECK_THROWS(fixture.maintenance.schedule_remove("cpu"));
    fixture.maintenance.schedule_remove("metal");
    fixture.maintenance.cancel_pending();
    CHECK(fixture.maintenance.installed_after_restart("metal"));
    fixture.maintenance.schedule_remove("all");
    REQUIRE(fixture.maintenance.apply_pending().isEmpty());
    CHECK_FALSE(fixture.maintenance.installed("metal"));
    CHECK_FALSE(fixture.maintenance.installed("cpu"));
}
#endif
