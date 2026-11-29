#include <windows.h>

#include <QApplication>
#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>
#include <QUrl>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <utility>

#include "GgmlRuntimePaths.hpp"
#include "WindowsGgmlRuntime.hpp"
#include "BackendInstallPaths.hpp"
#include "BackendMaintenance.hpp"
#include "ApplicationRestart.hpp"
#include "UpdaterLaunchOptions.hpp"
#include "WindowsCudaProbe.hpp"
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((HANDLE) - 4)
#endif
using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(HANDLE);
using SetProcessDpiAwarenessFn = HRESULT(WINAPI*)(int);  // 2 = PROCESS_PER_MONITOR_DPI_AWARE

#ifndef AIFS_MAIN_EXECUTABLE_NAME
#define AIFS_MAIN_EXECUTABLE_NAME "aifilesorter.exe"
#endif

namespace {

enum class BackendOverride { None, ForceOn, ForceOff };

enum class BackendSelection { Cpu, Cuda, Vulkan };

constexpr const char* kVulkanRuntimeDllEnv = "AI_FILE_SORTER_VULKAN_RUNTIME_DLL";

BackendOverride parseBackendOverride(QString value) {
    value = value.trimmed().toLower();
    if (value == QLatin1String("on")) {
        return BackendOverride::ForceOn;
    }
    if (value == QLatin1String("off")) {
        return BackendOverride::ForceOff;
    }
    return BackendOverride::None;
}

bool enableSecureDllSearch() {
#if defined(_WIN32_WINNT) && _WIN32_WINNT >= 0x0602
    return SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) != 0;
#else
    // Only available on Windows 7+ with KB2533623. Try to enable if present.
    typedef BOOL(WINAPI * SetDefaultDllDirectoriesFunc)(DWORD);
    if (const HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll")) {
        if (const auto fn =
                reinterpret_cast<SetDefaultDllDirectoriesFunc>(GetProcAddress(kernel32, "SetDefaultDllDirectories"))) {
            return fn(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) != 0;
        }
    }
    return false;
#endif
}

void addDllDirectoryChecked(const QString& directory) {
    if (directory.isEmpty()) {
        return;
    }
    const std::wstring wideDir = QDir::toNativeSeparators(directory).toStdWString();
    if (AddDllDirectory(wideDir.c_str()) == nullptr) {
        qWarning().noquote() << "AddDllDirectory failed for" << QDir::toNativeSeparators(directory) << "- error"
                             << GetLastError();
    } else {
        qInfo().noquote() << "Registered DLL directory" << QDir::toNativeSeparators(directory);
    }
}

std::filesystem::path windows_executable_path(const QString& exeDir);

QStringList candidateGgmlDirectories(const QString& exeDir, const QString& variant) {
    if (variant == QStringLiteral("wocuda")) {
        QStringList candidates;
        const auto cpuCandidates =
            GgmlRuntimePaths::windows_cpu_runtime_candidate_dirs(windows_executable_path(exeDir));
        for (const auto& candidate : cpuCandidates) {
            candidates << QString::fromStdWString(candidate.wstring());
        }
        return candidates;
    }

    QStringList candidates;
#ifdef AI_FILE_SORTER_LIGHT_USER_BACKENDS
    const auto user_root = BackendInstallPaths::root(std::filesystem::path(exeDir.toStdWString()));
    candidates << QDir(QString::fromStdWString(user_root.wstring())).filePath(QStringLiteral("lib/ggml/%1").arg(variant));
#endif
    candidates << QDir(exeDir).filePath(QStringLiteral("lib/ggml/%1").arg(variant));
    candidates << QDir(exeDir).filePath(QStringLiteral("ggml/%1").arg(variant));
    return candidates;
}

QStringList requiredGgmlPayloadFiles(BackendSelection selection) {
    QStringList required = {
        QStringLiteral("llama.dll"),
        QStringLiteral("ggml.dll"),
    };
    switch (selection) {
        case BackendSelection::Cuda:
            required << QStringLiteral("ggml-cuda.dll");
            break;
        case BackendSelection::Vulkan:
            required << QStringLiteral("ggml-vulkan.dll");
            break;
        case BackendSelection::Cpu:
            required << QStringLiteral("ggml-cpu.dll");
            break;
        default:
            break;
    }
    return required;
}

bool hasRequiredGgmlPayload(const QString& directory, BackendSelection selection) {
    const QDir dir(directory);
    if (!dir.exists()) {
        return false;
    }

    for (const QString& filename : requiredGgmlPayloadFiles(selection)) {
        if (!QFileInfo::exists(dir.filePath(filename))) {
            return false;
        }
    }
    return true;
}

QString pickCudaProbeDirectory(const QString& exeDir, bool* payloadPresent = nullptr) {
    const QStringList candidates = candidateGgmlDirectories(exeDir, QStringLiteral("wcuda"));
    for (const QString& candidate : candidates) {
        if (hasRequiredGgmlPayload(candidate, BackendSelection::Cuda)) {
            if (payloadPresent) {
                *payloadPresent = true;
            }
            return candidate;
        }
    }

    for (const QString& candidate : candidates) {
        if (QDir(candidate).exists()) {
            if (payloadPresent) {
                *payloadPresent = false;
            }
            return candidate;
        }
    }

    if (payloadPresent) {
        *payloadPresent = false;
    }
    return QString();
}

std::filesystem::path windows_executable_path(const QString& exeDir) {
    return std::filesystem::path(exeDir.toStdWString()) /
           std::filesystem::path(QString::fromLatin1(AIFS_MAIN_EXECUTABLE_NAME).toStdWString());
}

