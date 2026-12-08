#include "BackendMaintenance.hpp"
#include "BackendInstallPaths.hpp"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace {
QString native(const std::filesystem::path& path)
{
#ifdef _WIN32
    return QString::fromStdWString(path.wstring());
#else
    return QString::fromUtf8(path.string());
#endif
}

QJsonObject read_json(const std::filesystem::path& path)
{
    QFile file(native(path));
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read backend maintenance data.");
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        throw std::runtime_error("Invalid backend maintenance data.");
    return document.object();
}

void save_json(const std::filesystem::path& path, const QJsonObject& object)
{
    const auto data = QJsonDocument(object).toJson();
    QSaveFile file(native(path));
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        throw std::runtime_error("Cannot save backend maintenance data.");
}

QString build_id(const std::filesystem::path& application)
{
    QFile manifest(native(BackendInstallPaths::manifest_path(application)));
    if (!manifest.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read the backend manifest.");
    return QString::fromLatin1(QCryptographicHash::hash(manifest.readAll(), QCryptographicHash::Sha256).toHex());
}

void require_safe_path(const std::filesystem::path& root, const std::filesystem::path& path)
{
    const auto absolute_root = std::filesystem::absolute(root).lexically_normal();
    const auto absolute_path = std::filesystem::absolute(path).lexically_normal();
    const auto relative = absolute_path.lexically_relative(absolute_root);
    if (relative.empty() || relative.is_absolute() || *relative.begin() == "..")
        throw std::runtime_error("Backend maintenance path is outside its installation root.");
    auto current = absolute_path.root_path();
    for (const auto& component : absolute_path.relative_path()) {
        current /= component;
        std::error_code error;
        const auto status = std::filesystem::symlink_status(current, error);
        if (error == std::errc::no_such_file_or_directory) continue;
        if (error) throw std::filesystem::filesystem_error("Cannot inspect backend path", current, error);
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(current.c_str());
        const bool redirect = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
        const bool redirect = std::filesystem::is_symlink(status);
#endif
        if (redirect) throw std::runtime_error("Backend maintenance paths must not contain symbolic links or junctions.");
    }
}

void remove_owned(const std::filesystem::path& root, const std::filesystem::path& path)
{
    require_safe_path(root, path);
    std::filesystem::remove_all(path);
}

class RuntimeLock {
public:
    explicit RuntimeLock(const std::filesystem::path& root)
    {
        const auto path = root / "backend-install.lock";
        require_safe_path(root, path);
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Close other AI File Sorter instances before applying backend changes.");
#else
        descriptor_ = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (descriptor_ < 0) throw std::runtime_error("Cannot open the backend installation lock.");
        if (flock(descriptor_, LOCK_EX | LOCK_NB) != 0) {
            close(descriptor_);
            throw std::runtime_error("Close other AI File Sorter instances before applying backend changes.");
        }
#endif
    }
    ~RuntimeLock()
    {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        close(descriptor_);
#endif
    }
    RuntimeLock(const RuntimeLock&) = delete;
    RuntimeLock& operator=(const RuntimeLock&) = delete;
private:
#ifdef _WIN32
    HANDLE handle_{INVALID_HANDLE_VALUE};
#else
    int descriptor_{-1};
#endif
};

std::unique_ptr<QLockFile> queue_lock(const std::filesystem::path& root, const std::filesystem::path& maintenance)
{
    require_safe_path(root, maintenance);
    std::filesystem::create_directories(maintenance);
    auto lock = std::make_unique<QLockFile>(native(maintenance / "queue.lock"));
    if (!lock->tryLock()) throw std::runtime_error("Another backend management operation is in progress.");
    return lock;
}

void validate_changes(const QJsonObject& changes)
{
    static const QRegularExpression stage_name("^[a-f0-9]{32}$");
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        BackendMaintenance::runtime_name(it.key());
        if (!it.value().isNull() && (!it.value().isString() || !stage_name.match(it.value().toString()).hasMatch()))
            throw std::runtime_error("Invalid queued backend staging directory.");
    }
}

void clean_stages(const std::filesystem::path& root, const QJsonObject& old_changes, const QJsonObject& retained = {})
{
    QStringList keep, remove;
    for (const auto& value : retained) if (value.isString()) keep.append(value.toString());
    for (const auto& value : old_changes) if (value.isString() && !keep.contains(value.toString())) remove.append(value.toString());
    remove.removeDuplicates();
    for (const auto& stage : remove) remove_owned(root, root / ".backend-maintenance/staging" / stage.toStdString());
}

