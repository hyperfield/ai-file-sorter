#include <catch2/catch_test_macros.hpp>

#include "Settings.hpp"
#include "UpdateFeed.hpp"
#include "UpdateInstaller.hpp"
#include "UpdateInstallerTestAccess.hpp"
#include "TestHelpers.hpp"

#include <QCryptographicHash>
#include <QTcpServer>
#include <QTcpSocket>
#include <future>
#include <memory>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include <zip.h>

namespace {

std::string sha256_hex(std::string_view payload)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(payload.data(), static_cast<qsizetype>(payload.size()));
    return hash.result().toHex().toStdString();
}

std::string read_file(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void create_zip_archive(const std::filesystem::path& archive_path,
                        const std::vector<std::pair<std::string, std::string>>& entries)
{
    int error_code = 0;
    zip_t* archive = zip_open(archive_path.string().c_str(), ZIP_CREATE | ZIP_TRUNCATE, &error_code);
    REQUIRE(archive != nullptr);

    for (const auto& [name, payload] : entries) {
        zip_source_t* source = zip_source_buffer(archive,
                                                 payload.data(),
                                                 static_cast<zip_uint64_t>(payload.size()),
                                                 0);
        REQUIRE(source != nullptr);
        const zip_int64_t index = zip_file_add(archive,
                                               name.c_str(),
                                               source,
                                               ZIP_FL_OVERWRITE | ZIP_FL_ENC_UTF_8);
        REQUIRE(index >= 0);
    }

    REQUIRE(zip_close(archive) == 0);
}

} // namespace

TEST_CASE("UpdateFeed accepts the pre-release feed with no published updates", "[update-feed]") {
    for (const auto platform : {UpdateFeed::Platform::Windows, UpdateFeed::Platform::MacOS, UpdateFeed::Platform::Linux}) {
        CHECK_FALSE(UpdateFeed::parse_for_platform(R"({"update":{}})", platform));
    }
}

TEST_CASE("UpdateInstaller verifies a live download without launching it", "[.updater-live]")
{
    const char* installer_url = std::getenv("AI_FILE_SORTER_TEST_INSTALLER_URL");
    const char* installer_sha256 = std::getenv("AI_FILE_SORTER_TEST_INSTALLER_SHA256");
    if (!installer_url || !*installer_url || !installer_sha256 || !*installer_sha256) {
        SKIP("Set AI_FILE_SORTER_TEST_INSTALLER_URL and AI_FILE_SORTER_TEST_INSTALLER_SHA256");
    }

    TempDir config_dir;
    EnvVarGuard config_guard("AI_FILE_SORTER_CONFIG_DIR", config_dir.path().string());
    Settings settings;
    bool launch_called = false;
    UpdateInstaller installer(settings, {}, [&](const std::filesystem::path&) {
        launch_called = true;
        return false;
    });
    UpdateInfo info;
    info.current_version = "0.0.0-validation";
    info.installer_url = installer_url;
    info.installer_sha256 = installer_sha256;

    const auto accepted = installer.prepare(info);
    INFO(accepted.message);
    REQUIRE(accepted.status == UpdatePreparationResult::Status::Ready);
    CHECK(std::filesystem::is_regular_file(accepted.installer_path));
    CHECK(std::filesystem::file_size(accepted.installer_path) > 0);

    // Reuse the same URL with a deliberately wrong digest to exercise rejection
    // of both the previously cached package and the subsequent real download.
    info.installer_sha256 = std::string(64, '0');
    const auto rejected = installer.prepare(info);
    CHECK(rejected.status == UpdatePreparationResult::Status::Failed);
    CHECK(rejected.message.find("SHA-256") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists(accepted.installer_path));
    CHECK_FALSE(launch_called);
}

