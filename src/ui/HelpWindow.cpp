#include "ui/HelpWindow.h"

#include <QFile>
#include <QHBoxLayout>
#include <QListWidget>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>

namespace loom::ui {

using namespace Qt::StringLiterals;

QString HelpWindow::guide()
{
    //: The language code of the built-in guide, as in guide.en.md; not shown.
    const QString language = tr("en");
    for (const QString& code : {language, u"en"_s}) {
        QFile file(u":/loompixel/help/guide.%1.md"_s.arg(code));
        if (file.open(QIODevice::ReadOnly))
            return QString::fromUtf8(file.readAll());
    }
    return {};
}

HelpWindow::HelpWindow(QWidget* parent) : QDialog(parent), m_chapters(new QListWidget), m_text(new QTextBrowser)
{
    setObjectName(u"helpWindow"_s);
    setWindowTitle(tr("Weaving Guide"));
    setAttribute(Qt::WA_DeleteOnClose);
    m_chapters->setObjectName(u"helpChapters"_s);
    m_text->setObjectName(u"helpText"_s);
    // Commands in italics are easier to read than in the font for code.
    QString text = guide();
    static const QRegularExpression command(u"`([^`>]+) > ([^`]+)`"_s);
    text.replace(command, u"*\\1 › \\2*"_s);
    m_text->setMarkdown(text);
    for (QTextBlock block = m_text->document()->begin(); block.isValid(); block = block.next()) {
        if (block.blockFormat().headingLevel() != 2)
            continue;
        auto* item = new QListWidgetItem(block.text(), m_chapters);
        item->setData(Qt::UserRole, block.position());
    }
    auto* layout = new QHBoxLayout(this);
    layout->addWidget(m_chapters, 2);
    layout->addWidget(m_text, 5);
    resize(900, 640);
    connect(m_chapters, &QListWidget::currentRowChanged, this, &HelpWindow::showChapter);
}

void HelpWindow::showChapter(int index)
{
    const QListWidgetItem* item = m_chapters->item(index);
    if (!item)
        return;
    QTextCursor cursor(m_text->document());
    // From the end back, so that the heading comes to stand at the top.
    cursor.movePosition(QTextCursor::End);
    m_text->setTextCursor(cursor);
    cursor.setPosition(item->data(Qt::UserRole).toInt());
    m_text->setTextCursor(cursor);
    m_text->verticalScrollBar()->setValue(m_text->verticalScrollBar()->value() + m_text->cursorRect().top());
}

} // namespace loom::ui