struct ScopedThreadErrorMode {
    DWORD previousMode{0};
    bool active{false};

    explicit ScopedThreadErrorMode(DWORD mode) { active = SetThreadErrorMode(mode, &previousMode) != 0; }

    ~ScopedThreadErrorMode() {
        if (active) {
            SetThreadErrorMode(previousMode, nullptr);
        }
    }
};

struct LibraryHandle {
    HMODULE value{nullptr};

    LibraryHandle() = default;
    explicit LibraryHandle(HMODULE handle) : value(handle) {}
    LibraryHandle(const LibraryHandle&) = delete;
    LibraryHandle& operator=(const LibraryHandle&) = delete;

    LibraryHandle(LibraryHandle&& other) noexcept : value(other.value) { other.value = nullptr; }

    LibraryHandle& operator=(LibraryHandle&& other) noexcept {
        if (this != &other) {
            reset(other.value);
            other.value = nullptr;
        }
        return *this;
    }

    ~LibraryHandle() { reset(); }

    void reset(HMODULE handle = nullptr) {
        if (value) {
            FreeLibrary(value);
        }
        value = handle;
    }

    [[nodiscard]] bool valid() const { return value != nullptr; }
};

enum class VulkanLoaderSource { Bundled, System };

QString system_vulkan_loader_marker() {
    return QStringLiteral("vulkan-1.dll");
}

bool is_system_vulkan_loader_marker(const QString& path) {
    return QString::compare(path, system_vulkan_loader_marker(), Qt::CaseInsensitive) == 0;
}

void append_unique_path(QStringList& paths, const QString& path) {
    if (path.isEmpty()) {
        return;
    }

    const QFileInfo info(path);
    const QString comparable = info.exists() ? info.absoluteFilePath() : path;
    for (const QString& existing : paths) {
        const QFileInfo existingInfo(existing);
        const QString existingComparable = existingInfo.exists() ? existingInfo.absoluteFilePath() : existing;
        if (QString::compare(existingComparable, comparable, Qt::CaseInsensitive) == 0) {
            return;
        }
    }
    paths << path;
}

QString first_packaged_vulkan_backend_dir(const QString& exeDir) {
    const QStringList candidates = candidateGgmlDirectories(exeDir, QStringLiteral("wvulkan"));
    for (const QString& candidate : candidates) {
        if (hasRequiredGgmlPayload(candidate, BackendSelection::Vulkan)) {
            return candidate;
        }
        if (QDir(candidate).exists()) {
            qWarning().noquote() << "Ignoring Vulkan GGML directory without expected payload:"
                                 << QDir::toNativeSeparators(candidate);
        }
    }
    return QString();
}

QStringList bundled_vulkan_loader_candidates(const QString& exeDir, const QString& ggmlDir) {
    QStringList candidates;

    if (!ggmlDir.isEmpty()) {
        const QString ggmlLoader = QDir(ggmlDir).filePath(QStringLiteral("vulkan-1.dll"));
        if (QFileInfo::exists(ggmlLoader)) {
            append_unique_path(candidates, ggmlLoader);
        }
    }

    const auto resolvedPayloadDir =
        GgmlRuntimePaths::resolve_windows_vulkan_payload_dir(windows_executable_path(exeDir));
    if (resolvedPayloadDir) {
        const QString loader = QString::fromStdWString((*resolvedPayloadDir / "vulkan-1.dll").wstring());
        if (QFileInfo::exists(loader)) {
            append_unique_path(candidates, loader);
        }
    } else {
        const auto payloadCandidates =
            GgmlRuntimePaths::windows_vulkan_payload_candidate_dirs(windows_executable_path(exeDir));
        for (const auto& candidate : payloadCandidates) {
            const QString loader = QString::fromStdWString((candidate / "vulkan-1.dll").wstring());
            if (QFileInfo::exists(loader)) {
                append_unique_path(candidates, loader);
            }
        }
    }

    return candidates;
}

