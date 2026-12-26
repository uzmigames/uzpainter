#include "store/lock.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <fstream>

#include "platform/linux/posix.h"
#endif

#include <sstream>
#include <string>
#include <utility>

#include "store/container.h"

namespace uzp::store {

namespace {

std::string Utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

#ifdef _WIN32
std::uint64_t Ticks(const FILETIME& time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

std::optional<std::uint64_t> StartTime(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return std::nullopt;
    return Ticks(created);
}

/// Opens the sidecar for writing, sharing reads only, and records `owner` in it; nothing while
/// another handle holds it. The handle is kept for the lock's lifetime: no other process can then
/// open it for writing or delete it. It is opened delete-on-close, so the sidecar goes with the
/// handle however the owner ends (a release, a crash, a kill, a console Ctrl+Break); a sidecar
/// nobody holds (left by a machine that stopped) is stale whatever it contains and is overwritten.
HANDLE CreateLockFile(const std::filesystem::path& lock, const LockOwner& owner) {
    const HANDLE file = CreateFileW(lock.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_SHARING_VIOLATION) return nullptr;
        throw StoreError(StoreError::Code::io, "cannot create the lock " + Utf8(lock) + " (error " +
                                                   std::to_string(error) + ")");
    }
    const std::string text = "pid=" + std::to_string(owner.pid) + "\nstarted=" + std::to_string(owner.started) + "\n";
    DWORD written = 0;
    const bool ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
                    written == text.size() && FlushFileBuffers(file);
    if (!ok) {
        CloseHandle(file);  // deletes the sidecar
        throw StoreError(StoreError::Code::io, "cannot write the lock " + Utf8(lock));
    }
    return file;
}
#else
/// When the process started, in clock ticks since boot (field 22 of `/proc/<pid>/stat`); nothing once it ended.
std::optional<std::uint64_t> StartTime(std::uint32_t pid) {
    std::ifstream file("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    if (!std::getline(file, line)) return std::nullopt;
    std::istringstream fields(line.substr(line.rfind(')') + 1));  // the program's name may hold spaces and parentheses
    std::string field;
    for (int i = 3; i <= 22; ++i) {
        if (!(fields >> field) || (i == 3 && (field == "Z" || field == "X"))) return std::nullopt;
    }
    return std::stoull(field);
}

/// Opens the sidecar, holds it with `flock` and records `owner` in it; nothing while another process holds it. The
/// kernel lets go of it however the owner ends, and the sidecar goes too, except after SIGKILL. A sidecar nobody holds is
/// stale and is overwritten.
void* CreateLockFile(const std::filesystem::path& lock, const LockOwner& owner) {
    const auto fail = [&](const char* what, int file) {
        const int error = errno;
        if (file >= 0) ::close(file);
        throw StoreError(StoreError::Code::io, std::string(what) + Utf8(lock) + " (error " + std::to_string(error) + ")");
    };
    for (;;) {
        const int file = ::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0666);
        if (file < 0) fail("cannot create the lock ", file);
        if (::flock(file, LOCK_EX | LOCK_NB) != 0) {
            if (errno != EWOULDBLOCK) fail("cannot create the lock ", file);
            ::close(file);
            return nullptr;
        }
        // Its last owner may have deleted this name between the two calls: then the name is another file's, or free.
        struct stat held{}, named{};
        if (::fstat(file, &held) != 0) fail("cannot create the lock ", file);
        if (::stat(lock.c_str(), &named) != 0 || held.st_ino != named.st_ino || held.st_dev != named.st_dev) {
            ::close(file);
            continue;
        }
        const std::string text = "pid=" + std::to_string(owner.pid) + "\nstarted=" + std::to_string(owner.started) + "\n";
        if (::ftruncate(file, 0) != 0 || ::write(file, text.data(), text.size()) != static_cast<ssize_t>(text.size()) ||
            ::fsync(file) != 0) {
            const int error = errno;
            ::unlink(lock.c_str());
            errno = error;
            fail("cannot write the lock ", file);
        }
        core::posix::EndingFiles::Add(lock);
        return core::posix::HandleOf(file);
    }
}
#endif

}  // namespace

std::filesystem::path LockPath(const std::filesystem::path& project) {
    std::filesystem::path lock = project;
    lock += ".lock";
    return lock;
}

LockOwner CurrentOwner() {
#ifdef _WIN32
    return LockOwner{static_cast<std::uint32_t>(GetCurrentProcessId()), StartTime(GetCurrentProcess()).value_or(0)};
#else
    const auto pid = static_cast<std::uint32_t>(::getpid());
    return LockOwner{pid, StartTime(pid).value_or(0)};
#endif
}

std::optional<LockOwner> ReadLockOwner(const std::filesystem::path& lock) {
#ifdef _WIN32
    // A held sidecar is open delete-on-close: only a reader that shares deletion may open it.
    const HANDLE file = CreateFileW(lock.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    std::string bytes(256, '\0');  // two short lines
    DWORD read = 0;
    const bool ok = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
    CloseHandle(file);
    if (!ok) return std::nullopt;
    bytes.resize(read);
#else
    std::ifstream file(lock, std::ios::binary);
    if (!file) return std::nullopt;
    std::string bytes(256, '\0');  // two short lines
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(file.gcount()));
#endif
    std::istringstream text(bytes);
    std::optional<std::uint64_t> pid, started;
    std::string line;
    while (std::getline(text, line)) {
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) return std::nullopt;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos || value.size() > 20) {
            return std::nullopt;
        }
        try {
            const std::uint64_t number = std::stoull(value);
            if (key == "pid") pid = number;
            if (key == "started") started = number;
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    if (!pid || !started || *pid == 0 || *pid > 0xffffffffu) return std::nullopt;
    return LockOwner{static_cast<std::uint32_t>(*pid), *started};
}

bool OwnerAlive(const LockOwner& owner) {
#ifdef _WIN32
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, owner.pid);
    if (process == nullptr) {
        // A process this user may not inspect exists; one that is gone cannot be opened at all.
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    const bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    const std::optional<std::uint64_t> started = StartTime(process);
    CloseHandle(process);
    return running && started == owner.started;
#else
    return StartTime(owner.pid) == owner.started;
#endif
}

ProjectLock ProjectLock::Acquire(const std::filesystem::path& project) {
    const std::filesystem::path lock = LockPath(project);
    if (void* const file = CreateLockFile(lock, CurrentOwner())) return ProjectLock(lock, file);
    // Held: the recorded pid is diagnostics only (the holder may not have written it yet).
    const std::optional<LockOwner> owner = ReadLockOwner(lock);
    throw StoreError(StoreError::Code::locked, Utf8(project) + " is open in " +
                                                   (owner ? "process " + std::to_string(owner->pid) : "another process") +
                                                   " (" + Utf8(lock) + ")");
}

ProjectLock::ProjectLock(ProjectLock&& other) noexcept
    : path_(std::exchange(other.path_, {})), handle_(std::exchange(other.handle_, nullptr)) {}

ProjectLock& ProjectLock::operator=(ProjectLock&& other) noexcept {
    if (this != &other) {
        Release();
        path_ = std::exchange(other.path_, {});
        handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
}

ProjectLock::~ProjectLock() { Release(); }

void ProjectLock::Release() noexcept {
    if (path_.empty()) return;
#ifdef _WIN32
    CloseHandle(handle_);  // deletes the sidecar (delete-on-close)
#else
    core::posix::EndingFiles::Drop(path_);
    ::unlink(path_.c_str());  // while it is still held: nobody can take a name that is about to go
    ::close(core::posix::FileOf(handle_));
#endif
    handle_ = nullptr;
    path_.clear();
}

}  // namespace uzp::store
