#pragma once

#include <QDialog>
#include <QString>

class QListWidget;
class QTextBrowser;

namespace loom::ui {

/// The built-in guide with a list of its chapters.
class HelpWindow final : public QDialog {
    Q_OBJECT

public:
    explicit HelpWindow(QWidget* parent);

    /// The guide in the language of the interface, as Markdown.
    [[nodiscard]] static QString guide();

private:
    void showChapter(int index);

    QListWidget* m_chapters;
    QTextBrowser* m_text;
};

} // namespace loom::ui
