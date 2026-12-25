#pragma once

#include <QDialog>
#include <QString>

class QCheckBox;
class QComboBox;
class QSpinBox;

namespace loom::ui {

/// Settings that are not part of a design. Stored in QSettings.
struct Preferences {
    QString language = QStringLiteral("system"); ///< takes effect at the next start
    int recoveryMinutes = 2;                     ///< 0: no recovery copies
    bool keepBackup = true;                      ///< keep the previous version when saving
    int undoMegabytes = 512;                     ///< per design, for designs opened later
    bool checkForUpdates = true;                 ///< once a day, at the start

    [[nodiscard]] static Preferences load();
    void save() const;
};

class PreferencesDialog final : public QDialog {
    Q_OBJECT

public:
    explicit PreferencesDialog(const Preferences& preferences, QWidget* parent = nullptr);
    [[nodiscard]] Preferences preferences() const;

private:
    QComboBox* m_language;
    QSpinBox* m_recovery;
    QCheckBox* m_backup;
    QSpinBox* m_undo;
    QCheckBox* m_updates;
};

} // namespace loom::ui
