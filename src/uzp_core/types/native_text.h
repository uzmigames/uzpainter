#pragma once

// The environment in the characters of the system's paths: UTF-16 on Windows, UTF-8 on Linux (decision 442).

#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

namespace uzp::core {

using NativeChar = std::filesystem::path::value_type;
using NativeView = std::basic_string_view<NativeChar>;

#ifdef _WIN32
#define UZP_NATIVE(text) L##text

[[nodiscard]] inline const NativeChar* ReadEnvironment(const NativeChar* name) { return _wgetenv(name); }

/// Sets `name` here and in the processes this one starts; false when the system refuses it.
[[nodiscard]] inline bool SetEnvironment(const NativeChar* name, const std::string& ascii) {
    return _wputenv_s(name, std::wstring(ascii.begin(), ascii.end()).c_str()) == 0;
}
#else
#define UZP_NATIVE(text) text

[[nodiscard]] inline const NativeChar* ReadEnvironment(const NativeChar* name) { return std::getenv(name); }

/// Sets `name` here and in the processes this one starts; false when the system refuses it.
[[nodiscard]] inline bool SetEnvironment(const NativeChar* name, const std::string& value) {
    return ::setenv(name, value.c_str(), 1) == 0;
}
#endif

}  // namespace uzp::core