LibraryHandle load_vulkan_loader(const QString& path, VulkanLoaderSource source) {
    const ScopedThreadErrorMode suppressLoaderDialogs(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    (void) suppressLoaderDialogs;

    const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
    const DWORD flags = source == VulkanLoaderSource::System
                            ? LOAD_LIBRARY_SEARCH_SYSTEM32
                            : (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    return LibraryHandle(LoadLibraryExW(native.c_str(), nullptr, flags));
}

bool vulkan_loader_has_required_exports(const QString& path, VulkanLoaderSource source) {
    LibraryHandle module = load_vulkan_loader(path, source);
    if (!module.valid()) {
        qWarning().noquote() << "Rejected Vulkan runtime loader" << QDir::toNativeSeparators(path)
                             << "- LoadLibraryEx failed with error" << GetLastError();
        return false;
    }

    constexpr std::array requiredSymbols = {
        "vkGetInstanceProcAddr",
        "vkGetPhysicalDeviceFeatures2",
    };
    for (const char* symbol : requiredSymbols) {
        if (!GetProcAddress(module.value, symbol)) {
            qWarning().noquote() << "Rejected Vulkan runtime loader" << QDir::toNativeSeparators(path)
                                 << "- missing required export" << symbol;
            return false;
        }
    }

    return true;
}

QString resolve_compatible_vulkan_loader(const QString& exeDir, const QString& ggmlDir) {
    const QString localLoader = QDir(ggmlDir).filePath(QStringLiteral("vulkan-1.dll"));
    if (QFileInfo::exists(localLoader) &&
        !vulkan_loader_has_required_exports(localLoader, VulkanLoaderSource::Bundled)) {
        qWarning().noquote() << "Packaged Vulkan backend has an incompatible colocated loader; "
                                "disabling Vulkan so CPU fallback can start cleanly.";
        return QString();
    }

    for (const QString& candidate : bundled_vulkan_loader_candidates(exeDir, ggmlDir)) {
        if (vulkan_loader_has_required_exports(candidate, VulkanLoaderSource::Bundled)) {
            qInfo().noquote() << "Detected compatible bundled Vulkan runtime at" << QDir::toNativeSeparators(candidate);
            return QFileInfo(candidate).absoluteFilePath();
        }
    }

    const QString systemLoader = system_vulkan_loader_marker();
    if (vulkan_loader_has_required_exports(systemLoader, VulkanLoaderSource::System)) {
        qInfo().noquote() << "Detected compatible system Vulkan runtime.";
        return systemLoader;
    }

    return QString();
}

bool isVulkanRuntimeAvailable(const QString& exeDir, QString* detectedRuntimeDll = nullptr) {
    const QString ggmlDir = first_packaged_vulkan_backend_dir(exeDir);
    if (ggmlDir.isEmpty()) {
        qInfo().noquote() << "Packaged Vulkan backend payload not found; Vulkan unavailable.";
        return false;
    }

    const QString runtimeDll = resolve_compatible_vulkan_loader(exeDir, ggmlDir);
    if (runtimeDll.isEmpty()) {
        qWarning().noquote() << "No compatible Vulkan runtime loader was found; Vulkan unavailable.";
        return false;
    }

    if (detectedRuntimeDll && !is_system_vulkan_loader_marker(runtimeDll)) {
        *detectedRuntimeDll = runtimeDll;
    }
    return true;
}

void appendToProcessPath(const QString& directory, bool prepend = false) {
    if (directory.isEmpty()) {
        return;
    }

    QByteArray path = qgetenv("PATH");
    const QByteArray nativeDirectory = QDir::toNativeSeparators(directory).toUtf8();
    if (prepend) {
        if (!path.isEmpty()) {
            path.prepend(';');
        }
        path.prepend(nativeDirectory);
    } else {
        if (!path.isEmpty()) {
            path.append(';');
        }
        path.append(nativeDirectory);
    }
    qputenv("PATH", path);
    qInfo().noquote() << (prepend ? "Prepended to PATH:" : "Added to PATH:") << QDir::toNativeSeparators(directory);
    qInfo().noquote() << "Current PATH:" << QString::fromUtf8(qgetenv("PATH"));
}

bool promptCudaDownload() {
    const auto response =
        QMessageBox::warning(nullptr, QObject::tr("CUDA Runtime Missing or Incompatible"),
                             QObject::tr("A compatible NVIDIA GPU was detected, but the required CUDA runtime for the "
                                         "bundled CUDA backend could not be found or initialized.\n\n"
                                         "CUDA is required for GPU acceleration in this application.\n\n"
                                         "Would you like to download and install it now?"),
                             QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok);

    if (response == QMessageBox::Ok) {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://developer.nvidia.com/cuda-downloads")));
        return true;
    }
    return false;
}

struct LaunchResult {
    bool started{false};
    int exitCode{EXIT_FAILURE};
};

LaunchResult launchMainExecutable(const QString& executablePath, const QStringList& arguments, bool disableCuda,
                                  const QString& backendTag, const QString& ggmlDir, const QString& llamaDevice,
                                  const QProcessEnvironment& extraEnvironment, bool waitForExit) {
    QFileInfo exeInfo(executablePath);
    if (!exeInfo.exists()) {
        return {};
    }

    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("PATH"), QString::fromUtf8(qgetenv("PATH")));
    environment.insert(QStringLiteral("GGML_DISABLE_CUDA"), disableCuda ? QStringLiteral("1") : QStringLiteral("0"));
    environment.insert(QStringLiteral("AI_FILE_SORTER_GPU_BACKEND"), backendTag);
    environment.insert(QStringLiteral("AI_FILE_SORTER_GGML_DIR"), ggmlDir);
    environment.insert(QStringLiteral("LLAMA_ARG_DEVICE"), llamaDevice);
    for (const QString& key : extraEnvironment.keys()) {
        environment.insert(key, extraEnvironment.value(key));
    }

    QProcess process;
    process.setProcessEnvironment(environment);
    process.setProgram(executablePath);
    process.setArguments(arguments);
    process.setWorkingDirectory(exeInfo.absolutePath());

    if (!waitForExit) {
        const bool started = process.startDetached();
        return LaunchResult{started, started ? EXIT_SUCCESS : EXIT_FAILURE};
    }

    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start();
    if (!process.waitForStarted(30000)) {
        qWarning().noquote() << "Failed to start main application executable:"
                             << QDir::toNativeSeparators(executablePath) << process.errorString();
        return {};
    }

    if (!process.waitForFinished(-1)) {
        qWarning().noquote() << "Failed while waiting for main application executable:"
                             << QDir::toNativeSeparators(executablePath) << process.errorString();
        return LaunchResult{true, EXIT_FAILURE};
    }

    if (process.exitStatus() != QProcess::NormalExit) {
        qWarning().noquote() << "Main application executable crashed:" << QDir::toNativeSeparators(executablePath);
        return LaunchResult{true, EXIT_FAILURE};
    }

    return LaunchResult{true, process.exitCode()};
}

QString resolveExecutableName(const QString& baseDir, const QString& currentExecutablePath) {
    const QStringList candidates = {QStringLiteral(AIFS_MAIN_EXECUTABLE_NAME), QStringLiteral("aifilesorter-bin.exe"),
                                    QStringLiteral("aifilesorter.exe"), QStringLiteral("AI File Sorter.exe")};

    const QString currentAbsolutePath = QFileInfo(currentExecutablePath).absoluteFilePath();

    for (const QString& candidate : candidates) {
        const QString fullPath = QDir(baseDir).filePath(candidate);
        if (!QFileInfo::exists(fullPath)) {
            continue;
        }
        if (QString::compare(QFileInfo(fullPath).absoluteFilePath(), currentAbsolutePath, Qt::CaseInsensitive) == 0) {
            continue;
        }
        return fullPath;
    }

    return QDir(baseDir).filePath(candidates.front());
}

struct BackendOverrides {
    BackendOverride cuda{BackendOverride::None};
    BackendOverride vulkan{BackendOverride::None};
    bool blindCuda{false};
    QStringList observedArgs;
};

constexpr auto kDevBlindCudaFlag = "--dev-blind-cuda";

std::optional<bool> parse_developer_bool_argument(const QString& argument, const QString& flag_name) {
    if (argument == flag_name) {
        return true;
    }

    const QString prefix = flag_name + QStringLiteral("=");
    if (!argument.startsWith(prefix)) {
        return std::nullopt;
    }

    const QString value = argument.mid(prefix.size()).trimmed().toLower();
    if (value.isEmpty() || value == QLatin1String("1") || value == QLatin1String("true") ||
        value == QLatin1String("on") || value == QLatin1String("yes")) {
        return true;
    }
    if (value == QLatin1String("0") || value == QLatin1String("false") || value == QLatin1String("off") ||
        value == QLatin1String("no")) {
        return false;
    }

    qWarning().noquote() << "Ignoring invalid value for" << flag_name << ":" << argument;
    return false;
}

bool is_bootstrapper_only_argument(const QString& argument) {
    return argument == QLatin1String(kDevBlindCudaFlag) ||
           argument.startsWith(QString::fromLatin1(kDevBlindCudaFlag) + QStringLiteral("="));
}

struct UpdaterLiveTestArgs {
    bool enabled{false};
    QString installerUrl;
    QString installerSha256;
    QString currentVersion;
    QString minVersion;
};

struct BackendAvailability {
    bool hasNvidiaDriver{false};
    bool cudaDriverInitialized{false};
    int cudaDeviceCount{0};
    bool cudaPayloadPresent{false};
    bool cudaRuntimeDetected{false};
    bool runtimeCompatible{false};
    bool cudaBackendLoadable{false};
    bool cudaAvailable{false};
    bool vulkanAvailable{false};
    bool cudaInitiallyAvailable{false};
    bool vulkanInitiallyAvailable{false};
    QString detectedCudaRuntime;
    QString detectedCudaRuntimeDirectory;
    QString detectedVulkanRuntimeDll;
    QString cudaFailureReason;
};

BackendOverrides parse_backend_overrides(const QStringList& arguments) {
    BackendOverrides overrides;
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        const QString arg = arguments.at(i);
        overrides.observedArgs << arg;
        if (arg.startsWith(QStringLiteral("--cuda="))) {
            overrides.cuda = parseBackendOverride(arg.mid(7));
        } else if (arg.startsWith(QStringLiteral("--vulkan="))) {
            overrides.vulkan = parseBackendOverride(arg.mid(9));
        } else if (const auto blind_cuda = parse_developer_bool_argument(arg, QString::fromLatin1(kDevBlindCudaFlag))) {
            overrides.blindCuda = *blind_cuda;
        }
    }
    return overrides;
}

