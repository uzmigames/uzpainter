/// UzEngine Crash Handler — Linux Implementation
///
/// A fatal signal writes `<crash dir>/crashes/<time>/crash.txt` and `crash.json`, with the fields of
/// the Windows reports, and is then raised again: the process ends with the signal's status, and
/// the system keeps its own memory image (`coredumpctl`) where it is set up to.
///
/// The handler formats with `snprintf` into its own stack and writes with `write`. What it cannot do
/// without a lock (`dladdr`) is bounded: ten seconds after the fault SIGALRM ends the process.

#include "crash_handler.h"
#include "log.h"
#include "paths.h"
#include "stack_walker.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>

UZ_DEFINE_LOG_CATEGORY(CrashHandler, Trace);

namespace uz {

namespace {

constexpr int kSignals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL};
constexpr int kSignalCount = static_cast<int>(sizeof(kSignals) / sizeof(kSignals[0]));

std::atomic<uint64_t> g_frameNumber{0};
std::atomic<bool> g_gpuDeviceRemoved{false};
char g_sceneName[256] = {};
char g_lastRhiOp[256] = {};
char g_gpuAdapter[256] = {};
char g_crashBaseDir[PATH_MAX] = {};

struct sigaction g_previous[kSignalCount] = {};
bool g_installed = false;
long g_utcOffsetSeconds = 0;  ///< Read at install: `localtime_r` takes a lock.
alignas(16) char g_signalStack[1 << 17];

/// `YYYY-MM-DD_HH-MM-SS`, in local time.
void FormatTimestamp(char* buf, size_t bufSize) {
    const auto now = std::chrono::sys_seconds(std::chrono::seconds(std::time(nullptr) + g_utcOffsetSeconds));
    const auto day = std::chrono::floor<std::chrono::days>(now);
    const std::chrono::year_month_day date(day);
    const std::chrono::hh_mm_ss time(now - day);
    std::snprintf(buf, bufSize, "%04d-%02u-%02u_%02d-%02d-%02d", static_cast<int>(date.year()),
                  static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                  static_cast<int>(time.hours().count()), static_cast<int>(time.minutes().count()),
                  static_cast<int>(time.seconds().count()));
}

const char* SignalName(int signal) {
    switch (signal) {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGBUS:  return "SIGBUS";
    case SIGFPE:  return "SIGFPE";
    case SIGILL:  return "SIGILL";
    default:      return "UNKNOWN_SIGNAL";
    }
}

const char* AccessName(const CrashContext& ctx) {
    return ctx.accessType == 0 ? "READ" : ctx.accessType == 1 ? "WRITE" : ctx.accessType == 8 ? "DEP" : "UNKNOWN";
}

unsigned long long Address(const void* address) { return reinterpret_cast<unsigned long long>(address); }

/// A report file; formats one piece at a time, as the Windows writer does.
class Report {
public:
    explicit Report(const char* path) : m_fd(::open(path, O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600)) {}
    ~Report() {
        if (m_fd >= 0) ::close(m_fd);
    }
    Report(const Report&) = delete;
    Report& operator=(const Report&) = delete;

    __attribute__((format(printf, 2, 3))) void Put(const char* format, ...) {
        char buf[4096];
        va_list args;
        va_start(args, format);
        const int length = std::vsnprintf(buf, sizeof(buf), format, args);
        va_end(args);
        if (m_fd < 0 || length <= 0) return;
        const char* at = buf;
        size_t left = std::min(static_cast<size_t>(length), sizeof(buf) - 1);
        while (left > 0) {
            const ssize_t written = ::write(m_fd, at, left);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) return;
            at += written;
            left -= static_cast<size_t>(written);
        }
    }

private:
    int m_fd;
};

void WriteTextReport(const char* path, const CrashContext& ctx) {
    Report file(path);
    file.Put("=== UzEngine Crash Report ===\n\n");
    file.Put("Exception:  %u (%s)\n"
             "Address:    0x%016llX\n"
             "Frame:      %llu\n"
             "Scene:      %s\n"
             "Last RHI:   %s\n"
             "GPU:        %s\n"
             "Device Removed: %s\n",
             ctx.exceptionCode, SignalName(static_cast<int>(ctx.exceptionCode)), Address(ctx.exceptionAddress),
             static_cast<unsigned long long>(ctx.frameNumber), ctx.sceneName[0] ? ctx.sceneName : "(none)",
             ctx.lastRhiOp[0] ? ctx.lastRhiOp : "(none)", ctx.gpuAdapter[0] ? ctx.gpuAdapter : "(unknown)",
             ctx.gpuDeviceRemoved ? "YES" : "no");
    if (ctx.faultModule[0]) {
        file.Put("Fault Module: %s (base=0x%016llX, offset=0x%llX)\n", ctx.faultModule, Address(ctx.faultModuleBase),
                 static_cast<unsigned long long>(ctx.faultModuleOffset));
    }
    if (ctx.hasAccessDetails) {
        file.Put("Access Violation: %s at address 0x%016llX\n", AccessName(ctx), Address(ctx.accessAddress));
    }
    file.Put("\nStack Trace (%d frames):\n", ctx.stackFrameCount);
    for (int i = 0; i < ctx.stackFrameCount; ++i) {
        Dl_info info{};
        if (dladdr(ctx.stackFrames[i], &info) == 0 || info.dli_fname == nullptr) {
            file.Put("  [%2d] ??? [0x%016llX]\n", i, Address(ctx.stackFrames[i]));
            continue;
        }
        const char* slash = std::strrchr(info.dli_fname, '/');
        file.Put("  [%2d] %s (%s+0x%llX) [0x%016llX]\n", i, info.dli_sname != nullptr ? info.dli_sname : "???",
                 slash != nullptr ? slash + 1 : info.dli_fname,
                 Address(ctx.stackFrames[i]) - Address(info.dli_fbase), Address(ctx.stackFrames[i]));
    }
}