TEST_CASE("UpdateFeed selects the correct platform stream") {
    const std::string json = R"json(
        {
            "update": {
                "windows": {
                    "current_version": "1.8.0",
                    "min_version": "1.7.0",
                    "download_url": "https://filesorter.app/windows",
                    "changelog": [
                        "Improved installer reliability",
                        "Added clearer update prompts"
                    ],
                    "installer_url": "https://filesorter.app/aifs-1.8.0.exe",
                    "installer_sha256": "ABCDEF"
                },
                "macos": {
                    "current_version": "1.8.1",
                    "min_version": "1.6.0",
                    "download_url": "https://filesorter.app/macos"
                },
                "linux": {
                    "current_version": "1.8.2",
                    "min_version": "1.5.0",
                    "download_url": "https://filesorter.app/linux"
                }
            }
        }
    )json";

    const auto windows = UpdateFeed::parse_for_platform(json, UpdateFeed::Platform::Windows);
    REQUIRE(windows.has_value());
    const std::vector<std::string> expected_windows_changelog = {
        "Improved installer reliability",
        "Added clearer update prompts"
    };
    CHECK(windows->current_version == "1.8.0");
    CHECK(windows->min_version == "1.7.0");
    CHECK(windows->download_url == "https://filesorter.app/windows");
    CHECK(windows->installer_url == "https://filesorter.app/aifs-1.8.0.exe");
    CHECK(windows->installer_sha256 == "abcdef");
    CHECK(windows->changelog_items == expected_windows_changelog);

    const auto macos = UpdateFeed::parse_for_platform(json, UpdateFeed::Platform::MacOS);
    REQUIRE(macos.has_value());
    CHECK(macos->current_version == "1.8.1");
    CHECK(macos->download_url == "https://filesorter.app/macos");
    CHECK(macos->installer_url.empty());

    const auto linux = UpdateFeed::parse_for_platform(json, UpdateFeed::Platform::Linux);
    REQUIRE(linux.has_value());
    CHECK(linux->current_version == "1.8.2");
    CHECK(linux->download_url == "https://filesorter.app/linux");
}

TEST_CASE("UpdateFeed keeps Windows Light editions on their own update streams", "[updater]") {
    using Platform = UpdateFeed::Platform;
    const std::string json = R"json({"update": {
        "windows": {"current_version": "2.1.2", "installer_url": "https://filesorter.app/Full.zip"},
        "windows_light": {"current_version": "2.1.2", "installer_url": "https://filesorter.app/Light.zip",
            "installer_sha256": "ABCDEF"},
        "windows_light_portable": {"current_version": "2.1.2",
            "download_url": "https://filesorter.app/Light_Portable.zip",
            "installer_url": "https://filesorter.app/Light.zip"}
    }})json";

    const auto full = UpdateFeed::parse_for_platform(json, Platform::Windows);
    REQUIRE(full);
    CHECK(full->installer_url == "https://filesorter.app/Full.zip");

    const auto light = UpdateFeed::parse_for_platform(json, Platform::WindowsLight);
    REQUIRE(light);
    CHECK(light->installer_url == "https://filesorter.app/Light.zip");
    CHECK(light->installer_sha256 == "abcdef");

    const auto portable = UpdateFeed::parse_for_platform(json, Platform::WindowsLightPortable);
    REQUIRE(portable);
    CHECK(portable->download_url == "https://filesorter.app/Light_Portable.zip");
    CHECK_FALSE(portable->has_direct_installer());

    const std::string full_only = R"json({"update": {
        "current_version": "2.1.2", "download_url": "https://filesorter.app/download/",
        "windows": {"current_version": "2.1.2", "installer_url": "https://filesorter.app/Full.zip"}
    }})json";
    CHECK_FALSE(UpdateFeed::parse_for_platform(full_only, Platform::WindowsLight));
    CHECK_FALSE(UpdateFeed::parse_for_platform(full_only, Platform::WindowsLightPortable));
}

TEST_CASE("UpdateFeed falls back to the legacy single-stream schema") {
    const std::string json = R"json(
        {
            "update": {
                "current_version": "1.7.1",
                "min_version": "1.6.0",
                "download_url": "https://filesorter.app/download"
            }
        }
    )json";

    const auto info = UpdateFeed::parse_for_platform(json, UpdateFeed::Platform::Windows);
    REQUIRE(info.has_value());
    CHECK(info->current_version == "1.7.1");
    CHECK(info->min_version == "1.6.0");
    CHECK(info->download_url == "https://filesorter.app/download");
}

TEST_CASE("UpdateFeed normalizes changelog items from text feeds") {
    const std::string json = R"json(
        {
            "update": {
                "current_version": "1.7.2",
                "min_version": "1.6.0",
                "download_url": "https://filesorter.app/download",
                "changelog": "- Fixed Linux updater selection\n\u2022 Added cache maintenance tools\n\n* Improved model defaults"
            }
        }
    )json";

    const auto info = UpdateFeed::parse_for_platform(json, UpdateFeed::Platform::Linux);
    REQUIRE(info.has_value());
    const std::vector<std::string> expected_changelog = {
        "Fixed Linux updater selection",
        "Added cache maintenance tools",
        "Improved model defaults"
    };
    CHECK(info->changelog_items == expected_changelog);
}

