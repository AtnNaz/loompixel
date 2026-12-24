#include "macros/MacroRecorder.h"

#include <QCoreApplication>
#include <QMetaObject>

#include <algorithm>
#include <iterator>
#include <utility>

namespace loom {

MacroRecorder::MacroRecorder(const OperationRunner& runner, QObject* parent) : QObject(parent), m_runner(runner)
{
    connect(&runner, &OperationRunner::operationApplied, this, &MacroRecorder::onOperationApplied);
}

void MacroRecorder::start(DocumentSession& session)
{
    if (m_recording)
        return;
    m_entries.clear();
    m_position = 0;
    m_pending = false;
    m_session = &session;
    m_recording = true;
    const Document& document = session.document();
    m_startState = m_state = document.stateId();
    m_startLayer = m_layer = document.state().activeLayer;
    m_changes = connect(&session, &DocumentSession::changed, this, &MacroRecorder::onDocumentChanged);
    m_closing = connect(&session, &QObject::destroyed, this, [this] {
        stop();
        Q_EMIT sessionClosed();
    });
    Q_EMIT changed();
}

void MacroRecorder::stop()
{
    if (!m_recording)
        return;
    finishPending();
    disconnect(m_changes);
    disconnect(m_closing);
    m_session = nullptr;
    m_recording = false;
    Q_EMIT changed();
}

void MacroRecorder::onDocumentChanged(const DocumentChange&)
{
    const Document& document = m_session->document();
    const LayerId layerBefore = m_layer;
    m_layer = document.state().activeLayer;
    const UndoStack::StateId state = document.stateId();
    if (state == m_state)
        return; // a preview, a stroke that is still being drawn, or another layer was chosen
    m_state = state;
    finishPending();

    // Undo and redo lead to a state that is known already.
    if (state == m_startState) {
        m_position = 0;
        Q_EMIT changed();
        return;
    }
    const auto known = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) { return e.after == state; });
    if (known != m_entries.end()) {
        m_position = static_cast<std::size_t>(known - m_entries.begin()) + 1;
        Q_EMIT changed();
        return;
    }

    m_entries.resize(m_position);
    const LayerId expected = m_entries.empty() ? m_startLayer : m_entries.back().layerAfter;
    Entry entry;
    // A change that is not recorded leaves the difference for the next step.
    entry.otherLayer
        = layerBefore != expected || (!m_entries.empty() && m_entries.back().otherLayer && m_entries.back().steps.empty());
    entry.after = state;
    entry.layerAfter = m_layer;
    // Undoing what was done before the recording has no name: undoName() is that
    // of an even earlier change.
    entry.gap = document.canRedo() ? tr("Undoing changes made before the recording")
                                   : QCoreApplication::translate("Engine", document.undoName().c_str());
    m_entries.push_back(std::move(entry));
    m_position = m_entries.size();
    // operationApplied() follows at once, if it was an operation.
    m_pending = true;
    QMetaObject::invokeMethod(this, &MacroRecorder::finishPending, Qt::QueuedConnection);
}

void MacroRecorder::onOperationApplied(const std::string& id, const ParamSet& parameters)
{
    // Nothing is pending if another design was changed.
    if (!m_pending)
        return;
    MacroStep step{id, parameters, true};
    // With all defaults written out, later versions may change them.
    if (const Operation* operation = m_runner.registry().find(id)) {
        if (Result<ParamSet> complete = validate(operation->parameters, parameters); complete)
            step.parameters = std::move(complete).value();
    }
    resolvePending({std::move(step)});
}

void MacroRecorder::macroApplied(const Macro& macro)
{
    if (!m_pending)
        return;
    std::vector<MacroStep> steps;
    std::copy_if(macro.steps.begin(), macro.steps.end(), std::back_inserter(steps),
                 [](const MacroStep& step) { return step.enabled; });
    resolvePending(std::move(steps));
}

void MacroRecorder::resolvePending(std::vector<MacroStep> steps)
{
    m_pending = false;
    Entry& entry = m_entries.back();
    entry.steps = std::move(steps);
    entry.gap.clear();
    if (entry.otherLayer)
        Q_EMIT gapFound(tr("Choosing another layer"));
    Q_EMIT changed();
}

void MacroRecorder::finishPending()
{
    if (!std::exchange(m_pending, false))
        return;
    Q_EMIT gapFound(m_entries.back().gap);
    Q_EMIT changed();
}

MacroRecorder::Recording MacroRecorder::recording() const
{
    Recording result;
    for (std::size_t i = 0; i < m_position; ++i) {
        const Entry& entry = m_entries[i];
        // Only matters for steps: they work on the current layer.
        if (entry.otherLayer && !entry.steps.empty())
            result.gaps.push_back({result.steps.size(), tr("Choosing another layer")});
        if (entry.steps.empty())
            result.gaps.push_back({result.steps.size(), entry.gap});
        else
            result.steps.insert(result.steps.end(), entry.steps.begin(), entry.steps.end());
    }
    return result;
}

} // namespace loom