void WriteJsonReport(const char* path, const CrashContext& ctx, const char* timestamp) {
    Report file(path);
    char accessAddress[32] = {};
    if (ctx.hasAccessDetails) {
        std::snprintf(accessAddress, sizeof(accessAddress), "0x%016llX", Address(ctx.accessAddress));
    }
    file.Put("{\n"
             "  \"engine\": \"UzEngine\",\n"
             "  \"timestamp\": \"%s\",\n"
             "  \"exception\": {\n"
             "    \"code\": \"%u\",\n"
             "    \"name\": \"%s\",\n"
             "    \"address\": \"0x%016llX\",\n"
             "    \"faultModule\": \"%s\",\n"
             "    \"faultModuleOffset\": \"0x%llX\",\n"
             "    \"accessType\": \"%s\",\n"
             "    \"accessAddress\": \"%s\"\n"
             "  },\n",
             timestamp, ctx.exceptionCode, SignalName(static_cast<int>(ctx.exceptionCode)),
             Address(ctx.exceptionAddress), ctx.faultModule, static_cast<unsigned long long>(ctx.faultModuleOffset),
             ctx.hasAccessDetails ? AccessName(ctx) : "", accessAddress);
    file.Put("  \"context\": {\n"
             "    \"frameNumber\": %llu,\n"
             "    \"sceneName\": \"%s\",\n"
             "    \"lastRhiOp\": \"%s\",\n"
             "    \"gpuAdapter\": \"%s\",\n"
             "    \"gpuDeviceRemoved\": %s\n"
             "  },\n"
             "  \"stackTrace\": [\n",
             static_cast<unsigned long long>(ctx.frameNumber), ctx.sceneName, ctx.lastRhiOp, ctx.gpuAdapter,
             ctx.gpuDeviceRemoved ? "true" : "false");
    for (int i = 0; i < ctx.stackFrameCount; ++i) {
        file.Put("    {\"index\": %d, \"address\": \"0x%016llX\"}%s\n", i, Address(ctx.stackFrames[i]),
                 i < ctx.stackFrameCount - 1 ? "," : "");
    }
    file.Put("  ]\n}\n");
}

void SafeCopyString(char* dst, size_t dstSize, const char* src) {
    std::snprintf(dst, dstSize, "%s", src != nullptr ? src : "");
}

void ReportFault(int signal, const siginfo_t* info, const ucontext_t* machine) {
    static CrashContext ctx;  // one report per process; the faulting thread's stack may be short
    ctx.exceptionCode = static_cast<uint32_t>(signal);
    ctx.exceptionAddress = reinterpret_cast<void*>(machine->uc_mcontext.gregs[REG_RIP]);
    ctx.frameNumber = g_frameNumber.load(std::memory_order_relaxed);
    ctx.gpuDeviceRemoved = g_gpuDeviceRemoved.load(std::memory_order_relaxed);
    std::memcpy(ctx.sceneName, g_sceneName, sizeof(ctx.sceneName));
    std::memcpy(ctx.lastRhiOp, g_lastRhiOp, sizeof(ctx.lastRhiOp));
    std::memcpy(ctx.gpuAdapter, g_gpuAdapter, sizeof(ctx.gpuAdapter));
    if ((signal == SIGSEGV || signal == SIGBUS) && info->si_code > 0) {
        // The page-fault error code: bit 1 is a write, bit 4 an instruction fetch.
        const auto error = static_cast<unsigned long long>(machine->uc_mcontext.gregs[REG_ERR]);
        ctx.hasAccessDetails = true;
        ctx.accessType = (error & 0x10u) != 0 ? 8u : (error & 0x2u) != 0 ? 1u : 0u;
        ctx.accessAddress = info->si_addr;
    }
    Dl_info module{};
    if (dladdr(ctx.exceptionAddress, &module) != 0 && module.dli_fname != nullptr) {
        const char* slash = std::strrchr(module.dli_fname, '/');
        SafeCopyString(ctx.faultModule, sizeof(ctx.faultModule), slash != nullptr ? slash + 1 : module.dli_fname);
        ctx.faultModuleBase = module.dli_fbase;
        ctx.faultModuleOffset = Address(ctx.exceptionAddress) - Address(module.dli_fbase);
    }
    ctx.stackFrameCount = CaptureRawStackTrace(ctx.stackFrames, CrashContext::kMaxStackFrames, 0);

    char timestamp[64];
    FormatTimestamp(timestamp, sizeof(timestamp));
    char path[PATH_MAX + 128];
    std::snprintf(path, sizeof(path), "%s/crashes", g_crashBaseDir);
    ::mkdir(path, 0700);
    std::snprintf(path, sizeof(path), "%s/crashes/%s", g_crashBaseDir, timestamp);
    ::mkdir(path, 0700);
    const size_t folder = std::strlen(path);
    std::snprintf(path + folder, sizeof(path) - folder, "/crash.txt");
    WriteTextReport(path, ctx);
    std::snprintf(path + folder, sizeof(path) - folder, "/crash.json");
    WriteJsonReport(path, ctx, timestamp);
}

