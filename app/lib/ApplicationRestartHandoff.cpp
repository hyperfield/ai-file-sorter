#include "ApplicationRestart.hpp"
#include <QElapsedTimer>
#include <QThread>
#include <algorithm>
#include <iostream>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <unistd.h>
#ifdef __linux__
#include <poll.h>
#include <sys/syscall.h>
#endif
#endif

namespace {
constexpr const char* kParentPidEnvironment = "AI_FILE_SORTER_RESTART_PARENT_PID";
constexpr auto kParentExitTimeout = std::chrono::minutes(5);
constexpr unsigned long kExitPollMilliseconds = 50;
#ifndef _WIN32
bool wait_for_unix_parent(pid_t pid, std::chrono::milliseconds timeout)
{
#if defined(__linux__) && defined(SYS_pidfd_open)
    const int descriptor = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
    if (descriptor >= 0) {
        pollfd event{descriptor, POLLIN, 0};
        QElapsedTimer timer;
        timer.start();
        int result = 0;
        do {
            const auto remaining = std::max<qint64>(0, timeout.count() - timer.elapsed());
            result = poll(&event, 1, static_cast<int>(remaining));
        } while (result < 0 && errno == EINTR && timer.elapsed() < timeout.count());
        close(descriptor);
        return result > 0 && (event.revents & POLLIN);
    }
#endif
    QElapsedTimer timer;
    timer.start();
    while (kill(pid, 0) == 0 || errno == EPERM) {
        if (timer.elapsed() >= timeout.count()) return false;
        QThread::msleep(kExitPollMilliseconds);
    }
    return errno == ESRCH;
}
#endif
}

bool ApplicationRestart::wait_for_parent(qint64 pid, std::chrono::milliseconds timeout)
{
    if (pid <= 0 || timeout.count() < 0 || timeout.count() > std::numeric_limits<int>::max()) return false;
#ifdef _WIN32
    if (pid == GetCurrentProcessId()) return false;
    if (pid > std::numeric_limits<DWORD>::max()) return false;
    const auto process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;
    const auto result = WaitForSingleObject(process, static_cast<DWORD>(timeout.count()));
    CloseHandle(process);
    return result == WAIT_OBJECT_0;
#else
    if (pid == getpid() || pid > std::numeric_limits<pid_t>::max()) return false;
    return wait_for_unix_parent(static_cast<pid_t>(pid), timeout);
#endif
}

bool ApplicationRestart::wait_for_previous_instance()
{
    const auto value = qgetenv(kParentPidEnvironment);
    qunsetenv(kParentPidEnvironment);
    if (value.isEmpty()) return true;
    bool valid = false;
    const auto pid = value.toLongLong(&valid);
    if (valid && wait_for_parent(pid, kParentExitTimeout)) return true;
    std::cerr << "AI File Sorter could not restart because the previous process did not exit.\n";
    return false;
}
