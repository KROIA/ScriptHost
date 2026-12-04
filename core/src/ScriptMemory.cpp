// processMemoryBytes(), apart from the rest: <windows.h> stays out of the
// other files.
#include "ScriptRunner.h"

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2     // GetProcessMemoryInfo from kernel32, no psapi.lib
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(Q_OS_LINUX)
#include <QFile>
#include <unistd.h>
#endif

namespace ScriptHost
{

qint64 processMemoryBytes()
{
#if defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS_EX counters;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                              sizeof(counters)))
        return -1;
    return qint64(counters.PrivateUsage);
#elif defined(Q_OS_LINUX)
    QFile statm(QStringLiteral("/proc/self/statm"));
    if (!statm.open(QIODevice::ReadOnly))
        return -1;
    const QList<QByteArray> fields = statm.readAll().split(' ');
    if (fields.size() < 2)
        return -1;
    return fields.at(1).toLongLong() * sysconf(_SC_PAGESIZE);
#else
    // ponytail: no reading on macOS and others, so maxMemoryMb does nothing
    // there; task_info(MACH_TASK_BASIC_INFO) when it is needed.
    return -1;
#endif
}

} // namespace ScriptHost