bool consume_flag_value(const QString& argument, const char* prefix, QString& target) {
    const QString prefix_text = QString::fromLatin1(prefix);
    if (!argument.startsWith(prefix_text)) {
        return false;
    }
    target = argument.mid(prefix_text.size());
    return true;
}

UpdaterLiveTestArgs parse_updater_live_test_args(const QStringList& arguments) {
    UpdaterLiveTestArgs args;
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        const QString argument = arguments.at(i);
        if (argument == QLatin1String(UpdaterLaunchOptions::kLiveTestFlag)) {
            args.enabled = true;
            continue;
        }
        if (consume_flag_value(argument, UpdaterLaunchOptions::kLiveTestUrlFlag, args.installerUrl)) {
            continue;
        }
        if (consume_flag_value(argument, UpdaterLaunchOptions::kLiveTestSha256Flag, args.installerSha256)) {
            continue;
        }
        if (consume_flag_value(argument, UpdaterLaunchOptions::kLiveTestVersionFlag, args.currentVersion)) {
            continue;
        }
        if (consume_flag_value(argument, UpdaterLaunchOptions::kLiveTestMinVersionFlag, args.minVersion)) {
            continue;
        }
    }
    return args;
}

QProcessEnvironment build_updater_live_test_environment(const UpdaterLiveTestArgs& args) {
    QProcessEnvironment environment;
    if (!args.enabled) {
        return environment;
    }

    environment.insert(QString::fromLatin1(UpdaterLaunchOptions::kLiveTestModeEnv), QStringLiteral("1"));
    if (!args.installerUrl.isEmpty()) {
        environment.insert(QString::fromLatin1(UpdaterLaunchOptions::kLiveTestUrlEnv), args.installerUrl);
    }
    if (!args.installerSha256.isEmpty()) {
        environment.insert(QString::fromLatin1(UpdaterLaunchOptions::kLiveTestSha256Env), args.installerSha256);
    }
    if (!args.currentVersion.isEmpty()) {
        environment.insert(QString::fromLatin1(UpdaterLaunchOptions::kLiveTestVersionEnv), args.currentVersion);
    }
    if (!args.minVersion.isEmpty()) {
        environment.insert(QString::fromLatin1(UpdaterLaunchOptions::kLiveTestMinVersionEnv), args.minVersion);
    }
    return environment;
}