void OnFatalSignal(int signal, siginfo_t* info, void* context) {
    static std::atomic<pthread_t> reporter{};
    if (pthread_t first{}; !reporter.compare_exchange_strong(first, pthread_self())) {
        // Another thread is reporting and ends the process; a fault of the report itself ends it here.
        while (!pthread_equal(first, pthread_self())) ::pause();
        std::signal(signal, SIG_DFL);
        ::raise(signal);
        ::_exit(128 + signal);
    }
    std::signal(SIGALRM, SIG_DFL);
    sigset_t alarmOnly;
    sigemptyset(&alarmOnly);
    sigaddset(&alarmOnly, SIGALRM);
    pthread_sigmask(SIG_UNBLOCK, &alarmOnly, nullptr);
    ::alarm(10);
    ReportFault(signal, info, static_cast<const ucontext_t*>(context));
    // The handler that was there before (the default one: the system's own report) takes the signal.
    UninstallCrashHandler();
    ::raise(signal);
}

} // anonymous namespace

void InstallCrashHandler() {
    if (g_installed) return;
    if (g_crashBaseDir[0] == '\0') SafeCopyString(g_crashBaseDir, sizeof(g_crashBaseDir), GetExeDir().c_str());
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    if (localtime_r(&now, &local) != nullptr) g_utcOffsetSeconds = local.tm_gmtoff;
    void* warm[1];
    CaptureRawStackTrace(warm, 1, 0);  // loads the unwinder now, not inside a fault

    // The stack overflow of the installing thread needs another stack to report from.
    stack_t stack{};
    stack.ss_sp = g_signalStack;
    stack.ss_size = sizeof(g_signalStack);
    ::sigaltstack(&stack, nullptr);

    struct sigaction action{};
    action.sa_sigaction = OnFatalSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;
    sigemptyset(&action.sa_mask);
    for (int i = 0; i < kSignalCount; ++i) ::sigaction(kSignals[i], &action, &g_previous[i]);
    g_installed = true;
    UZ_LOG(CrashHandler, Info, "Crash handler installed");
}

void UninstallCrashHandler() {
    if (!g_installed) return;
    for (int i = 0; i < kSignalCount; ++i) ::sigaction(kSignals[i], &g_previous[i], nullptr);
    g_installed = false;
}

void CrashHandler_SetFrameNumber(uint64_t frame) {
    g_frameNumber.store(frame, std::memory_order_relaxed);
}

void CrashHandler_SetSceneName(const char* name) {
    SafeCopyString(g_sceneName, sizeof(g_sceneName), name);
}

void CrashHandler_SetLastRhiOp(const char* op) {
    SafeCopyString(g_lastRhiOp, sizeof(g_lastRhiOp), op);
}

void CrashHandler_SetGpuAdapter(const char* adapter) {
    SafeCopyString(g_gpuAdapter, sizeof(g_gpuAdapter), adapter);
}

void CrashHandler_SetGpuDeviceRemoved(bool removed) {
    g_gpuDeviceRemoved.store(removed, std::memory_order_relaxed);
}

void CrashHandler_SetLibraryMode(bool enabled) {
    (void)enabled;  // a host's own handler is always called after the report
}

void CrashHandler_SetCrashDir(const char* dir) {
    if (dir != nullptr && std::strlen(dir) >= sizeof(g_crashBaseDir)) {
        g_crashBaseDir[0] = '\0';
        UZ_LOG(CrashHandler, Error, "Crash output directory refused (longer than PATH_MAX): {}", dir);
        return;
    }
    SafeCopyString(g_crashBaseDir, sizeof(g_crashBaseDir), dir);
}

} // namespace uz
