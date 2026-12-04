#include "BackendInstallPaths.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QStandardPaths>

std::filesystem::path BackendInstallPaths::manifest_path(const std::filesystem::path& directory)
{
#ifdef __APPLE__
    if (directory.filename() == "MacOS" && directory.parent_path().filename() == "Contents") {
        const auto resources = directory.parent_path() / "Resources/BackendPacks.json";
        std::error_code error;
        if (std::filesystem::is_regular_file(resources, error)) return resources;
    }
#endif
    return directory / "BackendPacks.json";
}

std::filesystem::path BackendInstallPaths::root(const std::filesystem::path& directory)
{
#ifdef AI_FILE_SORTER_LIGHT_USER_BACKENDS
#ifdef _WIN32
    QFile manifest(QString::fromStdWString(manifest_path(directory).wstring()));
#else
    QFile manifest(QString::fromStdString(manifest_path(directory).string()));
#endif
    if (!manifest.open(QIODevice::ReadOnly)) return directory;
    const auto fingerprint = QCryptographicHash::hash(manifest.readAll(), QCryptographicHash::Sha256).toHex().toStdString();
    auto storage_name = qEnvironmentVariable("AI_FILE_SORTER_CONFIG_DIR");
    if (storage_name.isEmpty()) storage_name = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/AIFileSorter";
#ifdef _WIN32
    const std::filesystem::path storage(storage_name.toStdWString());
#else
    const std::filesystem::path storage(storage_name.toStdString());
#endif
    const auto root = storage / "backends" / fingerprint;
#ifdef __APPLE__
    return std::filesystem::weakly_canonical(root);
#else
    return root;
#endif
#else
    return directory;
#endif
}