std::filesystem::path target_path(const std::filesystem::path& root, const QString& id)
{
    const auto target = root / "lib/ggml" / BackendMaintenance::runtime_name(id).toStdString();
    require_safe_path(root, target);
    return target;
}

std::filesystem::path staged_path(const std::filesystem::path& root, const QJsonValue& stage, const QString& id)
{
    const auto path = root / ".backend-maintenance/staging" / stage.toString().toStdString() / "lib/ggml"
        / BackendMaintenance::runtime_name(id).toStdString();
    require_safe_path(root, path);
    return path;
}

void restore_backend(const std::filesystem::path& root, const QJsonObject& journal, const QString& id)
{
    const auto changes = journal.value("changes").toObject();
    const auto previous = root / ".backend-maintenance/previous" / id.toStdString();
    const auto target = target_path(root, id);
    require_safe_path(root, previous);
    const bool had_original = journal.value("originals").toObject().value(id).toBool();
    if (had_original && !std::filesystem::exists(previous)) return;
    if (!changes.value(id).isNull() && std::filesystem::exists(target)) {
        const auto stage = staged_path(root, changes.value(id), id);
        if (std::filesystem::exists(stage)) throw std::runtime_error("Cannot recover a backend overwritten by another program.");
        std::filesystem::create_directories(stage.parent_path());
        std::filesystem::rename(target, stage);
    }
    if (std::filesystem::exists(previous)) std::filesystem::rename(previous, target);
}

void rollback_transaction(const std::filesystem::path& root, const QJsonObject& journal)
{
    const auto changes = journal.value("changes").toObject();
    validate_changes(changes);
    const auto originals = journal.value("originals").toObject();
    for (auto it = changes.begin(); it != changes.end(); ++it)
        if (!originals.value(it.key()).isBool()) throw std::runtime_error("Invalid interrupted backend transaction.");
    for (auto it = changes.begin(); it != changes.end(); ++it) restore_backend(root, journal, it.key());
    remove_owned(root, root / ".backend-maintenance/previous");
}

void recover_transaction(const std::filesystem::path& root, const std::filesystem::path& application)
{
    const auto directory = root / ".backend-maintenance/previous";
    if (!std::filesystem::exists(directory)) return;
    require_safe_path(root, directory / "journal.json");
    if (!std::filesystem::exists(directory / "journal.json") && std::filesystem::is_empty(directory)) {
        remove_owned(root, directory);
        return;
    }
    const auto journal = read_json(directory / "journal.json");
    if (journal.value("build_id").toString() != build_id(application)) throw std::runtime_error("Cannot recover backend changes from a different release.");
    if (std::filesystem::exists(directory / "committed.json")) {
        require_safe_path(root, root / ".backend-maintenance/pending.json");
        std::filesystem::remove(root / ".backend-maintenance/pending.json");
        remove_owned(root, directory);
        validate_changes(journal.value("changes").toObject());
        clean_stages(root, journal.value("changes").toObject());
        return;
    }
    rollback_transaction(root, journal);
    save_json(root / ".backend-maintenance/pending.json", journal);
}

void apply_transaction(const std::filesystem::path& root, const std::filesystem::path& application, const QJsonObject& changes)
{
    const auto backup = root / ".backend-maintenance/previous";
    require_safe_path(root, backup);
    QJsonObject originals;
    for (auto it = changes.begin(); it != changes.end(); ++it) originals.insert(it.key(), std::filesystem::exists(target_path(root, it.key())));
    const QJsonObject journal{{"schema_version", 1}, {"build_id", build_id(application)}, {"changes", changes}, {"originals", originals}};
    std::filesystem::create_directories(backup);
    try { save_json(backup / "journal.json", journal); }
    catch (...) { remove_owned(root, backup); throw; }
    bool committed = false;
    try {
        for (auto it = changes.begin(); it != changes.end(); ++it) {
            const auto target = target_path(root, it.key());
            std::filesystem::create_directories(target.parent_path());
            if (originals.value(it.key()).toBool()) std::filesystem::rename(target, backup / it.key().toStdString());
            if (!it.value().isNull()) std::filesystem::rename(staged_path(root, it.value(), it.key()), target);
        }
        save_json(backup / "committed.json", {});
        committed = true;
        std::filesystem::remove(root / ".backend-maintenance/pending.json");
    } catch (...) {
        if (!committed) rollback_transaction(root, journal);
        throw;
    }
    remove_owned(root, backup);
    clean_stages(root, changes);
}

