#include "WindowsGgmlRuntime.hpp"
#include "GgmlRuntimePaths.hpp"

#ifdef _WIN32
#include <windows.h>

#include <array>
#ifdef AI_FILE_SORTER_LIGHT
namespace { HANDLE installation_lock = INVALID_HANDLE_VALUE; }
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#endif

bool WindowsGgmlRuntime::matches_manifest(const std::filesystem::path& directory,
                                         const std::filesystem::path& manifest_path)
{
#ifdef AI_FILE_SORTER_LIGHT
    QFile manifest(QString::fromStdWString(manifest_path.wstring()));
    if (!manifest.exists()) {
        return true;
    }
    if (!manifest.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto runtimes = QJsonDocument::fromJson(manifest.readAll()).object().value("runtimes").toObject();
    auto normalized_directory = directory.lexically_normal();
    if (normalized_directory.filename().empty()) {
        normalized_directory = normalized_directory.parent_path();
    }
    const auto files = runtimes.value(QString::fromStdWString(normalized_directory.filename().wstring())).toArray();
    const QStringList core_libraries = {"llama.dll", "llama-common.dll", "ggml.dll", "ggml-base.dll", "ggml-cpu.dll",
#ifdef AI_FILE_SORTER_HAS_MTMD
        "mtmd.dll",
#endif
    };
    qsizetype verified = 0;
    for (const auto& entry : files) {
        const auto object = entry.toObject();
        const auto name = object.value("name").toString();
        if (!core_libraries.contains(name)) {
            continue;
        }
        QFile library(QString::fromStdWString((directory / name.toStdWString()).wstring()));
        QCryptographicHash digest(QCryptographicHash::Sha256);
        if (!library.open(QIODevice::ReadOnly) || !digest.addData(&library) ||
            QString::fromLatin1(digest.result().toHex()).compare(object.value("sha256").toString(), Qt::CaseInsensitive) != 0) {
            return false;
        }
        ++verified;
    }
    return verified == core_libraries.size();
#else
    (void)directory;
    (void)manifest_path;
    return true;
#endif
}

bool WindowsGgmlRuntime::available()
{
#ifdef AI_FILE_SORTER_LIGHT
    return GetModuleHandleW(L"llama.dll") && GetModuleHandleW(L"ggml.dll");
#else
    return true;
#endif
}

bool WindowsGgmlRuntime::installed(const std::filesystem::path& application_directory)
{
    const auto directory = GgmlRuntimePaths::resolve_windows_cpu_runtime_dir(application_directory / "aifilesorter-bin.exe");
    return directory && matches_manifest(*directory, application_directory / "BackendPacks.json");
}

std::optional<WindowsGgmlRuntime::LoadError> WindowsGgmlRuntime::lock_installation(
    const std::filesystem::path& directory)
{
#ifdef AI_FILE_SORTER_LIGHT
    if (installation_lock == INVALID_HANDLE_VALUE) {
        const auto path = directory / L"backend-install.lock";
        installation_lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (installation_lock == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
                return LoadError{path, error};
            }
        }
    }
#else
    (void)directory;
#endif
    return std::nullopt;
}

bool WindowsGgmlRuntime::unlock_for_installation()
{
#ifdef AI_FILE_SORTER_LIGHT
    if (available()) {
        return false;
    }
    if (installation_lock != INVALID_HANDLE_VALUE) {
        if (!CloseHandle(installation_lock)) {
            return false;
        }
        installation_lock = INVALID_HANDLE_VALUE;
    }
#endif
    return true;
}

namespace {

class ScopedLoaderErrorMode {
public:
    ScopedLoaderErrorMode()
        : active_(SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &previous_) != 0)
    {
    }

    ~ScopedLoaderErrorMode()
    {
        if (active_) {
            SetThreadErrorMode(previous_, nullptr);
        }
    }

    ScopedLoaderErrorMode(const ScopedLoaderErrorMode&) = delete;
    ScopedLoaderErrorMode& operator=(const ScopedLoaderErrorMode&) = delete;

private:
    DWORD previous_{0};
    bool active_;
};

} // namespace

std::optional<WindowsGgmlRuntime::LoadError> WindowsGgmlRuntime::preload(
    const std::filesystem::path& directory)
{
    constexpr std::array runtime_libraries = {
        L"ggml-base.dll",
        L"ggml-cpu.dll",
        L"ggml.dll",
        L"llama.dll",
        L"llama-common.dll",
#ifdef AI_FILE_SORTER_HAS_MTMD
        L"mtmd.dll",
#endif
    };
    const auto absolute_directory = std::filesystem::absolute(directory);
    const ScopedLoaderErrorMode suppress_loader_dialogs;
    for (const auto* filename : runtime_libraries) {
        const auto library_path = absolute_directory / filename;
        // Keep the module reference until process exit so delay-load imports
        // reuse these modules instead of performing another DLL path search.
        if (!LoadLibraryExW(library_path.c_str(), nullptr,
                            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) {
            return LoadError{library_path, GetLastError()};
        }
    }
    return std::nullopt;
}
#endif
