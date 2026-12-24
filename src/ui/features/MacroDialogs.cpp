#include "ui/features/MacroDialogs.h"

#include "macros/MacroFile.h"
#include "ui/EngineText.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyle>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cstddef>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

QLineEdit* nameEdit(const QString& name)
{
    auto* edit = new QLineEdit(name);
    edit->setObjectName(u"macroName"_s);
    edit->setMaxLength(macro_file::kMaxNameLength);
    edit->selectAll();
    return edit;
}

QPlainTextEdit* descriptionEdit(const QString& text)
{
    auto* edit = new QPlainTextEdit(text);
    edit->setObjectName(u"macroDescription"_s);
    edit->setTabChangesFocus(true);
    edit->setMaximumHeight(90);
    return edit;
}

} // namespace

// ------------------------------------------------------------------ details

MacroDetailsDialog::MacroDetailsDialog(const QString& title, const QString& name, const QString& description,
                                       QWidget* parent)
    : QDialog(parent), m_name(nameEdit(name)), m_description(descriptionEdit(description))
{
    setWindowTitle(title);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* form = new QFormLayout(this);
    form->addRow(tr("Name:"), m_name);
    form->addRow(tr("Description:"), m_description);
    form->addRow(buttons);
    setMinimumWidth(360);

    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    const auto update = [this, ok] { ok->setEnabled(!this->name().isEmpty()); };
    connect(m_name, &QLineEdit::textChanged, this, update);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    update();
}

QString MacroDetailsDialog::name() const { return macro_file::cleanName(m_name->text()); }
QString MacroDetailsDialog::description() const { return m_description->toPlainText().trimmed(); }

// ---------------------------------------------------------------- recording

MacroRecordingDialog::MacroRecordingDialog(const OperationRegistry& registry, const MacroRecorder::Recording& recording,
                                           bool mayContinue, QWidget* parent)
    : QDialog(parent)
    , m_name(nameEdit(tr("Recorded Macro")))
    , m_description(descriptionEdit({}))
    , m_mayContinue(mayContinue)
{
    setWindowTitle(tr("Save Macro"));
    auto* steps = new QListWidget;
    steps->setObjectName(u"recordedSteps"_s);
    steps->setMinimumHeight(120);
    std::size_t gap = 0;
    const auto addGaps = [&](std::size_t position) {
        for (; gap < recording.gaps.size() && recording.gaps[gap].afterStep == position; ++gap) {
            auto* item = new QListWidgetItem(tr("Missing: %1").arg(recording.gaps[gap].what), steps);
            item->setIcon(style()->standardIcon(QStyle::SP_MessageBoxWarning));
        }
    };
    addGaps(0);
    for (std::size_t i = 0; i < recording.steps.size(); ++i) {
        steps->addItem(tr("%1. %2").arg(QString::number(i + 1), operationLabel(registry, recording.steps[i].operation)));
        addGaps(i + 1);
    }

    auto* message = new QLabel;
    message->setObjectName(u"recordingMessage"_s);
    message->setWordWrap(true);
    if (recording.steps.empty()) {
        message->setText(recording.gaps.empty()
                             ? tr("Nothing has been recorded. Only commands from the menus become steps of a macro.")
                             : tr("Nothing that a macro can repeat has been recorded. Work with tools and changes made in "
                                  "panels cannot be recorded, only commands from the menus."));
    } else if (!recording.gaps.empty()) {
        message->setText(tr("The changes marked “Missing” are not part of the macro. Work with tools and some changes made "
                            "in panels cannot be repeated on another design. The macro may therefore give a different "
                            "result."));
    }
    message->setVisible(!message->text().isEmpty());

    auto* buttons = new QDialogButtonBox;
    QPushButton* save = buttons->addButton(QDialogButtonBox::Save);
    QPushButton* discard = buttons->addButton(QDialogButtonBox::Discard);
    auto* form = new QFormLayout(this);
    form->addRow(steps);
    form->addRow(message);
    form->addRow(tr("Name:"), m_name);
    form->addRow(tr("Description:"), m_description);
    form->addRow(buttons);
    setMinimumWidth(420);

    const auto update = [this, save, any = !recording.steps.empty()] { save->setEnabled(any && !name().isEmpty()); };
    connect(m_name, &QLineEdit::textChanged, this, update);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(discard, &QPushButton::clicked, this, [this] { done(Discard); });
    if (mayContinue) {
        QPushButton* goOn = buttons->addButton(tr("Continue Recording"), QDialogButtonBox::RejectRole);
        goOn->setObjectName(u"continueRecording"_s);
        connect(goOn, &QPushButton::clicked, this, &QDialog::reject);
    }
    update();
}

