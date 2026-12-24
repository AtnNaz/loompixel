#include "document/UndoStack.h"

namespace loom {

void UndoStack::push(std::unique_ptr<Command> applied)
{
    while (m_entries.size() > m_position) {
        m_cost -= m_entries.back().cost;
        m_entries.pop_back();
    }
    const std::size_t cost = applied->memoryCost();
    m_entries.push_back({std::move(applied), ++m_lastState, cost});
    m_cost += cost;
    m_position = m_entries.size();

    while (m_cost > m_memoryLimit && m_entries.size() > 1) {
        m_baseState = m_entries.front().stateAfter;
        m_cost -= m_entries.front().cost;
        m_entries.pop_front();
        --m_position;
    }
}

std::string UndoStack::undoName() const { return canUndo() ? m_entries[m_position - 1].command->name() : std::string(); }
std::string UndoStack::redoName() const { return canRedo() ? m_entries[m_position].command->name() : std::string(); }

DocumentChange UndoStack::undo(DocumentState& state)
{
    if (!canUndo())
        return {};
    --m_position;
    return m_entries[m_position].command->undo(state);
}

DocumentChange UndoStack::redo(DocumentState& state)
{
    if (!canRedo())
        return {};
    ++m_position;
    return m_entries[m_position - 1].command->redo(state);
}

UndoStack::StateId UndoStack::currentState() const
{
    return m_position == 0 ? m_baseState : m_entries[m_position - 1].stateAfter;
}

} // namespace loom
