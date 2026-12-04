#include "BackendPackCatalog.hpp"
#include "BackendInstallPaths.hpp"
#include "Utils.hpp"
#include "WindowsCudaRuntimeSelection.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <QSet>
#include <QRegularExpression>
#include <limits>
#include <stdexcept>

#ifndef AIFS_BACKEND_PACK_BASE_URL
#define AIFS_BACKEND_PACK_BASE_URL "https://filesorter.app/download/backends"
#endif

namespace {
qint64 runtime_size(const QJsonArray& files)
{
    qint64 bytes = 0;
    for (const auto& file : files) {
        const auto size = file.toObject().value("size").toInteger(-1);
        if (size < 0 || size > std::numeric_limits<qint64>::max() - bytes) {
            throw std::runtime_error("Invalid backend file size in the bundled manifest.");
        }
        bytes += size;
    }
    return bytes;
}

int minimum_cuda_driver(const QJsonArray& files)
{
    constexpr int kCudaRankMajorScale = 100;
    constexpr int kCudaVersionMajorScale = 1000;
    for (const auto& file : files) {
        const auto filename = file.toObject().value("name").toString();
        if (filename.startsWith("libcudart.so.")) return filename.section('.', 2, 2).toInt() * kCudaVersionMajorScale;
        const auto name = Utils::utf8_to_path(filename.toStdString());
        const auto candidate = WindowsCudaRuntimeSelection::candidate_for_path(name, WindowsCudaRuntimeSelection::DirectorySource::Bundled);
        if (candidate) {
            return (candidate->version_rank / kCudaRankMajorScale) * kCudaVersionMajorScale;
        }
    }
    return 0;
}

bool safe_file_name(const QString& name)
{
    static const QRegularExpression safe_name("^[A-Za-z0-9_+.-]+$");
    return safe_name.match(name).hasMatch() && name != "." && name != "..";
}

bool matches_file(const std::filesystem::path& directory, const QJsonObject& object, bool checksum)
{
    const auto name = object.value("name").toString();
    if (!safe_file_name(name)) return false;
    const auto path = directory / name.toStdString();
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)
        || std::filesystem::file_size(path, error) != static_cast<std::uintmax_t>(object.value("size").toInteger(-1)) || error) return false;
#ifdef __APPLE__
    if (std::filesystem::is_symlink(path, error) || error) return false;
#endif
    if (!checksum) return true;
    QFile library(QString::fromStdString(Utils::path_to_utf8(path)));
    QCryptographicHash digest(QCryptographicHash::Sha256);
    return library.open(QIODevice::ReadOnly) && digest.addData(&library)
        && QString::fromLatin1(digest.result().toHex()).compare(object.value("sha256").toString(), Qt::CaseInsensitive) == 0;
}

bool safe_runtime_directory(const std::filesystem::path& directory)
{
#ifdef __APPLE__
    std::error_code error;
    const auto root = std::filesystem::weakly_canonical(directory.parent_path().parent_path().parent_path(), error);
    if (error) return false;
    return std::filesystem::weakly_canonical(directory, error) == root / "lib/ggml" / directory.filename() && !error;
#else
    return true;
#endif
}

bool expected_contents(const std::filesystem::path& directory, const QSet<QString>& names)
{
#ifdef __APPLE__
    std::error_code error;
    for (const auto& path : std::filesystem::directory_iterator(directory, error)) {
        if (!names.contains(QString::fromStdString(path.path().filename().string()))) return false;
    }
    return !error;
#else
    return true;
#endif
}
} // namespace

QString BackendPackCatalog::download_base_url()
{
    const auto override_url = Utils::getenv_utf8("AI_FILE_SORTER_BACKEND_PACK_BASE_URL");
    return override_url && !override_url->empty() ? QString::fromStdString(*override_url)
                                                 : QStringLiteral(AIFS_BACKEND_PACK_BASE_URL);
}