void log_observed_arguments(const QStringList& args) {
    if (args.isEmpty()) {
        return;
    }
    qInfo().noquote() << "Starter arguments:" << args.join(QLatin1Char(' '));
}

bool maybe_prompt_cuda_download(const BackendOverrides& overrides, const BackendAvailability& availability) {
    if (!availability.hasNvidiaDriver) {
        return false;
    }
    if (!availability.cudaPayloadPresent) {
        return false;
    }

    const bool runtimeMissing = !availability.cudaRuntimeDetected;
    const bool runtimeIncompatible =
        availability.cudaRuntimeDetected && (!availability.runtimeCompatible || !availability.cudaBackendLoadable);
    if (!runtimeMissing && !runtimeIncompatible) {
        return false;
    }
    if (overrides.cuda == BackendOverride::ForceOff) {
        return false;
    }

    const bool cudaRequested = overrides.cuda == BackendOverride::ForceOn;
    const bool vulkanUnavailable = !availability.vulkanAvailable;
    if (!cudaRequested && !vulkanUnavailable) {
        return false;
    }

    return promptCudaDownload();
}

bool validate_override_conflict(const BackendOverrides& overrides) {
    if (overrides.cuda == BackendOverride::ForceOn && overrides.vulkan == BackendOverride::ForceOn) {
        QMessageBox::critical(nullptr, QObject::tr("Launch Error"),
                              QObject::tr("Cannot enable both CUDA and Vulkan simultaneously."));
        return false;
    }
    if (overrides.cuda == BackendOverride::ForceOn && overrides.blindCuda) {
        QMessageBox::critical(
            nullptr, QObject::tr("Launch Error"),
            QObject::tr("Cannot force CUDA while %1 is active.").arg(QString::fromLatin1(kDevBlindCudaFlag)));
        return false;
    }
    return true;
}

QString cuda_runtime_name(const WindowsCudaProbe::ProbeResult& cudaProbe) {
    if (cudaProbe.runtime_library_path.empty()) {
        return QString();
    }
    return QFileInfo(QString::fromStdWString(cudaProbe.runtime_library_path.wstring())).fileName();
}

QString cuda_runtime_directory(const WindowsCudaProbe::ProbeResult& cudaProbe) {
    if (cudaProbe.runtime_library_path.empty()) {
        return QString();
    }
    return QFileInfo(QString::fromStdWString(cudaProbe.runtime_library_path.wstring())).absolutePath();
}

BackendAvailability detect_backend_availability(const QString& exeDir, const WindowsCudaProbe::ProbeResult& cudaProbe,
                                                bool cudaPayloadPresent) {
    BackendAvailability availability;
    availability.hasNvidiaDriver = cudaProbe.driver_present;
    availability.cudaDriverInitialized = cudaProbe.driver_initialized;
    availability.cudaDeviceCount = cudaProbe.device_count;
    availability.cudaPayloadPresent = cudaPayloadPresent;
    availability.cudaRuntimeDetected = cudaProbe.runtime_present;
    availability.runtimeCompatible = cudaProbe.runtime_usable;
    availability.cudaBackendLoadable = cudaPayloadPresent && cudaProbe.backend_loadable;
    availability.detectedCudaRuntime = cuda_runtime_name(cudaProbe);
    availability.detectedCudaRuntimeDirectory = cuda_runtime_directory(cudaProbe);
    availability.cudaAvailable = WindowsCudaProbe::can_select_cuda_backend(cudaProbe, cudaPayloadPresent);
    availability.vulkanAvailable = isVulkanRuntimeAvailable(exeDir, &availability.detectedVulkanRuntimeDll);
    availability.cudaInitiallyAvailable = availability.cudaAvailable;
    availability.vulkanInitiallyAvailable = availability.vulkanAvailable;

    if (!cudaProbe.failure_reason.empty()) {
        availability.cudaFailureReason = QString::fromStdString(cudaProbe.failure_reason);
    }

    if (availability.hasNvidiaDriver && (!availability.cudaDriverInitialized || availability.cudaDeviceCount <= 0)) {
        availability.cudaFailureReason = QStringLiteral("driver-unusable");
    } else if (availability.hasNvidiaDriver && availability.cudaRuntimeDetected && !availability.runtimeCompatible) {
        availability.cudaFailureReason = QStringLiteral("runtime-unusable");
    } else if (availability.hasNvidiaDriver && availability.runtimeCompatible && !availability.cudaBackendLoadable) {
        availability.cudaFailureReason =
            availability.cudaPayloadPresent ? QStringLiteral("backend-mismatch") : QStringLiteral("backend-missing");
        qWarning().noquote() << "Detected CUDA runtime"
                             << (availability.detectedCudaRuntime.isEmpty() ? QStringLiteral("<unknown>")
                                                                            : availability.detectedCudaRuntime)
                             << "but the bundled ggml-cuda backend could not be loaded."
                             << "Win32 loader error:" << cudaProbe.backend_load_error
                             << "Falling back to alternate backend.";
    }
    return availability;
}

void apply_override_flags(const BackendOverrides& overrides, BackendAvailability& availability) {
    if (overrides.cuda == BackendOverride::ForceOff) {
        availability.cudaAvailable = false;
        qInfo().noquote() << "CUDA manually disabled via --cuda=off.";
    }
    if (overrides.vulkan == BackendOverride::ForceOff) {
        availability.vulkanAvailable = false;
        qInfo().noquote() << "Vulkan manually disabled via --vulkan=off.";
    }
}

