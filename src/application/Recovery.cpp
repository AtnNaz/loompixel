#include "application/Recovery.h"

#include "core/Logger.h"
#include "fileio/ProjectFile.h"
#include "files/SaveFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr auto kLockName = "instance.lock";

std::unique_ptr<QLockFile> lockDirectory(const QString& directory)
{
    auto lock = std::make_unique<QLockFile>(QDir(directory).filePath(QLatin1StringView(kLockName)));
    lock->setStaleLockTime(0); // only a dead owner makes a lock stale, however old it is
    return lock->tryLock(0) ? std::move(lock) : nullptr;
}

bool writeCopy(const DocumentState& state, const QString& base, const QString& originalPath, const QString& name)
{
    if (const Status saved = project::save(state, base + u".loompixel"_s); !saved) {
        log::warning("recovery", "could not write a recovery copy: " + saved.error().message);
        return false;
    }
    // Written last: a copy without this file is incomplete and is ignored.
    SaveFile info(base + u".json"_s);
    if (!info.open(QIODevice::WriteOnly))
        return false;
    info.write(QJsonDocument(QJsonObject{{u"originalPath"_s, originalPath},
                                             {u"name"_s, name},
                                             {u"savedAt"_s, QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}})
                   .toJson(QJsonDocument::Compact));
    return info.commit();
}

} // namespace

Recovery::Recovery(const QString& root, QObject* parent) : QObject(parent), m_root(root)
{
    m_pool.setMaxThreadCount(1); // keeps the copies of one design in order
    m_directory = QDir(root).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (QDir().mkpath(m_directory))
        m_lock = lockDirectory(m_directory);
    if (!m_lock)
        log::warning("recovery", "recovery copies are not available in " + root.toStdString());
    connect(&m_timer, &QTimer::timeout, this, &Recovery::saveCopies);
}

Recovery::~Recovery()
{
    m_pool.waitForDone();
    if (m_lock) {
        m_lock->unlock();
        QDir(m_directory).removeRecursively();
    }
}

QString Recovery::defaultRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + u"/recovery"_s;
}

void Recovery::setInterval(int seconds)
{
    if (seconds > 0 && m_lock)
        m_timer.start(seconds * 1000);
    else
        m_timer.stop();
}

void Recovery::watch(DocumentSession* session)
{
    if (!m_lock || m_entries.contains(session))
        return;
    m_entries.insert(session, {QUuid::createUuid().toString(QUuid::WithoutBraces), session->document().stateId(), false, nullptr});
    connect(session, &DocumentSession::titleChanged, this, [this, session] {
        // Saved: the copy is not needed any more.
        Entry& entry = m_entries[session];
        if (entry.hasCopy && !session->document().isModified()) {
            removeCopy(entry.base);
            entry.hasCopy = false;
        }
    });
    connect(session, &QObject::destroyed, this, [this, session] {
        // Closed by the user, who saved the design or chose not to.
        if (const Entry entry = m_entries.take(session); entry.hasCopy)
            removeCopy(entry.base);
    });
}

void Recovery::saveCopies()
{
    if (!m_lock)
        return;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        const Document& document = it.key()->document();
        Entry& entry = it.value();
        // Not in the middle of a stroke; the next round gets it.
        const bool upToDate = entry.hasCopy && entry.copied == document.stateId() && *entry.outcome != Outcome::Failed;
        if (!document.isModified() || document.isEditing() || upToDate)
            continue;
        entry.copied = document.stateId();
        entry.hasCopy = true;
        entry.outcome = std::make_shared<std::atomic<Outcome>>(Outcome::Running);
        m_pool.start([outcome = entry.outcome, state = document.snapshot(), base = QDir(m_directory).filePath(entry.base),
                      path = it.key()->filePath(), name = it.key()->displayName()] {
            try {
                *outcome = writeCopy(state, base, path, name) ? Outcome::Written : Outcome::Failed;
            } catch (const std::exception& e) {
                *outcome = Outcome::Failed;
                log::warning("recovery", std::string("could not write a recovery copy: ") + e.what());
            }
        });
    }
}

bool Recovery::allCopiesWritten() const
{
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        const Document& document = it.key()->document();
        const Entry& entry = it.value();
        if (document.isModified()
            && (!entry.outcome || entry.copied != document.stateId() || *entry.outcome != Outcome::Written))
            return false;
    }
    return true;
}

void Recovery::removeCopy(const QString& base)
{
    // Through the pool, so that it cannot overtake a copy being written.
    m_pool.start([path = QDir(m_directory).filePath(base)] {
        QFile::remove(path + u".json"_s);
        QFile::remove(path + u".loompixel"_s);
    });
}

QList<RecoverableDocument> Recovery::findRecoverable()
{
    QList<RecoverableDocument> found;
    const QStringList directories = QDir(m_root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& name : directories) {
        const QString directory = QDir(m_root).filePath(name);
        if (directory == m_directory || m_foundDirectories.contains(directory))
            continue;
        std::unique_ptr<QLockFile> lock = lockDirectory(directory);
        if (!lock)
            continue; // its instance is alive
        QList<RecoverableDocument> documents;
        for (const QFileInfo& info : QDir(directory).entryInfoList({u"*.json"_s}, QDir::Files)) {
            QFile file(info.filePath());
            const QString copy = QDir(directory).filePath(info.completeBaseName() + u".loompixel"_s);
            if (!file.open(QIODevice::ReadOnly) || !QFile::exists(copy))
                continue;
            const QJsonObject data = QJsonDocument::fromJson(file.readAll()).object();
            documents.append({copy, data[u"originalPath"_s].toString(), data[u"name"_s].toString(),
                              QDateTime::fromString(data[u"savedAt"_s].toString(), Qt::ISODate)});
        }
        if (documents.isEmpty()) {
            lock->unlock();
            QDir(directory).removeRecursively();
            continue;
        }
        found += documents;
        m_foundDirectories << directory;
        m_foundLocks.push_back(std::move(lock));
    }
    std::sort(found.begin(), found.end(),
              [](const RecoverableDocument& a, const RecoverableDocument& b) { return a.savedAt > b.savedAt; });
    return found;
}

void Recovery::discardRecoverable()
{
    m_foundLocks.clear(); // releases the lock files so that Windows can delete them
    for (const QString& directory : std::as_const(m_foundDirectories))
        QDir(directory).removeRecursively();
    m_foundDirectories.clear();
}

} // namespace loom
