#pragma once

// What several sources do on Linux in place of one Windows call each (decision 442). Empty on Windows.

#ifndef _WIN32

#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>

namespace uzp::core::posix {

/// The running executable (`GetModuleFileNameW(nullptr)`); empty when it cannot be read.
[[nodiscard]] inline std::filesystem::path ExecutablePath() {
    std::error_code error;
    return std::filesystem::read_symlink("/proc/self/exe", error);
}

/// The library that holds `address` (`GetModuleFileNameW` of its module); empty when none does.
[[nodiscard]] inline std::filesystem::path ModulePath(const void* address) {
    Dl_info info{};
    return ::dladdr(address, &info) != 0 && info.dli_fname != nullptr ? info.dli_fname : "";
}

/// `<$XDG_CACHE_HOME, or ~/.cache>/UzPainter`: what `%LOCALAPPDATA%\UzPainter` holds on Windows. Empty without either.
[[nodiscard]] inline std::filesystem::path UserFolder() {
    if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache && *cache == '/') return std::filesystem::path(cache) / "UzPainter";
    if (const char* home = std::getenv("HOME"); home && *home == '/') return std::filesystem::path(home) / ".cache" / "UzPainter";
    return {};
}

/// What `%TEMP%` is on Windows, a temporary folder of the user's own: `<temporary folder>/uzpainter-<uid>`, which nobody
/// else may enter. Throws when it cannot be that.
[[nodiscard]] inline std::filesystem::path TemporaryFolder() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / ("uzpainter-" + std::to_string(::getuid()));
    struct stat status{};
    if ((::mkdir(folder.c_str(), 0700) != 0 && errno != EEXIST) || ::lstat(folder.c_str(), &status) != 0) {
        throw std::filesystem::filesystem_error("the temporary folder cannot be used", folder, std::error_code(errno, std::generic_category()));
    }
    if (!S_ISDIR(status.st_mode) || status.st_uid != ::getuid() || (status.st_mode & 077) != 0) {
        throw std::filesystem::filesystem_error("not a folder of the current user alone", folder, std::make_error_code(std::errc::permission_denied));
    }
    return folder;
}

/// A descriptor as the `HANDLE` a class keeps on Windows: the descriptor plus one, so a null handle holds nothing.
[[nodiscard]] inline void* HandleOf(int file) { return reinterpret_cast<void*>(static_cast<std::intptr_t>(file) + 1); }
[[nodiscard]] inline int FileOf(void* handle) { return static_cast<int>(reinterpret_cast<std::intptr_t>(handle) - 1); }

/// The memory new work can take without swapping, in bytes (`GlobalMemoryStatusEx`); 0 when the kernel does not say.
[[nodiscard]] inline std::uint64_t AvailableMemory() {
    std::ifstream file("/proc/meminfo");
    std::string name;
    for (std::uint64_t kibibytes = 0; file >> name >> kibibytes; file.ignore(64, '\n')) {
        if (name == "MemAvailable:") return kibibytes * 1024;
    }
    return 0;
}

/// A descriptor that becomes readable when process `id` ends (`OpenProcess(SYNCHRONIZE)`), or -1.
[[nodiscard]] inline int OpenProcess(pid_t id) { return static_cast<int>(::syscall(SYS_pidfd_open, id, 0)); }

/// Returns when the process of `OpenProcess` has ended.
inline void WaitForProcess(int process) {
    pollfd ended{process, POLLIN, 0};
    while (::poll(&ended, 1, -1) < 0 && errno == EINTR) {}
}

/// `MoveFileExW` with `MOVEFILE_WRITE_THROUGH`: renames `from` to `to`, over an existing `to` only when `replace`, and
/// returns when the new name is on the disk. 0, or the errno of the failure.
[[nodiscard]] inline int MoveFile(const std::filesystem::path& from, const std::filesystem::path& to, bool replace) {
    if (replace) {
        if (::rename(from.c_str(), to.c_str()) != 0) return errno;
    } else if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) != 0) {
        if (errno != EINVAL && errno != ENOSYS) return errno;
        // This file system has no such rename; a hard link refuses an existing name too.
        if (::link(from.c_str(), to.c_str()) != 0) return errno;
        ::unlink(from.c_str());
    }
    const std::filesystem::path folder = to.has_parent_path() ? to.parent_path() : ".";
    if (const int file = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); file >= 0) {
        ::fsync(file);
        ::close(file);
    }
    return 0;
}

/// The files that end with the process, as `FILE_FLAG_DELETE_ON_CLOSE` makes them on Windows: an exit, `Exit` and a
/// signal that ends the process remove them. After SIGKILL or a power cut they stay, as after a power cut on Windows.
class EndingFiles {
public:
    static void Add(const std::filesystem::path& path) {
        static std::once_flag once;
        std::call_once(once, Watch);
        std::lock_guard lock(s_mutex);
        s_owner = ::getpid();
        for (std::atomic<char*>& slot : s_paths) {
            if (slot.load() != nullptr) continue;
            slot = ::strdup(path.c_str());
            return;
        }
    }
    static void Drop(const std::filesystem::path& path) {
        std::lock_guard lock(s_mutex);
        for (std::atomic<char*>& slot : s_paths) {
            char* held = slot.load();
            if (held == nullptr || path != held || !slot.compare_exchange_strong(held, nullptr)) continue;
            std::free(held);
            return;
        }
    }
    /// Safe in a signal handler.
    static void Remove() {
        if (::getpid() != s_owner) return;  // a fork of the owner
        for (std::atomic<char*>& slot : s_paths) {
            if (const char* path = slot.exchange(nullptr)) ::unlink(path);
        }
    }

private:
    static void Watch() {
        std::atexit(Remove);
        struct sigaction action{};
        action.sa_sigaction = OnSignal;
        action.sa_flags = static_cast<int>(SA_SIGINFO | SA_ONSTACK | SA_NODEFER);
        for (const int signal : {SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) {
            struct sigaction& previous = s_previous[static_cast<std::size_t>(signal)];
            ::sigaction(signal, nullptr, &previous);
            const bool fault = signal != SIGHUP && signal != SIGINT && signal != SIGQUIT && signal != SIGTERM;
            // A request to end that is handled (Python's KeyboardInterrupt) or ignored (nohup) ends nothing.
            if (fault || previous.sa_handler == SIG_DFL) ::sigaction(signal, &action, nullptr);
        }
    }
    static void OnSignal(int signal, siginfo_t* info, void* context) {
        Remove();
        const struct sigaction& previous = s_previous[static_cast<std::size_t>(signal)];
        if ((previous.sa_flags & SA_SIGINFO) != 0) {
            previous.sa_sigaction(signal, info, context);
        } else if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN) {
            previous.sa_handler(signal);
        } else {
            std::signal(signal, SIG_DFL);
            ::raise(signal);
        }
    }

    static inline std::mutex s_mutex;
    static inline std::atomic<pid_t> s_owner{0};
    static inline std::array<std::atomic<char*>, 64> s_paths{};
    static inline std::array<struct sigaction, 32> s_previous{};
};

/// The end `TerminateProcess(GetCurrentProcess(), code)` gives: at once, with nothing flushed or run.
[[noreturn]] inline void Exit(unsigned code) {
    EndingFiles::Remove();
    ::_exit(static_cast<int>(code));
}

}  // namespace uzp::core::posix

#endif