BackendSelection resolve_backend_selection(const BackendOverrides& overrides, const BackendAvailability& availability) {
    BackendSelection selection = BackendSelection::Cpu;
    if (overrides.vulkan == BackendOverride::ForceOn) {
        if (availability.vulkanAvailable) {
            return BackendSelection::Vulkan;
        }
        qWarning().noquote() << "Vulkan forced but not detected; ignoring request.";
    }
    if (overrides.cuda == BackendOverride::ForceOn) {
        if (availability.cudaAvailable) {
            return BackendSelection::Cuda;
        }
        qWarning().noquote() << "CUDA forced but not detected; ignoring request.";
    }
    if (availability.cudaAvailable) {
        return BackendSelection::Cuda;
    }
    if (availability.vulkanAvailable) {
        return BackendSelection::Vulkan;
    }
    return selection;
}

QString incompatible_runtime_message(const BackendAvailability& availability) {
    if (availability.cudaRuntimeDetected && !availability.runtimeCompatible) {
        return QStringLiteral("CUDA runtime ignored due to incompatibility; using CPU backend.");
    }
    if (availability.cudaRuntimeDetected && availability.runtimeCompatible && !availability.cudaBackendLoadable) {
        return availability.cudaPayloadPresent ? QStringLiteral(
                                                     "CUDA runtime detected, but the packaged ggml-cuda backend could "
                                                     "not be loaded; using CPU backend.")
                                               : QStringLiteral(
                                                     "CUDA runtime detected, but this build does not include a "
                                                     "packaged CUDA backend; using CPU backend.");
    }
    return QStringLiteral("No GPU runtime detected; using CPU backend.");
}

QString cpu_backend_message(const BackendAvailability& availability) {
    if (!availability.cudaAvailable && !availability.vulkanAvailable) {
        return incompatible_runtime_message(availability);
    }
    if (availability.cudaInitiallyAvailable && !availability.cudaAvailable) {
        return QStringLiteral("CUDA runtime ignored due to override; using CPU backend.");
    }
    if (availability.vulkanInitiallyAvailable && !availability.vulkanAvailable) {
        return QStringLiteral("Vulkan runtime ignored due to override; using CPU backend.");
    }
    return QStringLiteral("CUDA and Vulkan explicitly disabled; using CPU backend.");
}

void enable_per_monitor_dpi_awareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        const auto set_ctx =
            reinterpret_cast<SetProcessDpiAwarenessContextFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (set_ctx && set_ctx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
    }
    HMODULE shcore = LoadLibraryW(L"Shcore.dll");
    if (shcore) {
        const auto set_awareness =
            reinterpret_cast<SetProcessDpiAwarenessFn>(GetProcAddress(shcore, "SetProcessDpiAwareness"));
        if (set_awareness) {
            set_awareness(2);  // PROCESS_PER_MONITOR_DPI_AWARE
        }
        FreeLibrary(shcore);
    }
}

void log_runtime_availability(const BackendAvailability& availability, BackendSelection selection) {
    const QString availabilityLine =
        QStringLiteral("Runtime availability: CUDA=%1 Vulkan=%2")
            .arg(availability.cudaInitiallyAvailable ? QStringLiteral("yes") : QStringLiteral("no"))
            .arg(availability.vulkanInitiallyAvailable ? QStringLiteral("yes") : QStringLiteral("no"));
    qInfo().noquote() << availabilityLine;

    switch (selection) {
        case BackendSelection::Vulkan:
            qInfo().noquote() << "Backend selection: Vulkan (CUDA unavailable; priority order CUDA → Vulkan → CPU).";
            break;
        case BackendSelection::Cuda:
            qInfo().noquote() << "Backend selection: CUDA (priority order CUDA → Vulkan → CPU).";
            break;
        case BackendSelection::Cpu:
        default:
            qInfo().noquote() << cpu_backend_message(availability);
            break;
    }
}

QString ggml_variant_for_selection(BackendSelection selection) {
    switch (selection) {
        case BackendSelection::Cuda:
            return QStringLiteral("wcuda");
        case BackendSelection::Vulkan:
            return QStringLiteral("wvulkan");
        case BackendSelection::Cpu:
        default:
            return QStringLiteral("wocuda");
    }
}

QString resolve_ggml_directory(const QString& exeDir, const QString& variant, BackendSelection selection,
                               bool showError = true) {
    const QStringList candidates = candidateGgmlDirectories(exeDir, variant);
    for (const QString& candidate : candidates) {
        if (hasRequiredGgmlPayload(candidate, selection)) {
            if (candidate != candidates.front()) {
                qInfo().noquote() << "Primary GGML directory missing; using fallback"
                                  << QDir::toNativeSeparators(candidate);
            }
            return candidate;
        }
        if (QDir(candidate).exists()) {
            qWarning().noquote() << "Ignoring GGML directory without expected payload:"
                                 << QDir::toNativeSeparators(candidate);
        }
    }

    if (showError) {
        QMessageBox::critical(
            nullptr, QObject::tr("Missing GGML Runtime"),
            QObject::tr("Could not locate usable backend runtime DLLs.\nTried:\n%1\n%2")
                .arg(QDir::toNativeSeparators(candidates.value(0)), QDir::toNativeSeparators(candidates.value(1))));
    }
    return QString();
}

