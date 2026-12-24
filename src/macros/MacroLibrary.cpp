#include "macros/MacroLibrary.h"

#include "application/Background.h"
#include "core/Logger.h"
#include "macros/MacroFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr int kWriteDelay = 400; // ms; a value that is dragged changes all the time

std::vector<MacroEntry> readFolder(const QString& folder)
{
    std::vector<MacroEntry> entries;
    const QFileInfoList files = QDir(folder).entryInfoList({u"*.loommacro"_s}, QDir::Files);
    for (const QFileInfo& file : files) {
        MacroEntry entry;
        entry.id = file.completeBaseName();
        Result<Macro> macro = macro_file::read(file.absoluteFilePath());
        if (macro) {
            entry.macro = std::move(macro).value();
        } else {
            entry.macro.name = file.fileName();
            entry.problem = QString::fromStdString(macro.error().message);
            log::warning("macros", file.fileName().toStdString() + ": " + macro.error().message);
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

} // namespace

MacroLibrary::MacroLibrary(QString folder, QObject* parent) : QObject(parent), m_folder(std::move(folder))
{
    m_pool.setMaxThreadCount(1);
    m_writeDelay.setSingleShot(true);
    m_writeDelay.setInterval(kWriteDelay);
    connect(&m_writeDelay, &QTimer::timeout, this, &MacroLibrary::writePending);
}

MacroLibrary::~MacroLibrary() { flush(); }

void MacroLibrary::load()
{
    const auto read = [folder = m_folder] { return readFolder(folder); };
    runInBackground(&m_pool, this, read, [this](std::vector<MacroEntry> entries) {
        for (MacroEntry& entry : entries) {
            // What was changed meanwhile is newer than the file.
            if (!find(entry.id) && !m_removed.contains(entry.id))
                m_entries.push_back(std::move(entry));
        }
        m_loaded = true;
        sort();
        Q_EMIT changed();
    });
}

const MacroEntry* MacroLibrary::find(const QString& id) const
{
    const auto it = std::find_if(m_entries.begin(), m_entries.end(), [&](const MacroEntry& e) { return e.id == id; });
    return it == m_entries.end() ? nullptr : &*it;
}

QString MacroLibrary::pathOf(const QString& id) const { return QDir(m_folder).filePath(id + u".loommacro"_s); }

QString MacroLibrary::uniqueName(const QString& name, const QString& exceptId) const
{
    QString base = macro_file::cleanName(name);
    if (base.isEmpty())
        base = tr("Macro");
    const auto isTaken = [&](const QString& candidate) {
        return std::any_of(m_entries.begin(), m_entries.end(), [&](const MacroEntry& e) {
            return e.id != exceptId && e.macro.name.compare(candidate, Qt::CaseInsensitive) == 0;
        });
    };
    QString candidate = base;
    for (int n = 2; isTaken(candidate); ++n) {
        const QString suffix = u" (%1)"_s.arg(n);
        candidate = base.left(macro_file::kMaxNameLength - suffix.size()).trimmed() + suffix;
    }
    return candidate;
}

void MacroLibrary::sort()
{
    std::stable_sort(m_entries.begin(), m_entries.end(), [](const MacroEntry& a, const MacroEntry& b) {
        return a.macro.name.localeAwareCompare(b.macro.name) < 0;
    });
}

QString MacroLibrary::add(Macro macro)
{
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    macro.name = uniqueName(macro.name, id);
    macro.description = macro.description.left(macro_file::kMaxDescriptionLength);
    m_entries.push_back({id, std::move(macro), {}});
    sort();
    m_unwritten.insert(id);
    writePending();
    Q_EMIT changed();
    return id;
}

void MacroLibrary::update(const QString& id, Macro macro)
{
    const auto it = std::find_if(m_entries.begin(), m_entries.end(), [&](const MacroEntry& e) { return e.id == id; });
    if (it == m_entries.end() || !it->problem.isEmpty())
        return;
    macro.name = uniqueName(macro.name, id);
    macro.description = macro.description.left(macro_file::kMaxDescriptionLength);
    if (macro == it->macro)
        return;
    it->macro = std::move(macro);
    sort();
    m_unwritten.insert(id);
    m_writeDelay.start();
    Q_EMIT changed();
}

void MacroLibrary::remove(const QString& id)
{
    if (std::erase_if(m_entries, [&](const MacroEntry& e) { return e.id == id; }) == 0)
        return;
    m_unwritten.remove(id);
    m_removed.insert(id);
    const auto removeFile = [path = pathOf(id)] {
        QFile file(path);
        return !file.exists() || file.remove() ? QString() : file.errorString();
    };
    runInBackground(&m_pool, this, removeFile, [this](const QString& problem) {
        if (!problem.isEmpty())
            Q_EMIT failed(tr("The macro could not be deleted."), problem);
    });
    Q_EMIT changed();
}

void MacroLibrary::writePending()
{
    m_writeDelay.stop();
    const QSet<QString> ids = std::exchange(m_unwritten, {});
    for (const QString& id : ids) {
        const MacroEntry* entry = find(id);
        if (!entry)
            continue;
        const auto write = [folder = m_folder, path = pathOf(id), macro = entry->macro] {
            Status written = Error{ErrorCode::WriteFailed, tr("The folder “%1” cannot be created.")
                                                               .arg(QDir::toNativeSeparators(folder))
                                                               .toStdString()};
            if (QDir().mkpath(folder))
                written = macro_file::write(macro, path);
            // Logged here: the continuation does not run if the program ends first.
            if (!written)
                log::error("macros", path.toStdString() + ": " + written.error().message);
            return written ? QString() : QString::fromStdString(written.error().message);
        };
        runInBackground(&m_pool, this, write, [this, name = entry->macro.name](const QString& problem) {
            if (!problem.isEmpty())
                Q_EMIT failed(tr("The macro “%1” could not be saved.").arg(name), problem);
        });
    }
}

void MacroLibrary::flush()
{
    writePending();
    m_pool.waitForDone();
}

} // namespace loom
