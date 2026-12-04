#include "BackendArchiveInstaller.hpp"
#include "BackendMaintenance.hpp"
#include "Utils.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <array>
#include <memory>
#include <stdexcept>
#include <zip.h>

namespace {
constexpr std::size_t kCopyBufferBytes = 1024 * 1024;
constexpr zip_uint32_t kUnixFileTypeMask = 0170000;
constexpr zip_uint32_t kUnixRegularFile = 0100000;

QString native(const std::filesystem::path& path)
{
    return QString::fromStdString(Utils::path_to_utf8(path));
}

void check_cancelled(const std::atomic<bool>& cancelled)
{
    if (cancelled) throw std::runtime_error("Backend installation cancelled.");
}

bool matching_architecture(const QString& architecture)
{
#ifdef __APPLE__
#if defined(__arm64__)
    return architecture == "macos-arm64";
#else
    return architecture == "macos-x64";
#endif
#elif defined(_WIN32)
    return architecture == "windows-x64";
#elif defined(__aarch64__)
    return architecture == "linux-arm64";
#else
    return architecture == "linux-x64";
#endif
}

bool valid_entry(const QJsonObject& entry)
{
    static const QRegularExpression safe_name("^[A-Za-z0-9_+.-]+$");
    static const QRegularExpression sha256("^[a-fA-F0-9]{64}$");
    const auto name = entry.value("name").toString();
    return safe_name.match(name).hasMatch() && name != "." && name != ".."
        && entry.value("size").toInteger(-1) >= 0 && sha256.match(entry.value("sha256").toString()).hasMatch();
}

QMap<QString, QJsonObject> expected_files(const std::filesystem::path& path, const QString& backend)
{
    QFile file(native(path));
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read the bundled backend manifest.");
    const auto manifest = QJsonDocument::fromJson(file.readAll()).object();
    const auto architecture = manifest.value("architecture").toString();
    if (manifest.value("schema_version").toInt() != 1 || !matching_architecture(architecture))
        throw std::runtime_error("This backend manifest does not match the application architecture.");
    const auto allowed = architecture.startsWith("macos-") ? QStringList{"cpu", "metal"} : QStringList{"cpu", "cuda", "vulkan"};
    if (!allowed.contains(backend)) throw std::runtime_error("Backend is not supported on this platform.");
    QMap<QString, QJsonObject> expected;
    const auto ids = backend == "cpu" ? QStringList{"cpu"} : QStringList{"cpu", backend};
    for (const auto& id : ids) {
        const auto runtime = BackendMaintenance::runtime_name(id);
        const auto entries = manifest.value("runtimes").toObject().value(runtime).toArray();
        if (entries.isEmpty()) throw std::runtime_error("Missing matching backend metadata.");
        for (const auto& value : entries) {
            const auto entry = value.toObject();
            const auto name = entry.value("name").toString();
            const auto key = runtime + "/" + name;
            if (!valid_entry(entry) || expected.contains(key))
                throw std::runtime_error("Invalid backend manifest entry.");
            expected.insert(key, entry);
        }
    }
    return expected;
}

void extract_file(zip_t* archive, zip_uint64_t index, const std::filesystem::path& path,
                  const QJsonObject& entry, const std::atomic<bool>& cancelled)
{
    std::unique_ptr<zip_file_t, decltype(&zip_fclose)> source(zip_fopen_index(archive, index, 0), zip_fclose);
    if (!source) throw std::runtime_error("Cannot read backend ZIP entry.");
    std::filesystem::create_directories(path.parent_path());
    QFile destination(native(path));
    if (!destination.open(QIODevice::WriteOnly | QIODevice::NewOnly)) throw std::runtime_error("Cannot create backend staging file.");
    QCryptographicHash digest(QCryptographicHash::Sha256);
    auto buffer = std::make_unique<std::array<char, kCopyBufferBytes>>();
    qint64 total = 0;
    const auto size = entry.value("size").toInteger();
    while (true) {
        check_cancelled(cancelled);
        const auto count = zip_fread(source.get(), buffer->data(), buffer->size());
        if (count < 0 || count > size - total) throw std::runtime_error("Invalid backend ZIP file size or checksum.");
        if (!count) break;
        if (destination.write(buffer->data(), count) != count) throw std::runtime_error("Cannot write backend staging file.");
        digest.addData(QByteArrayView(buffer->data(), count));
        total += count;
    }
    if (total != size || QString::fromLatin1(digest.result().toHex()).compare(entry.value("sha256").toString(), Qt::CaseInsensitive) != 0)
        throw std::runtime_error("Backend checksum mismatch. Use the pack supplied with this Light build.");
    const auto permissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther;
    const auto executable = QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther;
    if (!destination.setPermissions(path.filename().string().starts_with("LICENSE-") ? permissions : permissions | executable))
        throw std::runtime_error("Cannot set backend file permissions.");
}

void validate_zip_entry(zip_t* source, zip_uint64_t index, const zip_stat_t& info, const QJsonObject& expected)
{
    zip_uint8_t system = 0;
    zip_uint32_t attributes = 0;
    if (info.size != static_cast<zip_uint64_t>(expected.value("size").toInteger())
        || info.encryption_method != ZIP_EM_NONE || zip_file_get_external_attributes(source, index, 0, &system, &attributes) != 0)
        throw std::runtime_error("Unexpected or incomplete backend archive entry.");
    const auto file_type = (attributes >> 16) & kUnixFileTypeMask;
    if (system == ZIP_OPSYS_UNIX && file_type != 0 && file_type != kUnixRegularFile)
        throw std::runtime_error("Backend archives must contain regular files only.");
}
}

void BackendArchiveInstaller::prepare(const std::filesystem::path& archive, const std::filesystem::path& manifest,
                                     const std::filesystem::path& staging, const QString& backend,
                                     const std::atomic<bool>& cancelled)
{
    check_cancelled(cancelled);
    const auto expected = expected_files(manifest, backend);
    if (std::filesystem::is_symlink(staging) || !std::filesystem::is_empty(staging))
        throw std::runtime_error("Backend preparation requires an empty maintenance staging directory.");
    int error = 0;
    std::unique_ptr<zip_t, decltype(&zip_discard)> source(zip_open(Utils::path_to_utf8(archive).c_str(), ZIP_RDONLY, &error), zip_discard);
    if (!source) throw std::runtime_error("Cannot open backend ZIP archive.");
    const auto count = zip_get_num_entries(source.get(), 0);
    if (count != expected.size()) throw std::runtime_error("Backend archive is missing required files or contains unexpected entries.");
    QSet<QString> seen;
    for (zip_int64_t index = 0; index < count; ++index) {
        check_cancelled(cancelled);
        zip_stat_t info;
        if (zip_stat_index(source.get(), index, ZIP_FL_ENC_STRICT, &info) != 0 || !info.name)
            throw std::runtime_error("Invalid backend ZIP entry.");
        const auto name = QString::fromUtf8(info.name);
        const auto entry = expected.constFind(name);
        if (entry == expected.cend() || seen.contains(name))
            throw std::runtime_error("Unexpected or incomplete backend archive entry.");
        validate_zip_entry(source.get(), index, info, *entry);
        seen.insert(name);
        extract_file(source.get(), index, staging / "lib/ggml" / Utils::utf8_to_path(name.toStdString()), *entry, cancelled);
    }
}
