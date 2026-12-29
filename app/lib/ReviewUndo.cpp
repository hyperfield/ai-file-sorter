#include "ReviewUndo.hpp"
#include "StorageProvider.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <string_view>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace ReviewUndo {
namespace {

using Entry = ReviewHistoryStore::Entry;

QString tr(const char* text)
{
    return QCoreApplication::translate("ReviewHistoryDialog", text);
}

QByteArray file_identity(const QFile& file)
{
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION info{};
    const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(file.handle()));
    if (!GetFileInformationByHandle(handle, &info)) {
        return {};
    }
    return QByteArray::number(info.dwVolumeSerialNumber) + ':' +
           QByteArray::number(info.nFileIndexHigh) + ':' + QByteArray::number(info.nFileIndexLow);
#else
    struct stat info{};
    if (fstat(file.handle(), &info) != 0 || !S_ISREG(info.st_mode)) {
        return {};
    }
    return QByteArray::number(static_cast<qulonglong>(info.st_dev)) + ':' +
           QByteArray::number(static_cast<qulonglong>(info.st_ino));
#endif
}

QString undo_revision_error(const IStorageProvider& provider,
                            const StorageProviderCapabilities& capabilities,
                            const QFileInfo& destination,
                            qint64 expected_mtime,
                            const QString& expected_identity,
                            const QString& expected_revision)
{
    const QString path = destination.filePath();
    const auto check = provider.inspect_for_undo(path.toStdString(), expected_revision.toStdString());
    const auto& status = check.status;
    if (check.content_matches.has_value()) {
        if (*check.content_matches && status.exists) {
            return {};
        }
        return status.message.empty()
            ? tr("Cannot verify this item: %1").arg(path)
            : QString("%1 (%2)").arg(QString::fromStdString(status.message), path);
    }
    if (expected_mtime > 0 && !capabilities.should_relax_undo_mtime_validation &&
        destination.lastModified().toSecsSinceEpoch() != expected_mtime) {
        return tr("Timestamp mismatch: %1").arg(path);
    }
    if (!expected_identity.isEmpty() && !status.stable_identity.empty() &&
        status.stable_identity != expected_identity.toStdString()) {
        return tr("Identity mismatch: %1").arg(path);
    }
    if (!expected_revision.isEmpty() && status.revision_token != expected_revision.toStdString()) {
        return (status.revision_token.empty()
            ? QStringLiteral("Could not verify revision for %1")
            : tr("Revision mismatch: %1")).arg(path);
    }
    return {};
}

bool touches(const IStorageProvider& provider, const std::string& first, const std::string& second)
{
    auto a = QDir::fromNativeSeparators(QString::fromStdString(provider.comparison_key(first)));
    auto b = QDir::fromNativeSeparators(QString::fromStdString(provider.comparison_key(second)));
    return a == b || a.startsWith(b + '/') || b.startsWith(a + '/');
}

bool later_dependency(const Entry& entry, const ReviewHistoryStore& store, const IStorageProvider& provider)
{
    for (const auto& other : store.entries()) {
        if (other.id <= entry.id || other.undone) {
            continue;
        }
        for (const auto* path : {&entry.source_path, &entry.destination_path}) {
            if (touches(provider, *path, other.source_path) || touches(provider, *path, other.destination_path)) {
                return true;
            }
        }
    }
    return false;
}

QString historical_error(const Entry& entry, const IStorageProvider& provider, const ReviewHistoryStore* store)
{
    const auto path = QString::fromStdString(entry.destination_path);
    if (!store || entry.session_id.empty() || entry.file_proof.empty()) {
        return tr("Cannot verify this item: %1").arg(path);
    }
    if (later_dependency(entry, *store, provider)) {
        return tr("A later move depends on this item: %1").arg(path);
    }
    return {};
}

QString location_error(const Entry& entry, const IStorageProvider& provider)
{
    const QFileInfo destination(QString::fromStdString(entry.destination_path));
    const QFileInfo source(QString::fromStdString(entry.source_path));
    if (!destination.exists() || destination.isSymLink()) {
        return tr("Missing destination: %1").arg(destination.filePath());
    }
    if (source.exists() || source.isSymLink() || provider.path_exists(entry.source_path)) {
        return tr("Original path already exists: %1").arg(source.filePath());
    }
    if (entry.size_bytes && destination.size() != static_cast<qint64>(entry.size_bytes)) {
        return tr("Size mismatch: %1").arg(destination.filePath());
    }
    return undo_revision_error(provider, provider.capabilities(), destination, entry.mtime,
                               QString::fromStdString(entry.stable_identity),
                               QString::fromStdString(entry.revision_token));
}