/** @brief Reply to a bounded sequence of loopback HTTP requests and record their range headers. */
std::vector<QByteArray> serve_update(std::promise<quint16> port,
                                    const std::vector<QByteArray>& replies)
{
    QTcpServer server;
    const bool listening = server.listen(QHostAddress::LocalHost);
    port.set_value(server.serverPort());
    std::vector<QByteArray> requests;
    for (const auto& reply : replies) {
        if (!listening || !server.waitForNewConnection(4000)) break;
        std::unique_ptr<QTcpSocket> socket(server.nextPendingConnection());
        QByteArray request;
        while (!request.contains("\r\n\r\n")) {
            if (!socket->bytesAvailable() && !socket->waitForReadyRead(3000)) return requests;
            request += socket->readAll();
        }
        requests.push_back(request.toLower());
        socket->write("HTTP/1.1 " + reply.left(reply.indexOf("\n\n")) + "\r\nConnection: close\r\n\r\n"
                      + reply.mid(reply.indexOf("\n\n") + 2));
        socket->waitForBytesWritten(3000);
        socket->disconnectFromHost();
    }
    return requests;
}

TEST_CASE("UpdateInstaller safely resumes an interrupted HTTP download", "[updater][resume]")
{
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());
    Settings settings;
    UpdateInstaller installer(settings);
    const QByteArray full = "200 OK\r\nContent-Length: 8\n\nabcdefgh";
    std::vector<QByteArray> replies{"200 OK\r\nContent-Length: 8\n\nabc"};
    SECTION("append only the missing bytes") {
        replies.emplace_back("206 Partial Content\r\nContent-Range: bytes 3-7/8\r\nContent-Length: 5\n\ndefgh");
    }
    SECTION("overwrite when the server ignores Range") {
        replies.push_back(full);
    }
    SECTION("retry without Range after an invalid offset") {
        replies.emplace_back("206 Partial Content\r\nContent-Range: bytes 2-7/8\r\nContent-Length: 6\n\ncdefgh");
        replies.push_back(full);
    }
    SECTION("retry without Range after an unsatisfiable request") {
        replies.emplace_back("416 Range Not Satisfiable\r\nContent-Range: bytes */8\r\nContent-Length: 0\n\n");
        replies.push_back(full);
    }
    std::promise<quint16> port;
    auto listening = port.get_future();
    auto server = std::async(std::launch::async, serve_update, std::move(port), replies);
    UpdateInfo info;
    info.installer_url = "http://127.0.0.1:" + std::to_string(listening.get()) + "/setup.exe";
    info.installer_sha256 = sha256_hex("abcdefgh");
    const auto interrupted = installer.prepare(info);
    CHECK(interrupted.status == UpdatePreparationResult::Status::Failed);
    const auto result = installer.prepare(info);
    const auto requests = server.get();
    REQUIRE(requests.size() == replies.size());
    CHECK_FALSE(requests[0].contains("\r\nrange:"));
    CHECK(requests[1].contains("\r\nrange: bytes=3-\r\n"));
    if (requests.size() == 3) CHECK_FALSE(requests[2].contains("\r\nrange:"));
    INFO(result.message);
    REQUIRE(result.status == UpdatePreparationResult::Status::Ready);
    CHECK(read_file(result.installer_path) == "abcdefgh");
}

TEST_CASE("UpdateInstaller downloads, verifies, and reuses a cached installer") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    const std::string payload = "signed-installer-payload";
    const std::string expected_sha256 = sha256_hex(payload);

    int download_calls = 0;
    std::filesystem::path prepared_path;
    std::filesystem::path launched_path;

    UpdateInstaller installer(
        settings,
        [&](const std::string&,
            const std::filesystem::path& destination_path,
            UpdateInstaller::ProgressCallback progress_cb,
            UpdateInstaller::CancelCheck) {
            ++download_calls;
            prepared_path = destination_path;
            if (progress_cb) {
                progress_cb(0.5, "Downloading");
                progress_cb(1.0, "Downloaded");
            }
            std::ofstream out(destination_path, std::ios::binary | std::ios::trunc);
            out << payload;
        },
        [&](const std::filesystem::path& path) {
            launched_path = path;
            return true;
        });

    UpdateInfo info;
    info.current_version = "1.8.0";
    info.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.exe";
    info.installer_sha256 = expected_sha256;

    const auto first = installer.prepare(info);
    REQUIRE(first.status == UpdatePreparationResult::Status::Ready);
    CHECK(download_calls == 1);
    CHECK(std::filesystem::exists(first.installer_path));
    CHECK(first.installer_path.extension() == ".exe");
    CHECK(prepared_path.extension() == ".part");

    const auto second = installer.prepare(info);
    REQUIRE(second.status == UpdatePreparationResult::Status::Ready);
    CHECK(download_calls == 1);
    CHECK(second.installer_path == first.installer_path);

    CHECK(installer.launch(second.installer_path));
    CHECK(launched_path == second.installer_path);
}

