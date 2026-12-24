#include "application/DocumentSession.h"

#include <QFileInfo>

namespace loom {

DocumentSession::DocumentSession(DocumentState initial, QString untitledName, QObject* parent, std::size_t undoMemory)
    : QObject(parent), m_document(std::move(initial), undoMemory), m_untitledName(std::move(untitledName))
{
    m_document.addObserver(this);
}

DocumentSession::~DocumentSession() { m_document.removeObserver(this); }

void DocumentSession::setFilePath(const QString& path)
{
    if (path == m_filePath)
        return;
    m_filePath = path;
    Q_EMIT titleChanged();
}

void DocumentSession::setBusy(bool busy)
{
    if (busy == m_busy)
        return;
    m_busy = busy;
    m_document.setLocked(busy);
    Q_EMIT busyChanged(busy);
}

QString DocumentSession::displayName() const
{
    return m_filePath.isEmpty() ? m_untitledName : QFileInfo(m_filePath).fileName();
}

void DocumentSession::save(FileTasks& tasks, const QString& path, std::function<void(Status)> done)
{
    Q_ASSERT(!m_saving);
    m_saving = true;
    const UndoStack::StateId state = m_document.stateId();
    tasks.save(m_document.snapshot(), path, this, [this, state, path, done = std::move(done)](Status status) {
        m_saving = false;
        if (status) {
            setFilePath(path);
            m_document.markSaved(state);
        }
        if (done)
            done(std::move(status));
    });
}

void DocumentSession::documentChanged(const DocumentChange& change)
{
    Q_EMIT changed(change);
    if (change.history)
        Q_EMIT titleChanged();
}

} // namespace loom
