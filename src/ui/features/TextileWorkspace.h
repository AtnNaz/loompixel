#pragma once

#include "application/DocumentSession.h"
#include "core/Geometry.h"
#include "textile/JacquardJob.h"
#include "textile/TextileData.h"
#include "textile/TextileLibrary.h"
#include "ui/features/ColorTask.h"

#include <QIcon>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

class QComboBox;

namespace loom::ui {

class FeatureHost;

/// What the weaving panels share: the data of the current design, the weaves and
/// machine profiles of the library, and the lift plan calculated last.
class TextileWorkspace final : public QObject {
    Q_OBJECT

public:
    using Edit = std::function<void(TextileData&)>;
    using JobPtr = std::shared_ptr<const JacquardJob>;

    TextileWorkspace(FeatureHost& host, QObject* parent);

    [[nodiscard]] FeatureHost& host() const { return m_host; }
    [[nodiscard]] DocumentSession* session() const { return m_session; }

    /// A design is open and its weaving data can be read.
    [[nodiscard]] bool isUsable() const { return m_session && m_problem.isEmpty(); }
    /// Why the data of the open design cannot be used; empty if it can.
    [[nodiscard]] QString problem() const { return m_problem; }
    [[nodiscard]] const TextileData& data() const { return m_data; }
    /// One undo step. Returns false, and puts the panels back, if the result is
    /// not valid or the design cannot be changed now.
    bool change(const std::string& undoName, const Edit& edit);
    /// Removes the data of the design, for when it cannot be read.
    void reset();

    [[nodiscard]] const QList<LibraryWeave>& libraryWeaves() const { return m_weaves; }
    [[nodiscard]] const QList<LibraryMachine>& libraryMachines() const { return m_machines; }
    [[nodiscard]] const QList<LibraryHarness>& libraryHarnesses() const { return m_harnesses; }
    void saveHarness(const LibraryHarness& harness);
    void deleteHarness(const QString& file);
    void saveWeave(const LibraryWeave& weave);
    void deleteWeave(const QString& file);
    void saveMachine(const LibraryMachine& machine);
    void deleteMachine(const QString& file);

    /// Calculates the plan in the background. jobChanged() follows. An open stroke
    /// is not part of it; end it first where the user asks for the plan.
    void prepare();
    [[nodiscard]] JobPtr job() const { return m_job; }
    [[nodiscard]] bool isPreparing() const { return m_task.isRunning(); }
    /// Whether job() belongs to the design as it is now.
    [[nodiscard]] bool isJobCurrent() const;
    /// Whether prepare() would tell anything new: the design has changed since
    /// the last attempt, successful or not.
    [[nodiscard]] bool canRefresh() const;

    /// Shows a place of the plan in the middle of the canvas.
    void showOnCanvas(const Rect& threads);

Q_SIGNALS:
    void dataChanged();
    void libraryChanged();
    /// A plan is ready, was dropped, or the design may have changed since.
    void jobChanged();

private:
    void load();
    void loadLibrary();
    template <typename Work, typename Done>
    void inBackground(Work work, Done done);
    void runLibraryTask(std::function<Status()> work, const QString& failure);

    FeatureHost& m_host;
    QPointer<DocumentSession> m_session;
    TextileData m_data;
    QString m_problem;
    QList<LibraryWeave> m_weaves;
    QList<LibraryMachine> m_machines;
    QList<LibraryHarness> m_harnesses;
    JobPtr m_job;
    std::optional<UndoStack::StateId> m_attempt; ///< state of the design at the last prepare()
    ColorTask m_task;
    QThreadPool m_files; ///< one thread: keeps saving, deleting and loading in order
};

/// The repeat of a weave as on point paper, for lists.
[[nodiscard]] QIcon weaveIcon(const Weave& weave, int side = 32);

/// Fills a box with the presets, the weaves of the design and those of the
/// library. chosenWeave() tells which one was picked.
void fillWeaveBox(QComboBox& box, const TextileWorkspace& workspace);
/// The same for base weaves: without compound weaves, and with the weaves of `data`.
void fillWeaveBox(QComboBox& box, const TextileWorkspace& workspace, const TextileData& data);
void selectWeave(QComboBox& box, const std::string& id);
/// The id of the chosen weave. One from the library is added to the data first,
/// since a design must not depend on somebody's library.
[[nodiscard]] std::string chosenWeave(const QComboBox& box, const TextileWorkspace& workspace, TextileData& data);

/// A name as the data may hold it: one line, not too long.
[[nodiscard]] QString boundedName(const QString& text);
/// With a palette, colours are shown with their names.
[[nodiscard]] QString findingText(const Finding& finding, const Palette* palette = nullptr);
[[nodiscard]] QString newWeaveId();
/// The id of a preset or a weave of `data` with this draft. If there is none, one
/// is added under the name.
[[nodiscard]] std::string weaveIdFor(const Weave& draft, TextileData& data, const QString& name);

} // namespace loom::ui
