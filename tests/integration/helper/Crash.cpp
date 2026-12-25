// A program that crashes in the way its second argument says, after it has asked for a
// report in the file of the first one.

#include "application/CrashLog.h"

#include <QCoreApplication>
#include <QStringList>

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <thread>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {

int recurse(int depth);
void fail() { throw std::runtime_error("the reason"); }

// Volatile, or the compiler sees what will happen and does something else.
int* volatile g_nowhere = nullptr;
int (*volatile g_recurse)(int) = recurse;
void (*volatile g_fail)() = fail;
void (*volatile g_nobody)() = nullptr;

int recurse(int depth)
{
    volatile char room[4096];
    room[static_cast<unsigned>(depth) % sizeof room] = static_cast<char>(depth);
    return g_recurse(depth + 1) + room[static_cast<unsigned>(depth) % sizeof room];
}

} // namespace

int main(int argc, char* argv[])
{
    const QCoreApplication application(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.size() != 3)
        return 2;
#ifdef Q_OS_WIN
    // No windows that wait for somebody.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    loom::installCrashLog(arguments[1]);
    const QString& way = arguments[2];
    if (way == QStringLiteral("access"))
        *g_nowhere = 1;
    else if (way == QStringLiteral("thread"))
        std::thread([] { *g_nowhere = 1; }).join();
    else if (way == QStringLiteral("stack"))
        return recurse(0);
    else if (way == QStringLiteral("exception"))
        []() noexcept { g_fail(); }();
    else if (way == QStringLiteral("uncaught"))
        g_fail();
    else if (way == QStringLiteral("inThread"))
        std::thread([]() noexcept { g_fail(); }).join();
    else if (way == QStringLiteral("nothing"))
        g_nobody();
    else if (way == QStringLiteral("abort"))
        std::abort();
    std::puts("still here");
    return 0;
}