QString MacroRecordingDialog::name() const { return macro_file::cleanName(m_name->text()); }
QString MacroRecordingDialog::description() const { return m_description->toPlainText().trimmed(); }

void MacroRecordingDialog::reject()
{
    // Escape must not throw away a recording that cannot go on.
    if (m_mayContinue)
        QDialog::reject();
    else if (QMessageBox::question(this, windowTitle(), tr("Discard the recording?"),
                                   QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel)
             == QMessageBox::Discard)
        done(Discard);
}

// ----------------------------------------------------------------- new step

MacroStepDialog::MacroStepDialog(const OperationRegistry& registry, QWidget* parent)
    : QDialog(parent), m_search(new QLineEdit), m_tree(new QTreeWidget)
{
    setWindowTitle(tr("Add Step"));
    m_search->setObjectName(u"stepSearch"_s);
    m_search->setPlaceholderText(tr("Search commands"));
    m_search->setClearButtonEnabled(true);
    m_tree->setObjectName(u"stepOperations"_s);
    m_tree->setHeaderHidden(true);
    m_tree->setMinimumSize(320, 340);

    const QMap<QString, QString> titles{
        {u"image"_s, tr("Image")},          {u"colors"_s, tr("Colours")},         {u"transform"_s, tr("Transform")},
        {u"rapport"_s, tr("Rapport")},      {u"fill"_s, tr("Fill")},              {u"layer"_s, tr("Layers")},
        {u"selection"_s, tr("Selection")},  {u"select"_s, tr("Selection")},       {u"motif"_s, tr("Motifs")},
        {u"colorway"_s, tr("Colourways")},  {u"textile"_s, tr("Textile")},        {u"production"_s, tr("Production")},
        {u"simulation"_s, tr("Simulation")}};
    QMap<QString, QTreeWidgetItem*> groups;
    for (const Operation& operation : registry.all()) {
        const QString id = QString::fromStdString(operation.id);
        const QString prefix = id.section(u'.', 0, 0);
        const QString title = titles.value(prefix, prefix);
        QTreeWidgetItem*& group = groups[title];
        if (!group) {
            group = new QTreeWidgetItem(m_tree, {title});
            group->setFlags(Qt::ItemIsEnabled);
        }
        auto* item = new QTreeWidgetItem(group, {engineText(operation.label)});
        item->setData(0, Qt::UserRole, id);
        item->setToolTip(0, operation.destructive ? tr("%1 – removes information from the design").arg(id) : id);
    }
    m_tree->expandAll();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setText(tr("Add"));
    m_ok->setEnabled(false);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_search);
    layout->addWidget(m_tree, 1);
    layout->addWidget(buttons);
    connect(m_search, &QLineEdit::textChanged, this, &MacroStepDialog::filter);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] { m_ok->setEnabled(!operation().empty()); });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (!item->data(0, Qt::UserRole).toString().isEmpty())
            accept();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

std::string MacroStepDialog::operation() const
{
    const QTreeWidgetItem* item = m_tree->currentItem();
    return item && !item->isHidden() ? item->data(0, Qt::UserRole).toString().toStdString() : std::string();
}

void MacroStepDialog::filter(const QString& text)
{
    QTreeWidgetItem* first = nullptr;
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = m_tree->topLevelItem(g);
        int visible = 0;
        for (int i = 0; i < group->childCount(); ++i) {
            QTreeWidgetItem* item = group->child(i);
            const bool matches = item->text(0).contains(text, Qt::CaseInsensitive)
                || item->data(0, Qt::UserRole).toString().contains(text, Qt::CaseInsensitive);
            item->setHidden(!matches);
            if (matches && visible++ == 0 && !first)
                first = item;
        }
        group->setHidden(visible == 0);
    }
    // Return then adds the first match.
    m_tree->setCurrentItem(text.isEmpty() ? nullptr : first);
    m_ok->setEnabled(!operation().empty());
}

} // namespace loom::ui
