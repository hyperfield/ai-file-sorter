#include "BackendInstallPaths.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QStandardPaths>

std::filesystem::path BackendInstallPaths::root(const std::filesystem::path& directory)
{
#ifdef AI_FILE_SORTER_LIGHT_USER_BACKENDS
#ifdef _WIN32
    QFile manifest(QString::fromStdWString((directory / "BackendPacks.json").wstring()));
#else
    QFile manifest(QString::fromStdString((directory / "BackendPacks.json").string()));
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
    return storage / "backends" / fingerprint;
#else
    return directory;
#endif
}
