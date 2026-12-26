// Start and stop of the embedded CPython 3.13 interpreter (interpreter.h).

#include "python/interpreter.h"

#include <pybind11/embed.h>

#include <exception>
#ifndef _WIN32
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "platform/linux/posix.h"
#endif

namespace uzp::python {

#ifndef _WIN32
namespace {

void Check(const PyStatus& status) {
    if (PyStatus_Exception(status)) throw std::runtime_error(status.err_msg ? status.err_msg : "the interpreter cannot be configured");
}

/// CPython reads a `._pth` on Windows only, so its folders become the module search path here.
void ReadSearchPath(PyConfig& config) {
    const std::filesystem::path program = core::posix::ExecutablePath();
    const std::filesystem::path bin = program.parent_path();
    std::ifstream file(bin / "python313._pth");
    if (!file) throw std::runtime_error("python313._pth is not beside the program");
    // Without it `sys.executable` is the first python3 of PATH, and `site` enters its virtual environment.
    Check(PyConfig_SetBytesString(&config, &config.executable, program.c_str()));
    Check(PyConfig_SetBytesString(&config, &config.home, bin.c_str()));
    config.module_search_paths_set = 1;
    for (std::string line; std::getline(file, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#' || line.starts_with("import ")) continue;
        for (char& c : line) c = c == '\\' ? '/' : c;
        wchar_t* wide = Py_DecodeLocale((bin / line).lexically_normal().c_str(), nullptr);
        if (!wide) throw std::runtime_error("a folder of python313._pth cannot be read");
        const PyStatus added = PyWideStringList_Append(&config.module_search_paths, wide);
        PyMem_RawFree(wide);
        Check(added);
    }
}

}  // namespace
#endif

std::string Start() {
    if (Py_IsInitialized()) return "the interpreter is already running";
#ifndef _WIN32
    // An isolated interpreter reads no locale and takes ASCII for file names, which are UTF-8 (UTF-16 on Windows).
    PyPreConfig before;
    PyPreConfig_InitIsolatedConfig(&before);
    before.utf8_mode = 1;
    if (const PyStatus status = Py_PreInitialize(&before); PyStatus_Exception(status)) return status.err_msg;
#endif
    PyConfig config;
    // Isolated: no environment variables, no user site-packages, no current directory on the
    // path, no signal handlers. python313._pth beside the DLL then sets the module search path.
    PyConfig_InitIsolatedConfig(&config);
    // The install folder is read-only (13-engine-integration.md §5): nothing is written into it.
    // `zig build painter` compiles its bytecode (checked-hash `.pyc`, decision 253).
    config.write_bytecode = 0;
    try {
#ifndef _WIN32
        ReadSearchPath(config);
#endif
        // Clears `config` in every case; no program folder is added to sys.path.
        pybind11::initialize_interpreter(&config, 0, nullptr, false);
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

bool IsRunning() { return Py_IsInitialized() != 0; }

void Stop() {
    if (Py_IsInitialized()) pybind11::finalize_interpreter();
}

const std::vector<uint16_t>& Ramp16() {
    static const std::vector<uint16_t> ramp = [] {
        std::vector<uint16_t> values(65536);
        for (size_t i = 0; i < values.size(); ++i) values[i] = static_cast<uint16_t>(i);
        return values;
    }();
    return ramp;
}

}  // namespace uzp::python
