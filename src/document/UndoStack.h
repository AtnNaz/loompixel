#pragma once

#include "document/DocumentChange.h"
#include "document/DocumentState.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>

namespace loom {

/// A reversible change that has already been applied to the document.
class Command {
public:
    explicit Command(std::string name) : m_name(std::move(name)) {}
    virtual ~Command() = default;
    Command(const Command&) = delete;
    Command& operator=(const Command&) = delete;

    [[nodiscard]] const std::string& name() const { return m_name; }

    virtual DocumentChange undo(DocumentState& state) = 0;
    virtual DocumentChange redo(DocumentState& state) = 0;
    /// Upper bound of the memory kept alive by this command.
    [[nodiscard]] virtual std::size_t memoryCost() const = 0;

private:
    std::string m_name;
};

/// Linear history bounded by memory. The newest command is always kept, even
/// if it exceeds the limit on its own.
class UndoStack {
public:
    using StateId = std::uint64_t;
    static constexpr std::size_t kDefaultMemoryLimit = std::size_t{512} * 1024 * 1024;

    explicit UndoStack(std::size_t memoryLimit = kDefaultMemoryLimit) : m_memoryLimit(memoryLimit) {}

    void push(std::unique_ptr<Command> applied);

    [[nodiscard]] bool canUndo() const { return m_position > 0; }
    [[nodiscard]] bool canRedo() const { return m_position < m_entries.size(); }
    [[nodiscard]] std::string undoName() const;
    [[nodiscard]] std::string redoName() const;

    DocumentChange undo(DocumentState& state);
    DocumentChange redo(DocumentState& state);

    /// Identifies the current document content. Undoing back to a state gives
    /// the same id again; a new edit always gives a new one.
    [[nodiscard]] StateId currentState() const;

    [[nodiscard]] std::size_t count() const { return m_entries.size(); }
    /// How many of them are applied now.
    [[nodiscard]] std::size_t position() const { return m_position; }
    [[nodiscard]] const std::string& name(std::size_t index) const { return m_entries[index].command->name(); }
    /// The state after so many commands; 0 is the oldest that can be reached.
    [[nodiscard]] StateId stateAt(std::size_t position) const { return position == 0 ? m_baseState : m_entries[position - 1].stateAfter; }
    [[nodiscard]] std::size_t memoryCost() const { return m_cost; }

private:
    struct Entry {
        std::unique_ptr<Command> command;
        StateId stateAfter = 0;
        std::size_t cost = 0;
    };

    std::deque<Entry> m_entries;
    std::size_t m_position = 0; ///< number of applied entries
    StateId m_baseState = 0;    ///< state below the oldest entry
    StateId m_lastState = 0;
    std::size_t m_cost = 0;
    std::size_t m_memoryLimit;
};

} // namespace loom
