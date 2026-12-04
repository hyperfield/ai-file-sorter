#include "ApplicationRestart.hpp"
#include "TestHelpers.hpp"
#include <QApplication>
#include <QFile>
#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <catch2/catch_test_macros.hpp>
#include <vector>

TEST_CASE("Restart planning preserves user context and refreshes backend detection", "[application-restart]")
{
    TempDir temp;
    const auto executable = QString::fromStdString(Utils::path_to_utf8(temp.path() / "aifilesorter-bin.exe"));
    QProcessEnvironment environment;
    const QStringList bindings = {"AI_FILE_SORTER_GGML_DIR", "AI_FILE_SORTER_GPU_BACKEND", "GGML_DISABLE_CUDA",
        "LLAMA_ARG_DEVICE", "AI_FILE_SORTER_CUDA_RUNTIME_DIR", "AI_FILE_SORTER_VULKAN_RUNTIME_DLL", "GGML_METAL_PATH_RESOURCES"};
    for (const auto& key : bindings) environment.insert(key, "stale-backend");
    environment.insert("AI_FILE_SORTER_CONFIG_DIR", "nondefault-profile");
    environment.insert("AI_FILE_SORTER_BACKEND_PACK_BASE_URL", "http://localhost:8000/download/backends");
    const auto plan = ApplicationRestart::make_plan(executable,
        {"--test", "--development", "--show-llm-selection", "--clear-cache", "--cuda=off", "-style", "Fusion"}, environment, 42);
    CHECK(plan.arguments.contains("--test"));
    CHECK(plan.arguments.contains("--development"));
    CHECK(plan.arguments.contains("--cuda=off"));
    CHECK(plan.arguments.contains("Fusion"));
    CHECK_FALSE(plan.arguments.contains("--show-llm-selection"));
    CHECK_FALSE(plan.arguments.contains("--clear-cache"));
    for (const auto& key : bindings) CHECK_FALSE(plan.environment.contains(key));
    CHECK(plan.environment.value("AI_FILE_SORTER_CONFIG_DIR") == "nondefault-profile");
    CHECK(plan.environment.value("AI_FILE_SORTER_BACKEND_PACK_BASE_URL") == "http://localhost:8000/download/backends");
    CHECK(plan.environment.value("AI_FILE_SORTER_RESTART_PARENT_PID") == "42");
#ifdef _WIN32
    CHECK(plan.arguments.contains("--allow-direct-launch"));
    QFile launcher(QString::fromStdString(Utils::path_to_utf8(temp.path() / "aifilesorter.exe")));
    REQUIRE(launcher.open(QIODevice::WriteOnly));
    launcher.close();
    const auto wrapped = ApplicationRestart::make_plan(executable, {"--test", "--allow-direct-launch"}, environment, 42);
    CHECK(wrapped.program == launcher.fileName());
    CHECK_FALSE(wrapped.arguments.contains("--allow-direct-launch"));
#else
    CHECK(plan.program == executable);
#endif
}

TEST_CASE("Restart requests quit only after a replacement process starts", "[application-restart][gui]")
{
    QtAppContext qt;
    std::vector<std::string> events;
    CHECK(ApplicationRestart::request(nullptr, true,
        [&](const ApplicationRestart::LaunchPlan& plan, QString&) {
            CHECK_FALSE(plan.program.isEmpty());
            CHECK(plan.environment.value("AI_FILE_SORTER_RESTART_PARENT_PID") == QString::number(QCoreApplication::applicationPid()));
            events.push_back("launch");
            return true;
        }, [&] { events.push_back("quit"); }));
    CHECK(events == std::vector<std::string>{"launch", "quit"});
}

TEST_CASE("Restart failures keep the application open and report an error", "[application-restart][gui]")
{
    QtAppContext qt;
    bool settings_saved = true;
    SECTION("save failure") { settings_saved = false; }
    SECTION("launch failure") { settings_saved = true; }
    bool launched = false;
    bool quit = false;
    bool error_shown = false;
    QTimer dismissal;
    dismissal.setSingleShot(true);
    QObject::connect(&dismissal, &QTimer::timeout, &dismissal, [&] {
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* message = qobject_cast<QMessageBox*>(widget)) {
                error_shown = true;
                message->accept();
            }
        }
    });
    dismissal.start(0);
    CHECK_FALSE(ApplicationRestart::request(nullptr, settings_saved,
        [&](const ApplicationRestart::LaunchPlan&, QString& error) {
            launched = true;
            error = "Fixture launch failure";
            return false;
        }, [&] { quit = true; }));
    CHECK(error_shown);
    CHECK(launched == settings_saved);
    CHECK_FALSE(quit);
}

TEST_CASE("Restart handoff waits for the old process to exit", "[application-restart]")
{
    QtAppContext qt;
    QProcess process;
#ifdef _WIN32
    process.start(QStandardPaths::findExecutable("powershell.exe"), {"-NoProfile", "-NonInteractive", "-Command", "Start-Sleep -Milliseconds 500"});
#else
    process.start("/bin/sh", {"-c", "sleep 0.5"});
#endif
    constexpr int kProcessStartTimeoutMilliseconds = 5000;
    REQUIRE(process.waitForStarted(kProcessStartTimeoutMilliseconds));
    CHECK_FALSE(ApplicationRestart::wait_for_parent(QCoreApplication::applicationPid(), std::chrono::milliseconds(0)));
    CHECK_FALSE(ApplicationRestart::wait_for_parent(process.processId(), std::chrono::milliseconds(1)));
    CHECK(ApplicationRestart::wait_for_parent(process.processId(), std::chrono::milliseconds(kProcessStartTimeoutMilliseconds)));
    CHECK(process.waitForFinished(kProcessStartTimeoutMilliseconds));
}