bool remains_installed(const std::filesystem::path& root, const QJsonObject& changes, const QString& id)
{
    return changes.contains(id) ? !changes.value(id).isNull() : std::filesystem::exists(target_path(root, id));
}

void require_cpu_fallback(const std::filesystem::path& root, const QJsonObject& changes)
{
    const auto backends = BackendMaintenance::backend_ids();
    const bool has_gpu = std::any_of(backends.begin(), backends.end(), [&](const auto& id) {
        return id != "cpu" && remains_installed(root, changes, id);
    });
    if (!remains_installed(root, changes, "cpu") && has_gpu)
        throw std::runtime_error("CPU fallback is required by installed GPU backends. Remove those first, or remove all backends.");
}
}

BackendMaintenance::BackendMaintenance(std::filesystem::path application, std::filesystem::path runtime)
    : application_(std::move(application)), root_(runtime.empty() ? BackendInstallPaths::root(application_) : std::move(runtime)),
      maintenance_(root_ / ".backend-maintenance")
{
#ifdef __APPLE__
    // Resolve macOS system aliases such as /var -> /private/var before enforcing
    // the no-symlink policy inside the explicitly selected runtime storage.
    root_ = std::filesystem::weakly_canonical(root_);
    maintenance_ = root_ / ".backend-maintenance";
#endif
}

QStringList BackendMaintenance::backend_ids() { return {"cpu", "cuda", "vulkan", "metal"}; }

QString BackendMaintenance::runtime_name(const QString& backend)
{
    if (backend == "cpu") return "wocuda";
    if (backend == "cuda") return "wcuda";
    if (backend == "vulkan") return "wvulkan";
    if (backend == "metal") return "wmetal";
    throw std::runtime_error("Unknown local backend.");
}

std::filesystem::path BackendMaintenance::runtime_path(const QString& backend) const
{
    return root_ / "lib/ggml" / runtime_name(backend).toStdString();
}

bool BackendMaintenance::installed(const QString& backend) const
{
    return std::filesystem::exists(runtime_path(backend));
}

bool BackendMaintenance::has_pending() const
{
    return std::filesystem::exists(maintenance_ / "pending.json") || std::filesystem::exists(maintenance_ / "previous");
}

QJsonObject BackendMaintenance::read_changes() const
{
    if (!std::filesystem::exists(maintenance_ / "pending.json")) return {};
    require_safe_path(root_, maintenance_ / "pending.json");
    const auto object = read_json(maintenance_ / "pending.json");
    if (object.value("schema_version").toInt() != 1 || object.value("build_id").toString() != build_id(application_)
        || !object.value("changes").isObject()) throw std::runtime_error("Queued backend changes belong to a different release. Cancel them and download matching packs.");
    const auto changes = object.value("changes").toObject();
    validate_changes(changes);
    return changes;
}

void BackendMaintenance::write_changes(const QJsonObject& changes) const
{
    require_safe_path(root_, maintenance_ / "pending.json");
    save_json(maintenance_ / "pending.json", {{"schema_version", 1}, {"build_id", build_id(application_)}, {"changes", changes}});
}

BackendMaintenance::Pending BackendMaintenance::pending(const QString& backend) const
{
    runtime_name(backend);
    const auto changes = read_changes();
    if (!changes.contains(backend)) return Pending::None;
    return changes.value(backend).isNull() ? Pending::Remove : Pending::Install;
}

bool BackendMaintenance::installed_after_restart(const QString& backend) const
{
    const auto operation = pending(backend);
    return operation == Pending::Install || (operation == Pending::None && installed(backend));
}

std::filesystem::path BackendMaintenance::create_staging_directory() const
{
    const auto directory = maintenance_ / "staging" / QUuid::createUuid().toString(QUuid::Id128).toStdString();
    require_safe_path(root_, directory);
    std::filesystem::create_directories(directory);
    return directory;
}

