#pragma once

#include "core/Result.h"
#include "pattern_fill/Weave.h"
#include "textile/TextileData.h"
#include "textile/Yarns.h"

#include <QList>
#include <QString>

namespace loom {

// Weaves, machine profiles, harness plans and yarns shared by all designs: one JSON
// file each in the folders "weaves", "machines", "harnesses" and "yarns" of
// libraryDirectory(). Call these functions
// off the UI thread, one after another. Files that are not valid are skipped.

struct LibraryWeave {
    QString file; ///< name within the folder; empty for a new entry
    QString name;
    Weave weave = Weave::plain();
};
struct LibraryMachine {
    QString file;
    MachineProfile profile;
};

struct LibraryHarness {
    QString file;
    HarnessPlan plan;
};

struct LibraryYarn {
    QString file;
    YarnSample yarn;
};

/// Sorted by name.
[[nodiscard]] QList<LibraryWeave> loadWeaves();
[[nodiscard]] QList<LibraryMachine> loadMachines();
[[nodiscard]] QList<LibraryHarness> loadHarnesses();
[[nodiscard]] QList<LibraryYarn> loadYarns();
/// Replaces the entry's file, or makes one if it has none.
[[nodiscard]] Status saveWeave(LibraryWeave weave);
[[nodiscard]] Status saveMachine(LibraryMachine machine);
[[nodiscard]] Status saveHarness(LibraryHarness harness);
[[nodiscard]] Status saveYarn(const LibraryYarn& yarn);
[[nodiscard]] Status deleteYarn(const QString& file);
[[nodiscard]] Status deleteWeave(const QString& file);
[[nodiscard]] Status deleteMachine(const QString& file);
[[nodiscard]] Status deleteHarness(const QString& file);

} // namespace loom