void configure_runtime_paths(const QString& exeDir, const QString& ggmlPath, bool secureSearchEnabled, bool useCuda,
                             bool useVulkan, const QString& cudaRuntimeDir = QString(),
                             const QString& vulkanRuntimeDll = QString()) {
    appendToProcessPath(ggmlPath, true);
    if (secureSearchEnabled) {
        addDllDirectoryChecked(ggmlPath);
    }

    QStringList additionalDllRoots;
    additionalDllRoots << QDir(exeDir).filePath(QStringLiteral("lib/precompiled/cpu/bin"));
    if (useCuda) {
        if (!cudaRuntimeDir.isEmpty()) {
            additionalDllRoots << cudaRuntimeDir;
        }
        additionalDllRoots << QDir(exeDir).filePath(QStringLiteral("lib/precompiled/cuda/bin"));
    }
    if (useVulkan) {
        const QFileInfo vulkanRuntimeInfo(vulkanRuntimeDll);
        if (vulkanRuntimeInfo.exists() && vulkanRuntimeInfo.isAbsolute()) {
            additionalDllRoots << vulkanRuntimeInfo.absolutePath();
        }
        const auto payloadCandidates =
            GgmlRuntimePaths::windows_vulkan_payload_candidate_dirs(windows_executable_path(exeDir));
        for (const auto& candidate : payloadCandidates) {
            additionalDllRoots << QString::fromStdWString(candidate.wstring());
        }
    }
    additionalDllRoots << QDir(exeDir).filePath(QStringLiteral("bin"));
    additionalDllRoots << exeDir;
    for (const QString& dir : additionalDllRoots) {
        if (!QDir(dir).exists()) {
            continue;
        }
        appendToProcessPath(dir);
        if (secureSearchEnabled) {
            addDllDirectoryChecked(dir);
        }
    }
}

QStringList build_forwarded_args(const QStringList& arguments, bool& console_log_flag) {
    QStringList forwardedArgs;
    console_log_flag = false;
    for (qsizetype i = 1; i < arguments.size(); ++i) {
        const QString arg = arguments.at(i);
        if (is_bootstrapper_only_argument(arg)) {
            continue;
        }
        if (arg == QStringLiteral("--console-log")) {
            console_log_flag = true;
        }
        forwardedArgs.append(arg);
    }
    forwardedArgs.prepend(QStringLiteral("--allow-direct-launch"));
    if (console_log_flag && !forwardedArgs.contains(QStringLiteral("--console-log"))) {
        forwardedArgs.append(QStringLiteral("--console-log"));
    }
    return forwardedArgs;
}

