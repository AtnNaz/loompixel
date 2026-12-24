#pragma once

#include "operations/Parameters.h"

#include <QWidget>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace loom::ui {

/// A form built from parameter descriptions: used by operation dialogs, the
/// tool options panel and the macro editor.
class ParamForm final : public QWidget {
    Q_OBJECT

public:
    explicit ParamForm(QWidget* parent = nullptr);

    /// Rebuilds the form. `palette` is offered when picking colours.
    void setParameters(const std::vector<ParamSpec>& specs, const ParamSet& values,
                       const std::vector<Rgba8>& palette = {});
    /// Updates the shown values without emitting changed().
    void setValues(const ParamSet& values);
    [[nodiscard]] const ParamSet& values() const { return m_values; }

Q_SIGNALS:
    void changed();

private:
    void store(const std::string& id, ParamValue value);

    ParamSet m_values;
    std::map<std::string, std::function<void(const ParamSet&)>> m_loaders;
    QWidget* m_content = nullptr;
    bool m_loading = false;
};

} // namespace loom::ui