TEST_CASE("UpdateInstaller rejects installers that fail SHA-256 verification") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    UpdateInstaller installer(
        settings,
        [&](const std::string&,
            const std::filesystem::path& destination_path,
            UpdateInstaller::ProgressCallback,
            UpdateInstaller::CancelCheck) {
            std::ofstream out(destination_path, std::ios::binary | std::ios::trunc);
            out << "tampered";
        });

    UpdateInfo info;
    info.current_version = "1.8.0";
    info.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.exe";
    info.installer_sha256 = sha256_hex("expected");

    const auto result = installer.prepare(info);
    REQUIRE(result.status == UpdatePreparationResult::Status::Failed);
    CHECK(result.message.find("SHA-256") != std::string::npos);
    CHECK(result.installer_path.empty());
}

TEST_CASE("UpdateInstaller extracts installer payloads from ZIP update packages") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    const std::string installer_payload = "installer-from-zip";
    const auto archive_path = tmp.path() / "AIFileSorterSetup.zip";
    create_zip_archive(archive_path, {{"nested/AIFileSorterSetup.exe", installer_payload}});
    const std::string expected_sha256 = sha256_hex(read_file(archive_path));

    int download_calls = 0;
    UpdateInstaller installer(
        settings,
        [&](const std::string&,
            const std::filesystem::path& destination_path,
            UpdateInstaller::ProgressCallback,
            UpdateInstaller::CancelCheck) {
            ++download_calls;
            std::filesystem::copy_file(
                archive_path,
                destination_path,
                std::filesystem::copy_options::overwrite_existing);
        });

    UpdateInfo info;
    info.current_version = "1.8.0";
    info.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.zip";
    info.installer_sha256 = expected_sha256;

    const auto first = installer.prepare(info);
    REQUIRE(first.status == UpdatePreparationResult::Status::Ready);
    CHECK(download_calls == 1);
    CHECK(first.installer_path.extension() == ".exe");
    CHECK(first.installer_path.filename() == "AIFileSorterSetup.exe");
    CHECK(read_file(first.installer_path) == installer_payload);

    const auto second = installer.prepare(info);
    REQUIRE(second.status == UpdatePreparationResult::Status::Ready);
    CHECK(download_calls == 1);
    CHECK(second.installer_path == first.installer_path);
}

TEST_CASE("UpdateInstaller rejects ZIP update packages without an installer payload") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    const auto archive_path = tmp.path() / "AIFileSorterSetup.zip";
    create_zip_archive(archive_path, {{"README.txt", "no installer here"}});
    const std::string expected_sha256 = sha256_hex(read_file(archive_path));

    UpdateInstaller installer(
        settings,
        [&](const std::string&,
            const std::filesystem::path& destination_path,
            UpdateInstaller::ProgressCallback,
            UpdateInstaller::CancelCheck) {
            std::filesystem::copy_file(
                archive_path,
                destination_path,
                std::filesystem::copy_options::overwrite_existing);
        });

    UpdateInfo info;
    info.current_version = "1.8.0";
    info.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.zip";
    info.installer_sha256 = expected_sha256;

    const auto result = installer.prepare(info);
    REQUIRE(result.status == UpdatePreparationResult::Status::Failed);
    CHECK(result.message.find("ZIP archive") != std::string::npos);
    CHECK(result.installer_path.empty());
}

