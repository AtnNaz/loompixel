#pragma once

#include "core/Result.h"
#include "simulation/Material.h"

#include <QString>
#include <QStringList>

#include <vector>

namespace loom::ui {

/// The user's own materials for the simulation: one JSON file each in a folder
/// that all projects share. The files may come from anywhere, so everything in
/// them is checked.
class SimulationMaterials {
public:
    static constexpr int kVersion = 1;
    static constexpr int kMaxNameLength = 80;

    /// Uses the "materials" folder in libraryDirectory() if none is given.
    explicit SimulationMaterials(const QString& directory = {});

    /// Reads the folder again. Files that cannot be used are left alone and
    /// listed in problems().
    void reload();
    [[nodiscard]] const std::vector<simulation::Material>& materials() const { return m_materials; } ///< by name
    [[nodiscard]] const QStringList& problems() const { return m_problems; }
    /// Built-in or own; null if there is none.
    [[nodiscard]] const simulation::Material* find(const std::string& id) const;

    /// Saves under a new id and returns that.
    [[nodiscard]] Result<std::string> add(simulation::Material material);
    /// Replaces an own material that has the same id.
    [[nodiscard]] Status replace(const simulation::Material& material);
    [[nodiscard]] Status remove(const std::string& id);

    /// One line, without surrounding spaces, not too long; may become empty.
    [[nodiscard]] static QString cleanName(const QString& name);
    [[nodiscard]] static QByteArray toJson(const simulation::Material& material);
    [[nodiscard]] static Result<simulation::Material> fromJson(const QByteArray& json, const std::string& id);

private:
    [[nodiscard]] QString pathOf(const std::string& id) const;
    [[nodiscard]] Status write(const simulation::Material& material) const;

    QString m_directory;
    std::vector<simulation::Material> m_materials;
    QStringList m_problems;
};

} // namespace loom::ui
