#include "ReviewUndo.hpp"
#include <QSaveFile>
#include <QUuid>
#include "UndoManager.hpp"

#include "LocalFsProvider.hpp"
#include "StorageProviderRegistry.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QMessageBox>
#include <spdlog/logger.h>

#include <fmt/format.h>

namespace {

using Operation = ReviewHistoryStore::Entry;

Operation read_operation(const QJsonObject& obj, const std::string& provider_id)
{
    Operation entry;
    entry.provider_id = provider_id;
    entry.source_path = obj.value("source").toString().toStdString();
    entry.destination_path = obj.value("destination").toString().toStdString();
    entry.size_bytes = obj.value("size").toInteger();
    entry.mtime = obj.value("mtime").toInteger();
    entry.stable_identity = obj.value("stable_identity").toString().toStdString();
    entry.revision_token = obj.value("revision_token").toString().toStdString();
    entry.file_proof = obj.value("file_proof").toString().toStdString();
    entry.id = obj.value("history_id").toInteger();
    for (const auto& directory : obj.value("created_directories").toArray()) {
        if (directory.isString()) {
            entry.created_directories.push_back(directory.toString().toStdString());
        }
    }
    return entry;
}

bool write_plan(const QString& path, const QJsonObject& root)
{
    QSaveFile file(path);
    const auto data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

bool restore_operation(Operation entry, IStorageProvider* provider, ReviewHistoryStore* history, QString& detail)
{
    if (entry.id > 0) {
        if (!history) {
            detail = QString::fromStdString(entry.destination_path);
            return false;
        }
        const auto saved = history->entry_by_id(entry.id);
        if (!saved || saved->provider_id != entry.provider_id || saved->source_path != entry.source_path ||
            saved->destination_path != entry.destination_path) {
            detail = QString::fromStdString(entry.destination_path);
            return false;
        }
        entry = *saved;
    }
    return ReviewUndo::restore(entry, provider, history, ReviewUndo::Scope::Recent, detail);
}

bool finished(const QFileInfo& plan, const ReviewHistoryStore* history)
{
    QFile file(plan.filePath());
    if (!history || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto entries = QJsonDocument::fromJson(file.readAll()).object().value("entries").toArray();
    for (const auto& value : entries) {
        const auto obj = value.toObject();
        const auto id = obj.value("history_id").toInteger();
        if (!id) {
            return false;
        }
        const auto saved = history->entry_by_id(id);
        if (!saved || !saved->undone || saved->destination_path != obj.value("destination").toString().toStdString()) {
            return false;
        }
    }
    return !entries.isEmpty();
}

QJsonArray restore_pending(const QJsonArray& entries, const std::string& provider_id,
                          IStorageProvider* provider, ReviewHistoryStore* history, UndoManager::UndoResult& result)
{
    QJsonArray remaining;
    for (auto index = entries.size(); index > 0; --index) {
        const auto value = entries.at(index - 1);
        const auto entry = read_operation(value.toObject(), provider_id);
        if (history && entry.id && history->entry_by_id(entry.id).value_or(Operation{}).undone) {
            continue;
        }
        QString detail;
        if (!entry.source_path.empty() && !entry.destination_path.empty() &&
            restore_operation(entry, provider, history, detail)) {
            ++result.restored;
        } else {
            remaining.prepend(value);
            ++result.skipped;
        }
        if (!detail.isEmpty()) {
            result.details << detail;
        }
    }
    return remaining;
}

} // namespace

UndoManager::UndoManager(std::string undo_dir,
                         const StorageProviderRegistry* storage_provider_registry,
                         ReviewHistoryStore* history)
    : history_(history), undo_dir_(std::move(undo_dir)),
      storage_provider_registry_(storage_provider_registry)
{}

bool UndoManager::save_plan(const std::string& run_base_dir,
                            const std::string& provider_id,
                            const std::vector<Entry>& entries,
                            const std::shared_ptr<spdlog::logger>& logger) const
{
    if (undo_dir_.empty() || entries.empty()) {
        return false;
    }

    QDir dir(QString::fromStdString(undo_dir_));
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }

    QJsonArray arr;
    for (const auto& entry : entries) {
        QJsonObject obj;
        obj["source"] = QString::fromStdString(entry.source);
        obj["destination"] = QString::fromStdString(entry.destination);
        obj["size"] = static_cast<qint64>(entry.size_bytes);
        obj["mtime"] = static_cast<qint64>(entry.mtime);
        obj["stable_identity"] = QString::fromStdString(entry.stable_identity);
        obj["revision_token"] = QString::fromStdString(entry.revision_token);
        QJsonArray created_directories;
        for (const auto& directory : entry.created_directories) {
            created_directories.push_back(QString::fromStdString(directory));
        }
        obj["created_directories"] = created_directories;
        obj["history_id"] = static_cast<qint64>(entry.history_id);
        if (!entry.history_id) {
            obj["file_proof"] = QString::fromStdString(ReviewUndo::fingerprint(
                read_operation(obj, provider_id), history_ && history_->verify_contents()));
        }
        arr.push_back(obj);
    }

    QJsonObject root;
    root["version"] = 2;
    root["base_dir"] = QString::fromStdString(run_base_dir);
    root["provider_id"] = QString::fromStdString(provider_id);
    root["created_at_utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    root["entries"] = arr;

    const QString filename = QStringLiteral("undo_plan_%1_%2.json")
        .arg(QDateTime::currentDateTimeUtc().toString("yyyyMMdd_hhmmsszzz"),
             QUuid::createUuid().toString(QUuid::WithoutBraces));
    const auto path = dir.filePath(filename);
    const bool saved = write_plan(path, root);
    if (!saved && logger) {
        logger->error("Failed to save undo plan '{}'", path.toStdString());
    }
    return saved;
}

std::optional<QString> UndoManager::latest_plan_path() const
{
    if (undo_dir_.empty()) {
        return std::nullopt;
    }
    QDir dir(QString::fromStdString(undo_dir_));
    if (!dir.exists()) {
        return std::nullopt;
    }
    const auto files = dir.entryInfoList(QStringList() << "undo_plan_*.json",
                                         QDir::Files,
                                         QDir::Time | QDir::Reversed);
    for (auto it = files.crbegin(); it != files.crend(); ++it) {
        if (!finished(*it, history_)) {
            return it->filePath();
        }
    }
    return std::nullopt;
}

UndoManager::UndoResult UndoManager::undo_plan(const QString& plan_path) const
{
    UndoResult result;

    QFile file(plan_path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.details << QString("Failed to open plan: %1").arg(plan_path);
        result.skipped++;
        return result;
    }

    const auto doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        result.details << QString("Invalid plan: %1").arg(plan_path);
        result.skipped++;
        return result;
    }

    file.close();
    QJsonObject root = doc.object();
    const QJsonArray entries = root.value("entries").toArray();
    const std::string provider_id =
        root.value("provider_id").toString(QStringLiteral("local_fs")).toStdString();
    LocalFsProvider fallback_provider;
    std::shared_ptr<IStorageProvider> resolved_provider =
        storage_provider_registry_ ? storage_provider_registry_->find_by_id(provider_id) : nullptr;
    IStorageProvider* provider = nullptr;
    if (resolved_provider) {
        provider = resolved_provider.get();
    } else if (provider_id.empty() || provider_id == "local_fs") {
        provider = &fallback_provider;
    } else {
        result.details << QString("Missing storage provider: %1")
                              .arg(QString::fromStdString(provider_id));
        result.skipped += entries.size();
        return result;
    }
    const auto remaining = restore_pending(entries, provider_id, provider, history_, result);
    if (remaining.isEmpty() && !entries.isEmpty()) {
        QFile::remove(plan_path);
    } else if (remaining.size() != entries.size()) {
        root["entries"] = remaining;
        if (!write_plan(plan_path, root)) {
            result.details << QString("Could not save undo progress: %1").arg(plan_path);
        }
    }
    return result;
}