TEST_CASE("UpdateInstaller redownloads cached installers that fail verification") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    const std::string payload = "fresh-installer-payload";
    const std::string expected_sha256 = sha256_hex(payload);

    int download_calls = 0;
    UpdateInstaller installer(
        settings,
        [&](const std::string&,
            const std::filesystem::path& destination_path,
            UpdateInstaller::ProgressCallback,
            UpdateInstaller::CancelCheck) {
            ++download_calls;
            std::ofstream out(destination_path, std::ios::binary | std::ios::trunc);
            out << payload;
        });

    UpdateInfo info;
    info.current_version = "1.8.0";
    info.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.exe";
    info.installer_sha256 = expected_sha256;

    const auto first = installer.prepare(info);
    REQUIRE(first.status == UpdatePreparationResult::Status::Ready);
    CHECK(download_calls == 1);

    {
        std::ofstream out(first.installer_path, std::ios::binary | std::ios::trunc);
        out << "tampered-cache";
    }

    const auto second = installer.prepare(info);
    REQUIRE(second.status == UpdatePreparationResult::Status::Ready);
    CHECK(download_calls == 2);
    CHECK(second.installer_path == first.installer_path);
    CHECK(read_file(second.installer_path) == payload);
}

TEST_CASE("UpdateInstaller reports canceled downloads and removes partial files") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    std::filesystem::path partial_path;
    UpdateInstaller installer(
        settings,
        [&](const std::string&,
            const std::filesystem::path& destination_path,
            UpdateInstaller::ProgressCallback,
            UpdateInstaller::CancelCheck cancel_check) {
            partial_path = destination_path;
            std::ofstream out(destination_path, std::ios::binary | std::ios::trunc);
            out << "partial";
            if (cancel_check && cancel_check()) {
                throw UpdateInstaller::DownloadCanceledError();
            }
        });

    UpdateInfo info;
    info.current_version = "1.8.0";
    info.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.exe";
    info.installer_sha256 = sha256_hex("payload");

    const auto result = installer.prepare(info, {}, []() { return true; });
    REQUIRE(result.status == UpdatePreparationResult::Status::Canceled);
    CHECK(result.message.find("cancel") != std::string::npos);
    CHECK(result.installer_path.empty());
    CHECK_FALSE(partial_path.empty());
    CHECK_FALSE(std::filesystem::exists(partial_path));
}

TEST_CASE("UpdateInstaller requires installer metadata before preparing") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    UpdateInstaller installer(settings);

    UpdateInfo missing_url;
    missing_url.current_version = "1.8.0";
    missing_url.installer_sha256 = sha256_hex("payload");

    const auto missing_url_result = installer.prepare(missing_url);
    REQUIRE(missing_url_result.status == UpdatePreparationResult::Status::Failed);
    CHECK(missing_url_result.message.find("URL") != std::string::npos);

    UpdateInfo missing_sha;
    missing_sha.current_version = "1.8.0";
    missing_sha.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.exe";

    const auto missing_sha_result = installer.prepare(missing_sha);
    REQUIRE(missing_sha_result.status == UpdatePreparationResult::Status::Failed);
    CHECK(missing_sha_result.message.find("SHA-256") != std::string::npos);
}

TEST_CASE("UpdateInstaller builds launch requests for EXE and MSI installers") {
    const auto exe_request = UpdateInstallerTestAccess::build_launch_request(
        std::filesystem::path("C:/Program Files/AI File Sorter/AIFileSorterSetup.exe"));
    CHECK(exe_request.program == "C:/Program Files/AI File Sorter/AIFileSorterSetup.exe");
    CHECK(exe_request.arguments.empty());

    const auto msi_request = UpdateInstallerTestAccess::build_launch_request(
        std::filesystem::path("C:/Program Files/AI File Sorter/AIFileSorterSetup.MSI"));
    CHECK(msi_request.program == "msiexec.exe");
    REQUIRE(msi_request.arguments.size() == 2);
    CHECK(msi_request.arguments[0] == "/i");
    CHECK(msi_request.arguments[1] == "C:/Program Files/AI File Sorter/AIFileSorterSetup.MSI");
}

TEST_CASE("UpdateInstaller auto-install support remains Windows-only") {
    TempDir tmp;
    EnvVarGuard config_root("AI_FILE_SORTER_CONFIG_DIR", tmp.path().string());

    Settings settings;
    UpdateInstaller installer(settings);

    UpdateInfo info;
    info.current_version = "1.8.0";
    info.installer_url = "https://filesorter.app/downloads/AIFileSorterSetup.exe";
    info.installer_sha256 = sha256_hex("payload");

#ifdef _WIN32
    CHECK(installer.supports_auto_install(info));
#else
    CHECK_FALSE(installer.supports_auto_install(info));
#endif
}
