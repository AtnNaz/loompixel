#pragma once

#include "application/DocumentSession.h"
#include "application/OperationRunner.h"
#include "macros/Macro.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <cstddef>
#include <vector>

namespace loom {

/// Records the operations that are applied to one design as macro steps.
///
/// Follows the design's history: what is undone during the recording is not part
/// of the macro. Changes that no operation made, such as a pencil stroke, cannot
/// be repeated by a macro. The recorder remembers them, so that the user learns
/// what the macro will lack.
class MacroRecorder final : public QObject {
    Q_OBJECT

public:
    /// A change that could not be recorded.
    struct Gap {
        std::size_t afterStep = 0; ///< number of recorded steps before it
        QString what;
        friend bool operator==(const Gap&, const Gap&) = default;
    };
    struct Recording {
        std::vector<MacroStep> steps;
        std::vector<Gap> gaps;
    };

    explicit MacroRecorder(const OperationRunner& runner, QObject* parent = nullptr);

    /// Follows this design only, until stop() or until the design is closed.
    void start(DocumentSession& session);
    void stop();
    [[nodiscard]] bool isRecording() const { return m_recording; }
    /// Null when nothing is recorded or the design has been closed.
    [[nodiscard]] DocumentSession* session() const { return m_session; }
    /// The present or, after stop(), the last recording.
    [[nodiscard]] Recording recording() const;

    /// Call right after a macro has changed the design: its steps are recorded.
    void macroApplied(const Macro& macro);

Q_SIGNALS:
    void changed(); ///< started, stopped, or another content
    void gapFound(const QString& what);
    void sessionClosed(); ///< after stopping by itself

private:
    /// One change in the history of the design.
    struct Entry {
        std::vector<MacroStep> steps;
        QString gap;                ///< undo name of a change without steps
        bool otherLayer = false;    ///< the user chose another layer before it
        UndoStack::StateId after = 0;
        LayerId layerAfter = 0;
    };

    void onDocumentChanged(const DocumentChange& change);
    void onOperationApplied(const std::string& id, const ParamSet& parameters);
    void resolvePending(std::vector<MacroStep> steps);
    void finishPending();

    const OperationRunner& m_runner;
    QPointer<DocumentSession> m_session;
    QMetaObject::Connection m_changes;
    QMetaObject::Connection m_closing;
    std::vector<Entry> m_entries;
    std::size_t m_position = 0; ///< entries that are not undone
    bool m_recording = false;
    bool m_pending = false; ///< the last entry's origin is not known yet
    UndoStack::StateId m_startState = 0;
    LayerId m_startLayer = 0;
    UndoStack::StateId m_state = 0;
    LayerId m_layer = 0;
};

} // namespace loom
