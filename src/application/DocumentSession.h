#pragma once

#include "application/FileTasks.h"
#include "document/Document.h"

#include <QObject>
#include <QString>

#include <functional>

namespace loom {

/// One open document together with its file, bridging the Qt-free document
/// model to signals.
class DocumentSession final : public QObject, private DocumentObserver {
    Q_OBJECT

public:
    DocumentSession(DocumentState initial, QString untitledName, QObject* parent = nullptr,
                    std::size_t undoMemory = UndoStack::kDefaultMemoryLimit);
    ~DocumentSession() override;

    [[nodiscard]] Document& document() { return m_document; }
    [[nodiscard]] const Document& document() const { return m_document; }

    /// Empty until the document has been saved to, or opened from, a project.
    [[nodiscard]] QString filePath() const { return m_filePath; }
    void setFilePath(const QString& path);
    [[nodiscard]] QString displayName() const;

    [[nodiscard]] bool isSaving() const { return m_saving; }
    /// Saves a snapshot in the background; editing may continue meanwhile.
    /// Must not be called while isSaving(). On success the session adopts `path`.
    void save(FileTasks& tasks, const QString& path, std::function<void(Status)> done);

    /// True while an operation runs; the canvas takes no strokes then.
    [[nodiscard]] bool isBusy() const { return m_busy; }
    void setBusy(bool busy);

    /// Call before changing the document from a panel. A tool that is still at
    /// work, such as a free transform, then applies its result first; otherwise
    /// the change would make it worthless.
    void prepareForEdit() { Q_EMIT editAboutToStart(); }

Q_SIGNALS:
    void busyChanged(bool busy);
    void editAboutToStart();
    void changed(const loom::DocumentChange& change);
    /// The name, the path or the modified state changed.
    void titleChanged();

private:
    void documentChanged(const DocumentChange& change) override;

    Document m_document;
    QString m_untitledName;
    QString m_filePath;
    bool m_saving = false;
    bool m_busy = false;
};

} // namespace loom