BackendPackCatalog::BackendPackCatalog(const std::filesystem::path& directory, QString base_url)
{
    QFile file(QString::fromStdString(Utils::path_to_utf8(BackendInstallPaths::manifest_path(directory))));
    if (!file.open(QIODevice::ReadOnly)) {
        throw std::runtime_error("Cannot read the bundled BackendPacks.json manifest.");
    }
    const auto bytes = file.readAll();
    const auto document = QJsonDocument::fromJson(bytes).object();
    const auto runtimes = document.value("runtimes").toObject();
    if (document.value("schema_version").toInt() != 1 ||
        !QStringList{"windows-x64", "linux-x64", "linux-arm64", "macos-x64", "macos-arm64"}.contains(document.value("architecture").toString()) ||
        runtimes.value("wocuda").toArray().isEmpty()) {
        throw std::runtime_error("Invalid backend manifest for this Light build.");
    }
    build_id_ = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    architecture_ = document.value("architecture").toString();
    if (base_url.isEmpty()) {
        base_url = download_base_url();
    }
    base_url = base_url.trimmed();
    while (base_url.endsWith('/')) {
        base_url.chop(1);
    }
    const qint64 cpu_bytes = runtime_size(runtimes.value("wocuda").toArray());
    const std::pair<const char*, const char*> variants[] = {{"cpu", "wocuda"}, {"cuda", "wcuda"}, {"vulkan", "wvulkan"}, {"metal", "wmetal"}};
    for (const auto& [id, runtime] : variants) {
        if (!backend_ids().contains(QString::fromLatin1(id))) continue;
        const auto files = runtimes.value(runtime).toArray();
        if (files.isEmpty()) {
            continue;
        }
        const auto pack_id = QString::fromLatin1(id);
        packs_.push_back({pack_id, base_url + "/" + document.value("architecture").toString() + "/" + build_id_ + "/" + pack_id + ".zip",
                          pack_id == "cpu" ? cpu_bytes : cpu_bytes + runtime_size(files),
                          pack_id == "cuda" ? minimum_cuda_driver(files) : 0});
    }
}

QStringList BackendPackCatalog::backend_ids() const
{
    return architecture_.startsWith("macos-") ? QStringList{"cpu", "metal"} : QStringList{"cpu", "cuda", "vulkan"};
}

bool BackendPackCatalog::matches_runtime(const std::filesystem::path& directory, const std::filesystem::path& manifest_path)
{
    if (!safe_runtime_directory(directory)) return false;
    QFile manifest(QString::fromStdString(Utils::path_to_utf8(manifest_path)));
    if (!manifest.open(QIODevice::ReadOnly)) return false;
    const auto files = QJsonDocument::fromJson(manifest.readAll()).object().value("runtimes").toObject()
        .value(QString::fromStdString(directory.filename().string())).toArray();
#ifdef _WIN32
    const QStringList core = {"llama.dll", "ggml.dll", "ggml-base.dll", "ggml-cpu.dll"};
#elif defined(__APPLE__)
    const QStringList core = {"libllama.dylib", "libllama-common.dylib", "libggml.dylib", "libggml-base.dylib", "libggml-cpu.dylib", "libmtmd.dylib", "libaifs-chat.dylib"};
#else
    const QStringList core = {"libllama.so.0", "libllama-common.so", "libggml.so.0", "libggml-base.so.0", "libggml-cpu.so", "libmtmd.so.0", "libaifs-chat.so"};
#endif
    qsizetype checked = 0;
    QSet<QString> seen;
    for (const auto& entry : files) {
        const auto object = entry.toObject();
        const auto name = object.value("name").toString();
        if (seen.contains(name)) return false;
        seen.insert(name);
#ifdef __APPLE__
        const bool checksum = true;
#else
        const bool checksum = core.contains(name);
#endif
        if (!matches_file(directory, object, checksum)) return false;
        if (core.contains(name)) ++checked;
    }
    return checked == core.size() && expected_contents(directory, seen);
}
