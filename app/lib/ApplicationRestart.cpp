#include "ApplicationRestart.hpp"
#include "DialogUtils.hpp"
#include "Logger.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <algorithm>


namespace {
constexpr const char* kParentPidEnvironment = "AI_FILE_SORTER_RESTART_PARENT_PID";
QStringList original_arguments;
bool arguments_remembered = false;

bool one_time_action(const QString& argument)
{
    static const QStringList actions = {"--show-llm-selection", "--select-llm", "--llm-selection",
        "--show-review-history", "--review-history", "--action-history", "--show-cache-maintenance",
        "--cache-maintenance", "--clear-cache", "--clean-cache"};
    return actions.contains(argument);
}

bool start_detached(const ApplicationRestart::LaunchPlan& plan, QString& error)
{
    QProcess process;
    process.setProgram(plan.program);
    process.setArguments(plan.arguments);
    process.setProcessEnvironment(plan.environment);
    process.setWorkingDirectory(QDir::currentPath());
    if (process.startDetached()) return true;
    error = process.errorString();
    return false;
}

QString restart_text(const char* source)
{
    return QCoreApplication::translate("ApplicationRestart", source);
}

}

void ApplicationRestart::remember_arguments(int argc, char* const* argv)
{
    original_arguments.clear();
    for (int index = 1; index < argc; ++index) original_arguments.append(QString::fromUtf8(argv[index]));
    arguments_remembered = true;
}

ApplicationRestart::LaunchPlan ApplicationRestart::make_plan(
    QString executable, QStringList arguments, QProcessEnvironment environment, qint64 parent_pid)
{
    arguments.erase(std::remove_if(arguments.begin(), arguments.end(), one_time_action), arguments.end());
#ifdef _WIN32
    const QFileInfo current(executable);
    if (current.fileName().compare("aifilesorter-bin.exe", Qt::CaseInsensitive) == 0) {
        const auto launcher = current.dir().filePath("aifilesorter.exe");
        if (QFileInfo::exists(launcher)) {
            executable = launcher;
            arguments.removeAll("--allow-direct-launch");
        } else if (!arguments.contains("--allow-direct-launch")) {
            arguments.prepend("--allow-direct-launch");
        }
    }
#endif
    for (const auto* name : {"AI_FILE_SORTER_GGML_DIR", "AI_FILE_SORTER_GPU_BACKEND",
                            "AI_FILE_SORTER_CUDA_RUNTIME_DIR", "AI_FILE_SORTER_VULKAN_RUNTIME_DLL",
                            "GGML_DISABLE_CUDA", "GGML_METAL_PATH_RESOURCES", "LLAMA_ARG_DEVICE"}) environment.remove(QString::fromLatin1(name));
    environment.insert(QString::fromLatin1(kParentPidEnvironment), QString::number(parent_pid));
    return {std::move(executable), std::move(arguments), std::move(environment)};
}

bool ApplicationRestart::request(QWidget* parent, bool settings_saved, Starter starter, std::function<void()> quit)
{
    if (!settings_saved) {
        DialogUtils::show_error_dialog(parent, restart_text("The selected model settings could not be saved. The app will stay open.").toStdString());
        return false;
    }
    const auto arguments = arguments_remembered ? original_arguments : QCoreApplication::arguments().mid(1);
    const auto plan = make_plan(QCoreApplication::applicationFilePath(), arguments,
                               QProcessEnvironment::systemEnvironment(), QCoreApplication::applicationPid());
    QString error;
    const bool started = starter ? starter(plan, error) : start_detached(plan, error);
    if (!started) {
        if (auto logger = Logger::get_logger("core_logger")) logger->warn("Application restart failed: {}", error.toStdString());
        DialogUtils::show_error_dialog(parent, restart_text("AI File Sorter could not restart. Close and reopen it manually.").toStdString());
        return false;
    }
    if (auto logger = Logger::get_logger("core_logger")) logger->info("Restarting AI File Sorter after local backend setup.");
    if (quit) quit();
    else QCoreApplication::quit();
    return true;
}