bool has_argument_prefix(const QStringList& args, const QString& prefix) {
    for (const QString& arg : args) {
        if (arg.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}

bool is_headless_invocation(const QStringList& forwardedArgs) {
    return forwardedArgs.contains(QStringLiteral("--headless")) ||
           forwardedArgs.contains(QStringLiteral("--headless-apply")) ||
           forwardedArgs.contains(QStringLiteral("--headless-help")) ||
           forwardedArgs.contains(QStringLiteral("--plugin-entitlement-info")) ||
           forwardedArgs.contains(QStringLiteral("--plugin-entitlement-activate")) ||
           forwardedArgs.contains(QStringLiteral("--activate-plugin-license")) ||
           forwardedArgs.contains(QStringLiteral("--self-test")) ||
           has_argument_prefix(forwardedArgs, QStringLiteral("--self-test=")) ||
           forwardedArgs.contains(QStringLiteral("--visual-gpu-probe")) ||
           has_argument_prefix(forwardedArgs, QStringLiteral("--visual-gpu-probe="));
}

QString backend_tag_for_selection(BackendSelection selection) {
    switch (selection) {
        case BackendSelection::Cuda:
            return QStringLiteral("cuda");
        case BackendSelection::Vulkan:
            return QStringLiteral("vulkan");
        case BackendSelection::Cpu:
        default:
            return QStringLiteral("cpu");
    }
}

QString llama_device_for_selection(BackendSelection selection) {
    switch (selection) {
        case BackendSelection::Cuda:
            return QStringLiteral("cuda");
        case BackendSelection::Vulkan:
            return QStringLiteral("vulkan");
        case BackendSelection::Cpu:
        default:
            return QString();
    }
}

int launch_main_process(const QString& mainExecutable, const QStringList& forwardedArgs, BackendSelection selection,
                        const QString& ggmlPath, const QString& vulkanRuntimeDll,
                        const UpdaterLiveTestArgs& updaterLiveTest, bool waitForExit, bool showErrors) {
    const bool disableCudaEnv = (selection != BackendSelection::Cuda);
    const QString backendTag = backend_tag_for_selection(selection);
    const QString llamaDevice = llama_device_for_selection(selection);
    QProcessEnvironment launchEnvironment = build_updater_live_test_environment(updaterLiveTest);
    if (selection == BackendSelection::Vulkan && !vulkanRuntimeDll.isEmpty() &&
        !is_system_vulkan_loader_marker(vulkanRuntimeDll)) {
        launchEnvironment.insert(QString::fromLatin1(kVulkanRuntimeDllEnv), vulkanRuntimeDll);
    }
    const LaunchResult result = launchMainExecutable(mainExecutable, forwardedArgs, disableCudaEnv, backendTag,
                                                     ggmlPath, llamaDevice, launchEnvironment, waitForExit);
    if (!result.started) {
        if (showErrors) {
            QMessageBox::critical(
                nullptr, QObject::tr("Launch Failed"),
                QObject::tr("Failed to launch the main application executable:\n%1").arg(mainExecutable));
        }
        return EXIT_FAILURE;
    }
    return result.exitCode;
}

}  // namespace

int main(int argc, char* argv[]) {
    if (!ApplicationRestart::wait_for_previous_instance()) return EXIT_FAILURE;
    enable_per_monitor_dpi_awareness();
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);

    const QString exeDir = QCoreApplication::applicationDirPath();
    QDir::setCurrent(exeDir);

    const bool secureSearchEnabled = enableSecureDllSearch();
    if (!secureSearchEnabled) {
        qWarning() << "SetDefaultDllDirectories unavailable; relying on PATH order for DLL resolution.";
    }

    BackendOverrides overrides = parse_backend_overrides(app.arguments());
    const UpdaterLiveTestArgs updaterLiveTest = parse_updater_live_test_args(app.arguments());
    bool console_log_flag = false;
    QStringList forwardedArgs = build_forwarded_args(app.arguments(), console_log_flag);
    const bool headlessInvocation = is_headless_invocation(forwardedArgs);
    log_observed_arguments(overrides.observedArgs);
    if (!validate_override_conflict(overrides)) {
        return EXIT_FAILURE;
    }

#ifdef AI_FILE_SORTER_LIGHT
    BackendMaintenance maintenance(std::filesystem::path(exeDir.toStdWString()));
    if (const auto error = maintenance.apply_pending(); !error.isEmpty()) qWarning().noquote() << error;
    const auto cpu_runtime = GgmlRuntimePaths::resolve_windows_cpu_runtime_dir(windows_executable_path(exeDir));
    const auto manifest = std::filesystem::path(exeDir.toStdWString()) / L"BackendPacks.json";
    if (!cpu_runtime || !WindowsGgmlRuntime::matches_manifest(*cpu_runtime, manifest)) {
        const QString mainExecutable = resolveExecutableName(exeDir, QCoreApplication::applicationFilePath());
        return launch_main_process(mainExecutable, forwardedArgs, BackendSelection::Cpu,
                                   QString(), QString(), updaterLiveTest,
                                   headlessInvocation, !headlessInvocation);
    }
#endif

    bool cudaPayloadPresent = false;
    WindowsCudaProbe::ProbeResult cudaProbe;
    if (overrides.blindCuda) {
        qInfo().noquote() << "Developer override active:" << QString::fromLatin1(kDevBlindCudaFlag)
                          << "- skipping CUDA detection.";
    } else {
        const QString cudaProbeDir = pickCudaProbeDirectory(exeDir, &cudaPayloadPresent);
        if (!cudaProbeDir.isEmpty()) {
            qInfo().noquote() << "Detected packaged CUDA runtime payload at" << QDir::toNativeSeparators(cudaProbeDir);
        }

        std::optional<std::filesystem::path> packagedCudaBackendDir;
        if (cudaPayloadPresent && !cudaProbeDir.isEmpty()) {
            packagedCudaBackendDir = std::filesystem::path(cudaProbeDir.toStdWString());
        }
        cudaProbe = WindowsCudaProbe::probe(packagedCudaBackendDir);
    }

    BackendAvailability availability = detect_backend_availability(exeDir, cudaProbe, cudaPayloadPresent);
    apply_override_flags(overrides, availability);
    if (!headlessInvocation && maybe_prompt_cuda_download(overrides, availability)) {
        return EXIT_SUCCESS;
    }
    BackendSelection selection = resolve_backend_selection(overrides, availability);

    QString ggmlVariant = ggml_variant_for_selection(selection);
    QString ggmlPath = resolve_ggml_directory(exeDir, ggmlVariant, selection, /*showError=*/false);
    if (ggmlPath.isEmpty()) {
        qWarning().noquote() << "Backend runtime directory missing for selection" << ggmlVariant
                             << "- attempting fallback.";

        BackendSelection fallbackSelection = BackendSelection::Cpu;
        if (selection == BackendSelection::Vulkan && availability.cudaAvailable) {
            fallbackSelection = BackendSelection::Cuda;
        } else if (selection == BackendSelection::Cuda && availability.vulkanAvailable) {
            fallbackSelection = BackendSelection::Vulkan;
        }

        if (fallbackSelection != selection) {
            qInfo().noquote() << "Falling back to backend" << backend_tag_for_selection(fallbackSelection)
                              << "due to missing runtime directory.";
            selection = fallbackSelection;
            ggmlVariant = ggml_variant_for_selection(selection);
        } else {
            qInfo().noquote() << "Falling back to CPU backend.";
            selection = BackendSelection::Cpu;
            ggmlVariant = ggml_variant_for_selection(selection);
        }

        ggmlPath = resolve_ggml_directory(exeDir, ggmlVariant, selection,
                                          /*showError=*/!headlessInvocation);
        if (ggmlPath.isEmpty()) {
            return EXIT_FAILURE;
        }
    }

    log_runtime_availability(availability, selection);

    const bool useCuda = (selection == BackendSelection::Cuda);
    const bool useVulkan = (selection == BackendSelection::Vulkan);
    configure_runtime_paths(exeDir, ggmlPath, secureSearchEnabled, useCuda, useVulkan,
                            availability.detectedCudaRuntimeDirectory, availability.detectedVulkanRuntimeDll);

    if (console_log_flag && !headlessInvocation) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
        freopen_s(&f, "CONIN$", "r", stdin);
    }

    const QString mainExecutable = resolveExecutableName(exeDir, QCoreApplication::applicationFilePath());
    return launch_main_process(mainExecutable, forwardedArgs, selection, ggmlPath,
                               availability.detectedVulkanRuntimeDll, updaterLiveTest,
                               /*waitForExit=*/headlessInvocation,
                               /*showErrors=*/!headlessInvocation);
}