void BackendMaintenance::verify_staged(const QString& backend, const std::filesystem::path& stage) const
{
    const auto directory = stage / "lib/ggml" / runtime_name(backend).toStdString();
    require_safe_path(root_, directory);
    const auto entries = read_json(BackendInstallPaths::manifest_path(application_)).value("runtimes").toObject().value(runtime_name(backend)).toArray();
    if (entries.isEmpty()) throw std::runtime_error("Missing matching backend metadata.");
    for (const auto& entry : entries) {
        const auto object = entry.toObject();
        const auto name = object.value("name").toString();
        static const QRegularExpression safe_name("^[A-Za-z0-9_+.-]+$");
        if (!safe_name.match(name).hasMatch() || name == "." || name == "..") throw std::runtime_error("Invalid backend file name.");
        const auto path = directory / name.toStdString();
        require_safe_path(root_, path);
        QFile file(native(path));
        QCryptographicHash digest(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || file.size() != object.value("size").toInteger(-1) || !digest.addData(&file)
            || QString::fromLatin1(digest.result().toHex()).compare(object.value("sha256").toString(), Qt::CaseInsensitive) != 0)
            throw std::runtime_error("Staged backend files failed verification. Download the matching pack again.");
    }
}

void BackendMaintenance::schedule_install(const QString& backend, const std::filesystem::path& stage)
{
    const auto lock = queue_lock(root_, maintenance_);
    if (std::filesystem::exists(maintenance_ / "previous")) throw std::runtime_error("Restart the app to recover interrupted backend changes before scheduling more changes.");
    const auto name = stage.filename().string();
    if (stage.lexically_normal() != (maintenance_ / "staging" / name).lexically_normal()
        || !QRegularExpression("^[a-f0-9]{32}$").match(QString::fromStdString(name)).hasMatch())
        throw std::runtime_error("Backend staging directory is outside managed storage.");
    runtime_name(backend);
    auto changes = read_changes();
    const auto previous = changes;
    const auto backends = backend == "cpu" ? QStringList{"cpu"} : QStringList{"cpu", backend};
    for (const auto& id : backends) {
        verify_staged(id, stage);
        changes.insert(id, QString::fromStdString(name));
    }
    write_changes(changes);
    clean_stages(root_, previous, changes);
}

void BackendMaintenance::schedule_remove(const QString& backend)
{
    const auto lock = queue_lock(root_, maintenance_);
    if (std::filesystem::exists(maintenance_ / "previous")) throw std::runtime_error("Restart the app to recover interrupted backend changes before scheduling more changes.");
    auto changes = read_changes();
    const auto previous = changes;
    const auto ids = backend == "all" ? backend_ids() : QStringList{backend};
    for (const auto& id : ids) { runtime_name(id); changes.insert(id, QJsonValue::Null); }
    require_cpu_fallback(root_, changes);
    write_changes(changes);
    clean_stages(root_, previous, changes);
}

void BackendMaintenance::cancel_pending()
{
    const auto lock = queue_lock(root_, maintenance_);
    if (std::filesystem::exists(maintenance_ / "previous")) throw std::runtime_error("Restart the app to recover interrupted backend changes before cancelling them.");
    require_safe_path(root_, maintenance_ / "pending.json");
    const auto changes = std::filesystem::exists(maintenance_ / "pending.json")
        ? read_json(maintenance_ / "pending.json").value("changes").toObject() : QJsonObject{};
    validate_changes(changes);
    std::filesystem::remove(maintenance_ / "pending.json");
    clean_stages(root_, changes);
}

QString BackendMaintenance::apply_pending()
{
    if (!has_pending()) return {};
    try {
        const auto queue = queue_lock(root_, maintenance_);
        const RuntimeLock runtime_lock(root_);
        recover_transaction(root_, application_);
        const auto changes = read_changes();
        if (changes.isEmpty()) return {};
        for (auto it = changes.begin(); it != changes.end(); ++it) {
            require_safe_path(root_, runtime_path(it.key()));
            if (!it.value().isNull()) verify_staged(it.key(), maintenance_ / "staging" / it.value().toString().toStdString());
        }
        require_cpu_fallback(root_, changes);
        apply_transaction(root_, application_, changes);
        return {};
    } catch (const std::exception& error) { return QString::fromUtf8(error.what()); }
}

bool BackendMaintenance::observe_hardware(const QString& key, bool useful)
{
    const auto lock = queue_lock(root_, maintenance_);
    const auto path = maintenance_ / "hardware.json";
    require_safe_path(root_, path);
    const auto previous = std::filesystem::exists(path) ? read_json(path).value("capabilities").toString() : QString();
    save_json(path, {{"capabilities", key}});
    return useful && previous != key && !has_pending();
}
