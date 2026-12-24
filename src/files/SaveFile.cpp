#include "files/SaveFile.h"

#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <QThread>

#include <string>
#endif

namespace loom {
namespace {

#ifdef Q_OS_WIN
/// Replacing a file needs the right to delete it. Asking for that right fails
/// for as long as someone has the file open without sharing it.
void waitUntilReplaceable(const QString& path)
{
    constexpr int kAttempts = 100;
    constexpr unsigned long kPauseMs = 20;
    const QString target = QFileInfo(path).canonicalFilePath(); // follows links, as QSaveFile does
    if (target.isEmpty())
        return; // a new file
    const std::wstring native = QDir::toNativeSeparators(target).toStdWString();
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        const HANDLE file = CreateFileW(native.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            return;
        }
        if (GetLastError() != ERROR_SHARING_VIOLATION)
            return; // waiting does not help; commit() reports the reason
        QThread::msleep(kPauseMs);
    }
}
#else
void waitUntilReplaceable(const QString&) {}
#endif

} // namespace

bool SaveFile::commit()
{
    waitUntilReplaceable(fileName());
    return QSaveFile::commit();
}

} // namespace loom
