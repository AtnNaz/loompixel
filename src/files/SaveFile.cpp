#include "files/SaveFile.h"

#include <QDir>
#include <QFileInfo>
#include <QThread>

#ifdef Q_OS_WIN
#include <qt_windows.h>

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

QString saveWholeFile(const QString& path, const QByteArray& data)
{
    constexpr int kAttempts = 5;
    QString problem;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        SaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
            return file.errorString(); // trying again does not make room or give rights
        if (file.commit())
            return {};
        problem = file.errorString();
        QThread::msleep(20);
    }
    return problem.isEmpty() ? QStringLiteral("The file could not be replaced.") : problem;
}

} // namespace loom
