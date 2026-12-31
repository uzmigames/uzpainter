#pragma once
// The process calls the native tests make, on Linux, under the names <windows.h> gives them there.
#ifndef _WIN32

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using HANDLE = pid_t;
using DWORD = std::uint32_t;

inline DWORD GetCurrentProcessId() { return static_cast<DWORD>(::getpid()); }
inline DWORD GetProcessId(HANDLE process) { return static_cast<DWORD>(process); }

inline void Sleep(DWORD milliseconds) {
    timespec left{static_cast<time_t>(milliseconds / 1000), static_cast<long>(milliseconds % 1000) * 1000000};
    while (::nanosleep(&left, &left) != 0 && errno == EINTR) {}
}

/// Starts this executable with `args`; the caller waits on the handle.
inline HANDLE StartChild(const std::vector<std::string>& args) {
    std::string exe = std::filesystem::read_symlink("/proc/self/exe").string();
    std::vector<char*> argv{exe.data()};
    for (const std::string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    pid_t process = 0;
    if (::posix_spawn(&process, exe.c_str(), nullptr, nullptr, argv.data(), environ) != 0) {
        throw std::runtime_error("cannot start the child process");
    }
    return process;
}

/// The exit code of `process`; 128 + the signal that ended it.
inline DWORD Wait(HANDLE process) {
    int status = 0;
    while (::waitpid(process, &status, 0) < 0) {
        if (errno != EINTR) throw std::runtime_error("cannot wait for the child process");
    }
    return static_cast<DWORD>(WIFSIGNALED(status) ? 128 + WTERMSIG(status) : WEXITSTATUS(status));
}

#endif
