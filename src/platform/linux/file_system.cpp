/// UzEngine File System — Linux Implementation
///
/// The interface of `platform/windows/file_system.h`. Paths are UTF-8, which Linux takes as they
/// are; a pattern matches without case, as `FindFirstFileW` does.

#include "file_system.h"
#include "log.h"

#include <fnmatch.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <system_error>

UZ_DEFINE_LOG_CATEGORY(FileSystem, Info);

namespace uz {

namespace fs = std::filesystem;

static FileResult ErrorToResult(const std::error_code& error) {
    if (!error) return FileResult::Success;
    if (error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory) {
        return FileResult::NotFound;
    }
    if (error == std::errc::permission_denied || error == std::errc::operation_not_permitted ||
        error == std::errc::read_only_file_system || error == std::errc::text_file_busy) {
        return FileResult::AccessDenied;
    }
    if (error == std::errc::file_exists) return FileResult::AlreadyExists;
    return FileResult::IoError;
}

const char* FileResultToString(FileResult result) {
    switch (result) {
    case FileResult::Success:       return "Success";
    case FileResult::NotFound:      return "NotFound";
    case FileResult::AccessDenied:  return "AccessDenied";
    case FileResult::AlreadyExists: return "AlreadyExists";
    case FileResult::IoError:       return "IoError";
    }
    return "Unknown";
}

static AsyncReadResult ReadWholeFile(const std::string& path) {
    AsyncReadResult result;
    std::error_code error;
    const uintmax_t size = fs::file_size(path, error);
    if (error) {
        result.status = ErrorToResult(error);
        return result;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        result.status = FileResult::AccessDenied;
        return result;
    }
    result.data.resize(static_cast<size_t>(size));
    file.read(reinterpret_cast<char*>(result.data.data()), static_cast<std::streamsize>(size));
    if (file.bad()) {
        result.data.clear();
        return result;
    }
    result.data.resize(static_cast<size_t>(file.gcount()));
    result.status = FileResult::Success;
    return result;
}

std::vector<uint8_t> FileReadAll(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        UZ_LOG(FileSystem, Error, "FileReadAll: empty or invalid path");
        return {};
    }
    AsyncReadResult result = ReadWholeFile(path);
    if (result.status != FileResult::Success) {
        UZ_LOG(FileSystem, Warning, "FileReadAll: failed to read '{}': {}", path,
               FileResultToString(result.status));
    }
    return std::move(result.data);
}

std::string FileReadAllText(const char* path) {
    const auto bytes = FileReadAll(path);
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

/// `AsyncReadHandle::internal`: the read on its own thread, joined by the future.
using AsyncRead = std::future<AsyncReadResult>;

AsyncReadHandle FileReadAsync(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        UZ_LOG(FileSystem, Error, "FileReadAsync: empty or invalid path");
        return {};
    }
    if (!fs::is_regular_file(path)) {
        UZ_LOG(FileSystem, Error, "FileReadAsync: failed to open '{}'", path);
        return {};
    }
    return AsyncReadHandle{new AsyncRead(std::async(std::launch::async, ReadWholeFile, std::string(path)))};
}

AsyncReadResult FileReadAsyncComplete(AsyncReadHandle& handle) {
    if (!handle.IsValid()) {
        UZ_LOG(FileSystem, Error, "FileReadAsyncComplete: called with invalid handle");
        return {FileResult::IoError, {}};
    }
    auto* read = static_cast<AsyncRead*>(handle.internal);
    AsyncReadResult result = read->get();
    delete read;
    handle.internal = nullptr;
    return result;
}

void FileReadAsyncCancel(AsyncReadHandle& handle) {
    delete static_cast<AsyncRead*>(handle.internal);  // waits for the read; its bytes are dropped
    handle.internal = nullptr;
}

FileResult FileWriteAll(const char* path, const void* data, size_t size) {
    if (path == nullptr || path[0] == '\0') {
        UZ_LOG(FileSystem, Error, "FileWriteAll: empty or invalid path");
        return FileResult::IoError;
    }
    const fs::path file(path);
    if (file.has_parent_path()) {
        std::error_code error;
        fs::create_directories(file.parent_path(), error);
        if (error) {
            UZ_LOG(FileSystem, Error, "FileWriteAll: failed to create parent directories for '{}': {}", path,
                   error.message());
            return ErrorToResult(error);
        }
    }
    errno = 0;
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) {
        const std::error_code error(errno, std::generic_category());
        UZ_LOG(FileSystem, Error, "FileWriteAll: failed to create '{}': {}", path, error.message());
        return error ? ErrorToResult(error) : FileResult::IoError;
    }
    if (size > 0 && data != nullptr) {
        out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    out.close();
    if (!out) {
        UZ_LOG(FileSystem, Error, "FileWriteAll: failed to write '{}', size={}", path, size);
        return FileResult::IoError;
    }
    return FileResult::Success;
}

