#pragma once

#include <QProcessEnvironment>
#include <QStringList>
#include <chrono>
#include <functional>

class QWidget;

/** @brief Restarts the GUI after persistence and waits for the previous process to exit. */
namespace ApplicationRestart {
/** @brief Detached process configuration with preserved user context and fresh backend detection. */
struct LaunchPlan {
    QString program;
    QStringList arguments;
    QProcessEnvironment environment;
};
using Starter = std::function<bool(const LaunchPlan&, QString&)>;

/** @brief Captures original UTF-8 arguments before Qt consumes its own options.
 * @param argc Original argument count.
 * @param argv UTF-8 process arguments, including the executable.
 */
void remember_arguments(int argc, char* const* argv);
/** @brief Builds a restart launch, preferring the Windows launcher when present.
 * @param executable Current application executable.
 * @param arguments Arguments without the executable.
 * @param environment Current process environment.
 * @param parent_pid Process that must exit before the replacement starts.
 */
LaunchPlan make_plan(QString executable, QStringList arguments,
                     QProcessEnvironment environment, qint64 parent_pid);
/** @brief Starts a replacement and quits only after settings and process launch succeed.
 * @param parent Parent for a friendly failure dialog.
 * @param settings_saved Whether the caller persisted the model selection.
 * @param starter Optional detached-process implementation for tests.
 * @param quit Optional application-exit implementation for tests.
 * @return True when replacement startup was accepted.
 */
bool request(QWidget* parent, bool settings_saved = true, Starter starter = {},
             std::function<void()> quit = {});
/** @brief Waits for a specific process to exit without constructing any windows.
 * @param pid Previous application process.
 * @param timeout Maximum wait time.
 * @return True once the process has exited.
 */
bool wait_for_parent(qint64 pid, std::chrono::milliseconds timeout);
/** @brief Consumes the internal restart handoff before single-instance acquisition.
 * @return False when the previous application did not exit within the allowed time.
 */
bool wait_for_previous_instance();
}
