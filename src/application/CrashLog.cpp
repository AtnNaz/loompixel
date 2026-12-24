#include "application/CrashLog.h"

#include <QFile>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define LOOM_HAS_BACKTRACE
#endif
#endif

// While a program crashes, its memory cannot be trusted and nothing may be allocated.
// So the path is stored beforehand, and lines are written one by one: if the report
// itself fails, what was found out until then is in the file.

namespace loom {
namespace {

std::atomic_flag g_reported = ATOMIC_FLAG_INIT;
constexpr int kMostCalls = 60;

#ifdef Q_OS_WIN

std::array<wchar_t, 1024> g_path{};

class Report {
public:
    Report()
        : m_file(CreateFileW(g_path.data(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr))
    {
    }
    ~Report()
    {
        if (m_file != INVALID_HANDLE_VALUE)
            CloseHandle(m_file);
    }
    Report(const Report&) = delete;
    Report& operator=(const Report&) = delete;

    void write(const char* text)
    {
        DWORD written = 0;
        if (m_file != INVALID_HANDLE_VALUE)
            WriteFile(m_file, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
    }
    /// "    LoomPixel.exe+0x1a2b"
    void writeAddress(DWORD64 address)
    {
        std::array<char, MAX_PATH> name{};
        std::array<char, MAX_PATH + 64> line{};
        HMODULE module = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(address), &module)
            && GetModuleFileNameA(module, name.data(), static_cast<DWORD>(name.size() - 1)) > 0) {
            const char* last = std::strrchr(name.data(), '\\');
            std::snprintf(line.data(), line.size(), "    %s+0x%llx\r\n", last ? last + 1 : name.data(),
                          static_cast<unsigned long long>(address - reinterpret_cast<DWORD64>(module)));
        } else {
            std::snprintf(line.data(), line.size(), "    0x%llx\r\n", static_cast<unsigned long long>(address));
        }
        write(line.data());
    }
    void writeCalls([[maybe_unused]] CONTEXT context)
    {
#ifdef _M_X64
        for (int i = 0; i < kMostCalls && context.Rip != 0; ++i) {
            writeAddress(context.Rip);
            DWORD64 base = 0;
            if (PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &base, nullptr)) {
                void* data = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, function, &context, &data, &frame, nullptr);
            } else { // a function that calls none has only its return address on the stack
                context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
                context.Rsp += sizeof(DWORD64);
            }
        }
#endif
    }

private:
    HANDLE m_file;
};

LONG WINAPI onException(EXCEPTION_POINTERS* info)
{
    if (g_reported.test_and_set())
        return EXCEPTION_CONTINUE_SEARCH;
    Report report;
    std::array<char, 200> line{};
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    constexpr DWORD kCppException = 0xE06D7363;
    std::snprintf(line.data(), line.size(), "%s%s 0x%08lx in thread %lu\r\n", kCrashMark,
                  record.ExceptionCode == kCppException ? "thrown exception" : "exception", static_cast<unsigned long>(record.ExceptionCode),
                  static_cast<unsigned long>(GetCurrentThreadId()));
    report.write(line.data());
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
        const ULONG_PTR kind = record.ExceptionInformation[0];
        std::snprintf(line.data(), line.size(), "  %s address 0x%llx\r\n", kind == 0 ? "reading" : kind == 1 ? "writing" : "running",
                      static_cast<unsigned long long>(record.ExceptionInformation[1]));
        report.write(line.data());
    }
    report.writeCalls(*info->ContextRecord);
    return EXCEPTION_CONTINUE_SEARCH;
}

void reportHere(const char* cause)
{
    Report report;
    report.write(kCrashMark);
    report.write(cause);
    report.write("\r\n");
    CONTEXT context{};
    RtlCaptureContext(&context);
    report.writeCalls(context);
}

void installForSystem(const QString& path)
{
    const std::wstring wide = path.toStdWString();
    if (wide.size() + 1 > g_path.size())
        return;
    std::copy(wide.begin(), wide.end(), g_path.begin());
    // Room for the report when the stack itself has run out.
    ULONG reserve = 64 * 1024;
    SetThreadStackGuarantee(&reserve);
    SetUnhandledExceptionFilter(onException);
}

#else

std::array<char, 4096> g_path{};

class Report {
public:
    Report() : m_file(::open(g_path.data(), O_WRONLY | O_APPEND | O_CREAT, 0644)) {}
    ~Report()
    {
        if (m_file >= 0)
            ::close(m_file);
    }
    Report(const Report&) = delete;
    Report& operator=(const Report&) = delete;

    void write(const char* text)
    {
        if (m_file >= 0)
            [[maybe_unused]] const auto written = ::write(m_file, text, std::strlen(text));
    }
    void writeCalls()
    {
#ifdef LOOM_HAS_BACKTRACE
        std::array<void*, kMostCalls> calls{};
        const int count = ::backtrace(calls.data(), kMostCalls);
        if (m_file >= 0)
            ::backtrace_symbols_fd(calls.data(), count, m_file);
#endif
    }

private:
    int m_file;
};

void reportHere(const char* cause)
{
    Report report;
    report.write(kCrashMark);
    report.write(cause);
    report.write("\n");
    report.writeCalls();
}

const char* nameOf(int signal)
{
    switch (signal) {
    case SIGSEGV: return "segmentation fault";
    case SIGBUS: return "bus error";
    case SIGILL: return "illegal instruction";
    case SIGFPE: return "arithmetic error";
    case SIGABRT: return "aborted";
    default: return "signal";
    }
}

void onSignal(int signal)
{
    if (!g_reported.test_and_set())
        reportHere(nameOf(signal));
    // SA_RESETHAND has put the handling of the system back. Going back repeats the fault
    // under it, so that the report of the system shows the true place.
}

void installForSystem(const QString& path)
{
    const QByteArray encoded = QFile::encodeName(path);
    if (static_cast<std::size_t>(encoded.size()) + 1 > g_path.size())
        return;
    std::copy(encoded.begin(), encoded.end(), g_path.begin());
#ifdef LOOM_HAS_BACKTRACE
    void* first = nullptr;
    (void)::backtrace(&first, 1); // loads what it needs while there is still memory
#endif
    // A stack of its own, for when the usual one has run out.
    static std::array<char, 64 * 1024> stack;
    stack_t spare{};
    spare.ss_sp = stack.data();
    spare.ss_size = stack.size();
    ::sigaltstack(&spare, nullptr);
    struct sigaction action{};
    action.sa_handler = onSignal;
    action.sa_flags = static_cast<int>(SA_ONSTACK | SA_RESETHAND);
    sigemptyset(&action.sa_mask);
    for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        ::sigaction(signal, &action, nullptr);
}

#endif

/// For an exception that nobody catches. Its text says more than the calls.
[[noreturn]] void onTerminate()
{
    if (!g_reported.test_and_set()) {
        std::array<char, 400> cause{};
        std::snprintf(cause.data(), cause.size(), "terminated");
        if (const std::exception_ptr error = std::current_exception()) {
            try {
                std::rethrow_exception(error);
            } catch (const std::exception& known) {
                std::snprintf(cause.data(), cause.size(), "exception not caught: %s", known.what());
            } catch (...) {
                std::snprintf(cause.data(), cause.size(), "exception of unknown type not caught");
            }
        }
        reportHere(cause.data());
    }
    std::abort();
}

} // namespace

void installCrashLog(const QString& path)
{
    if (path.isEmpty())
        return;
    installForSystem(path);
    std::set_terminate(onTerminate);
}

} // namespace loom