FileResult FileWriteAllText(const char* path, const char* text) {
    if (!text) {
        UZ_LOG(FileSystem, Error, "FileWriteAllText: null text pointer for '{}'", path);
        return FileResult::IoError;
    }
    return FileWriteAll(path, text, std::strlen(text));
}

bool FileExists(const char* path) {
    std::error_code ignored;
    return path != nullptr && path[0] != '\0' && fs::exists(path, ignored);
}

int64_t FileGetSize(const char* path) {
    if (path == nullptr || path[0] == '\0') return -1;
    std::error_code error;
    const uintmax_t size = fs::file_size(path, error);
    if (error) {
        UZ_LOG(FileSystem, Error, "FileGetSize: failed for '{}': {}", path, error.message());
        return -1;
    }
    return static_cast<int64_t>(size);
}

FileResult FileDelete(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        UZ_LOG(FileSystem, Error, "FileDelete: empty or invalid path");
        return FileResult::IoError;
    }
    std::error_code error;
    if (fs::is_directory(fs::symlink_status(path, error))) return FileResult::AccessDenied;  // as DeleteFileW
    if (fs::remove(path, error)) return FileResult::Success;
    const FileResult result = error ? ErrorToResult(error) : FileResult::NotFound;
    UZ_LOG(FileSystem, Error, "FileDelete: failed for '{}': {}", path, FileResultToString(result));
    return result;
}

FileResult DirectoryCreate(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        UZ_LOG(FileSystem, Error, "DirectoryCreate: empty or invalid path");
        return FileResult::IoError;
    }
    std::error_code error;
    fs::create_directories(path, error);
    if (error) UZ_LOG(FileSystem, Error, "DirectoryCreate: failed for '{}': {}", path, error.message());
    return ErrorToResult(error);
}

bool IsDirectory(const char* path) {
    std::error_code ignored;
    return path != nullptr && path[0] != '\0' && fs::is_directory(path, ignored);
}

static void EnumerateInto(const std::string& dir, const char* pattern, bool recursive,
                          std::vector<FileEntry>& results) {
    std::vector<std::string> folders;
    std::error_code error;
    for (fs::directory_iterator it(dir.empty() ? "." : dir, error), end; !error && it != end; it.increment(error)) {
        const std::string name = it->path().filename().string();
        std::string full = dir;
        if (!full.empty() && full.back() != '/') full += '/';
        full += name;
        std::error_code ignored;
        const bool isDirectory = it->is_directory(ignored);
        if (isDirectory && !it->is_symlink(ignored)) folders.push_back(full);
        if (fnmatch(pattern, name.c_str(), FNM_CASEFOLD) != 0) continue;
        FileEntry entry{};
        const size_t length = std::min(full.size(), sizeof(entry.path) - 1);
        std::memcpy(entry.path, full.c_str(), length);
        entry.isDirectory = isDirectory;
        const uintmax_t size = isDirectory ? 0 : it->file_size(ignored);
        entry.size = ignored ? 0 : static_cast<int64_t>(size);
        results.push_back(entry);
    }
    if (!recursive) return;
    for (const std::string& folder : folders) EnumerateInto(folder, pattern, true, results);
}

std::vector<FileEntry> DirectoryEnumerate(const char* dir, const char* pattern) {
    std::vector<FileEntry> results;
    EnumerateInto(dir, pattern, false, results);
    return results;
}

std::vector<FileEntry> DirectoryEnumerateRecursive(const char* dir, const char* pattern) {
    std::vector<FileEntry> results;
    EnumerateInto(dir, pattern, true, results);
    return results;
}

/// `<$variable, or $HOME/fallback>/uzengine/`, created (XDG Base Directory Specification).
static std::string XdgDir(const char* variable, const char* fallback) {
    const char* base = std::getenv(variable);
    std::string result;
    if (base != nullptr && base[0] == '/') {
        result = base;
    } else if (const char* home = std::getenv("HOME"); home != nullptr && home[0] == '/') {
        result = std::string(home) + "/" + fallback;
    } else {
        UZ_LOG(FileSystem, Error, "neither {} nor HOME names a folder", variable);
        return {};
    }
    result += "/uzengine/";
    std::error_code ignored;
    fs::create_directories(result, ignored);
    return result;
}

std::string GetUserDataDir() {
    return XdgDir("XDG_DATA_HOME", ".local/share");
}

std::string GetAppDataDir() {
    return XdgDir("XDG_CONFIG_HOME", ".config");
}

std::string GetTempDir() {
    std::error_code error;
    const fs::path base = fs::temp_directory_path(error);
    if (error) {
        UZ_LOG(FileSystem, Error, "GetTempDir: {}", error.message());
        return {};
    }
    const std::string result = (base / "uzengine").string() + "/";
    fs::create_directories(result, error);
    return result;
}

} // namespace uz
