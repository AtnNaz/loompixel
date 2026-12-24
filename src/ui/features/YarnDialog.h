#pragma once

#include "document/DocumentState.h"
#include "textile/TextileLibrary.h"
#include "textile/Yarns.h"

#include <QDialog>
#include <QList>
#include <QThreadPool>
#include <QTimer>

#include <functional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTableWidget;

namespace loom::ui {

/// The yarns of the library, which are saved as they are edited, and which of them the
/// threads of a design are made of.
class YarnDialog final : public QDialog {
    Q_OBJECT

public:
    /// A colour of threads and what it is used for.
    struct Thread {
        Rgba8 color;
        QString use;
        QString label; ///< name and code of the colour
    };
    YarnDialog(YarnSet set, std::vector<Thread> threads, const QString& directory, QWidget* parent);
    ~YarnDialog() override;

    /// The yarns of the design, when the dialog was accepted.
    [[nodiscard]] const YarnSet& yarns() const { return m_set; }
    /// Whether they are also to be entered in the production data.
    [[nodiscard]] bool forProduction() const;

    /// However the dialog is closed, the library keeps what has been entered.
    void done(int result) override;

private:
    [[nodiscard]] QWidget* createLibrary();
    [[nodiscard]] QWidget* createForm();
    [[nodiscard]] QWidget* createThreads();
    [[nodiscard]] int current() const;
    void reload(const std::string& select);
    void showList(int row);
    void showYarn();
    void showThreads();
    void edited(); ///< a field of the form
    void save();   ///< what has been edited, if anything
    void add(YarnSample yarn);
    void scan(bool asNew);
    void remove();
    void applyThreads();
    void run(std::function<Status()> work);
    [[nodiscard]] const YarnSample* findYarn(const std::string& id) const;

    YarnSet m_set;
    std::vector<Thread> m_threads;
    QString m_directory;
    QList<LibraryYarn> m_library;
    bool m_loading = false;
    int m_unsaved = -1; ///< row whose file is behind the form

    QListWidget* m_list;
    QWidget* m_form = nullptr;
    QLineEdit* m_name;
    QLineEdit* m_material;
    QDoubleSpinBox* m_count;
    QComboBox* m_unit;
    QDoubleSpinBox* m_turns;
    QComboBox* m_twist;
    QDoubleSpinBox* m_diameter;
    QPushButton* m_color;
    QLabel* m_texture;
    QPushButton* m_noTexture;
    QTableWidget* m_table;
    QCheckBox* m_production;
    QLabel* m_status;
    QTimer m_saveSoon;
    QThreadPool m_files; ///< one thread: keeps saving, deleting and loading in order
};

} // namespace loom::ui