// Legacy proofs combined the file identity, paths and contents in one SHA-256 digest.
// New records keep the metadata digest usable even after slow verification is switched off.
constexpr auto proof_prefix = "v2:";
constexpr auto sha256_hex_length = 64;

bool is_digest(std::string_view value)
{
    return value.size() == sha256_hex_length &&
           value.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::string local_proof(const Entry& entry, bool contents, bool legacy)
{
    if (entry.provider_id != "local_fs") {
        return {};
    }
    const QFileInfo destination(QString::fromStdString(entry.destination_path));
    const QFileInfo source(QString::fromStdString(entry.source_path));
    if (!destination.isFile() || destination.isSymLink()) {
        return {};
    }
    const auto parent = source.dir().canonicalPath();
    QFile file(destination.filePath());
    if (parent.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto identity = file_identity(file);
    if (identity.isEmpty()) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(identity);
    hash.addData(parent.toUtf8());
    hash.addData(QByteArray(1, '\0'));
    hash.addData(destination.canonicalFilePath().toUtf8());
    const auto metadata = proof_prefix + hash.result().toHex().toStdString();
    if (!contents) {
        return metadata;
    }
    if (!hash.addData(&file) || file.error() != QFile::NoError) {
        return {};
    }
    const auto full = hash.result().toHex().toStdString();
    return legacy ? full : metadata + ":" + full;
}

bool proof_matches(const Entry& entry, bool verify_contents)
{
    const std::string_view saved(entry.file_proof);
    if (is_digest(saved)) {
        // Old runs have no separate identity digest. The provider metadata was checked above.
        return !verify_contents || local_proof(entry, true, true) == saved;
    }
    if (!saved.starts_with(proof_prefix)) {
        return false;
    }
    const auto evidence = saved.substr(std::string_view(proof_prefix).size());
    const auto delimiter = evidence.find(':');
    if (!is_digest(evidence.substr(0, delimiter))) {
        return false;
    }
    if (delimiter == std::string_view::npos) {
        return local_proof(entry, false, false) == saved;
    }
    if (!is_digest(evidence.substr(delimiter + 1))) {
        return false;
    }
    return local_proof(entry, verify_contents, false) == (verify_contents ? saved : saved.substr(0, saved.rfind(':')));
}

} // namespace

std::string fingerprint(const Entry& entry, bool verify_contents)
{
    return local_proof(entry, verify_contents, false);
}

QString check(const Entry& entry, const IStorageProvider* provider, const ReviewHistoryStore* store, Scope scope)
{
    const auto path = QString::fromStdString(entry.destination_path);
    if (entry.undone) {
        return tr("Already undone: %1").arg(path);
    }
    if (entry.restoring || !provider || provider->id() != entry.provider_id) {
        return tr("Cannot verify this item: %1").arg(path);
    }
    if (scope == Scope::Historical) {
        const auto reason = historical_error(entry, *provider, store);
        if (!reason.isEmpty()) {
            return reason;
        }
    }
    if (!entry.session_id.empty() && entry.provider_id == "local_fs" && entry.file_proof.empty() &&
        QFileInfo(path).isFile()) {
        return tr("Cannot verify this item: %1").arg(path);
    }
    const auto reason = location_error(entry, *provider);
    if (!reason.isEmpty()) {
        return reason;
    }
    if (!entry.file_proof.empty() && !proof_matches(entry, store && store->verify_contents())) {
        return tr("Identity mismatch: %1").arg(path);
    }
    return {};
}

bool restore(const Entry& entry, const IStorageProvider* provider, ReviewHistoryStore* store,
             Scope scope, QString& detail)
{
    detail = check(entry, provider, store, scope);
    if (!detail.isEmpty()) {
        return false;
    }
    const bool linked = store && entry.id > 0;
    if (linked && !store->set_restoring(entry.id, true)) {
        detail = tr("Cannot verify this item: %1").arg(QString::fromStdString(entry.destination_path));
        return false;
    }
    // A historical run cannot prove that an empty directory still belongs to that run.
    const std::vector<std::string> keep_directories;
    const auto& cleanup = scope == Scope::Historical ? keep_directories : entry.created_directories;
    const auto result = provider->undo_move(entry.source_path, entry.destination_path, cleanup);
    if (!result.success) {
        if (linked) {
            store->set_restoring(entry.id, false);
        }
        detail = QString::fromStdString(result.message);
        if (detail.isEmpty()) {
            detail = tr("Undo failed.");
        }
        return false;
    }
    std::string error;
    if (linked && !store->mark_undone(entry.id, &error)) {
        detail = tr("Restored but could not update history row %1: %2").arg(entry.id).arg(QString::fromStdString(error));
    }
    return true;
}

} // namespace ReviewUndo
