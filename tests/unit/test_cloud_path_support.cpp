#include "CloudPathSupport.hpp"
#include "OneDrivePlatform.hpp"
#include "TestHelpers.hpp"
#include "Utils.hpp"
#include <catch2/catch_test_macros.hpp>
#include <fstream>

TEST_CASE("Cloud markers identify directories rather than ordinary filenames", "[cloud-path]")
{
    TempDir root;
    for (const auto name : {"OneDrive.jpg", "Dropbox holiday.png", "reviewed_dropbox-to-drive.txt"}) {
        const auto path = root.path() / name;
        CHECK_FALSE(detect_cloud_path_match(Utils::path_to_utf8(path), {"OneDrive", "Dropbox"}, {}).matched);
        CHECK_FALSE(one_drive::detect_onedrive_root(path).matched);
        std::ofstream(path) << "fixture";
        CHECK_FALSE(detect_cloud_path_match(Utils::path_to_utf8(path), {"OneDrive", "Dropbox"}, {}).matched);
    }
    const auto directory = root.path() / "OneDrive - Personal.photos";
    std::filesystem::create_directory(directory);
    CHECK(detect_cloud_path_match(Utils::path_to_utf8(directory), {"OneDrive"}, {}).matched);
    CHECK(detect_cloud_path_match(Utils::path_to_utf8(directory / "new" / "file.jpg"), {"OneDrive"}, {}).matched);
    CHECK_FALSE(detect_cloud_path_match(Utils::path_to_utf8(root.path() / "NotOneDrive" / "file.jpg"), {"OneDrive"}, {}).matched);
}

TEST_CASE("Cloud environment roots retain Unicode paths", "[cloud-path][unicode-boundaries]")
{
    TempDir root;
    const auto directory = root.path() / Utils::utf8_to_path("cloud_\u00e9t\u00e9_\u6771\u4eac");
    EnvVarGuard env("AI_FILE_SORTER_TEST_CLOUD_ROOT", Utils::path_to_utf8(directory));
    CHECK(detect_cloud_path_match(Utils::path_to_utf8(directory / "new" / "photo.jpg"), {}, {"AI_FILE_SORTER_TEST_CLOUD_ROOT"}).matched);
}
