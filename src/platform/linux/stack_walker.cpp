/// UzEngine Stack Walker — Linux Implementation
///
/// `backtrace` captures the frames and `dladdr` names them. A function the dynamic symbol table
/// does not hold is named by its module and offset, which `addr2line -e <module> <offset>` turns
/// into a source line.

#include "stack_walker.h"

#include <cxxabi.h>
#include <dlfcn.h>
#include <execinfo.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace uz {

int CaptureRawStackTrace(void* frames[], int maxFrames, int skipFrames) {
    if (frames == nullptr || maxFrames <= 0) {
        return 0;
    }
    static constexpr int kMaxCapture = 128;
    void* raw[kMaxCapture];
    const int captured = backtrace(raw, kMaxCapture);
    const int first = std::max(skipFrames + 1, 0);  // this function is frame 0
    const int kept = std::clamp(captured - first, 0, maxFrames);
    std::copy_n(raw + std::min(first, captured), kept, frames);
    return kept;
}

int WalkStack(StackFrame* frames, int maxFrames, int skipFrames) {
    if (frames == nullptr || maxFrames <= 0) {
        return 0;
    }
    static constexpr int kMaxCapture = 64;
    void* raw[kMaxCapture];
    const int captured = CaptureRawStackTrace(raw, std::min(maxFrames, kMaxCapture), skipFrames + 1);
    for (int i = 0; i < captured; ++i) {
        StackFrame& frame = frames[i];
        frame.address = raw[i];
        frame.fileName[0] = '\0';
        frame.lineNumber = 0;
        Dl_info info{};
        if (dladdr(raw[i], &info) == 0 || info.dli_fname == nullptr) {
            std::snprintf(frame.functionName, sizeof(frame.functionName), "???");
            continue;
        }
        if (info.dli_sname == nullptr) {
            const char* slash = std::strrchr(info.dli_fname, '/');
            std::snprintf(frame.functionName, sizeof(frame.functionName), "%s+0x%llx",
                          slash != nullptr ? slash + 1 : info.dli_fname,
                          static_cast<unsigned long long>(static_cast<char*>(raw[i]) -
                                                          static_cast<char*>(info.dli_fbase)));
            continue;
        }
        int status = -1;
        char* demangled = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
        std::snprintf(frame.functionName, sizeof(frame.functionName), "%s",
                      status == 0 && demangled != nullptr ? demangled : info.dli_sname);
        std::free(demangled);
    }
    return captured;
}

std::string FormatStackTrace(const StackFrame* frames, int count) {
    if (frames == nullptr || count <= 0) {
        return {};
    }
    std::string result;
    result.reserve(static_cast<size_t>(count) * 120);
    char line[512];
    for (int i = 0; i < count; ++i) {
        std::snprintf(line, sizeof(line), "[%2d] %s [0x%016llX]\n", i, frames[i].functionName,
                      reinterpret_cast<unsigned long long>(frames[i].address));
        result += line;
    }
    return result;
}

} // namespace uz
