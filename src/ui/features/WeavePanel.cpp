#include "ui/features/WeavePanel.h"

#include "textile/TextileData.h"
#include "textile/WeaveTools.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/TextileWorkspace.h"
#include "ui/features/WeaveGenerator.h"
#include "ui/features/WeaveGrid.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr std::size_t kMaxHistory = 100;
constexpr int kKeyRole = Qt::UserRole;

// Entries of the group box besides the names of preset groups.
constexpr QLatin1StringView kDesignGroup{"design"};
constexpr QLatin1StringView kLibraryGroup{"library"};

} // namespace

WeavePanel::WeavePanel(TextileWorkspace& workspace, QWidget* parent)
    : QWidget(parent), m_workspace(workspace), m_group(new QComboBox), m_list(new QListWidget), m_name(new QLineEdit),
      m_grid(new WeaveGrid), m_ends(new QSpinBox), m_picks(new QSpinBox), m_undo(new QToolButton), m_floats(new QLabel),
      m_limit(new QSpinBox), m_colored(new QCheckBox(tr("In the thread colours"))), m_repeat(new WeaveRepeatView),
      m_saveDesign(new QPushButton(tr("Save in Design"))), m_saveLibrary(new QPushButton(tr("Save in Library"))),
      m_delete(new QPushButton(tr("Delete")))
{
    m_group->setObjectName(u"weaveGroup"_s);
    m_list->setObjectName(u"weaveList"_s);
    m_name->setObjectName(u"weaveName"_s);
    m_grid->setObjectName(u"weaveGrid"_s);
    m_ends->setObjectName(u"weaveEnds"_s);
    m_picks->setObjectName(u"weavePicks"_s);
    m_floats->setObjectName(u"weaveFloats"_s);
    m_limit->setObjectName(u"weaveFloatLimit"_s);
    m_saveDesign->setObjectName(u"weaveSaveDesign"_s);
    m_saveLibrary->setObjectName(u"weaveSaveLibrary"_s);
    m_delete->setObjectName(u"weaveDelete"_s);

    m_list->setIconSize({32, 32});
    m_list->setMinimumHeight(120);
    m_list->setMaximumHeight(200);
    m_name->setPlaceholderText(tr("Name of the weave"));
    m_name->setMaxLength(static_cast<int>(TextileData::kMaxNameLength));
    for (QSpinBox* box : {m_ends, m_picks}) {
        box->setRange(1, TextileData::kMaxWeaveThreads);
        box->setKeyboardTracking(false);
    }
    m_limit->setRange(0, TextileData::kMaxWeaveThreads);
    m_limit->setSpecialValueText(tr("off"));
    m_floats->setWordWrap(true);
    m_colored->setToolTip(tr("Uses the warp and weft colours of the design instead of black and white."));

    auto* gridArea = new QScrollArea;
    gridArea->setWidget(m_grid);
    gridArea->setAlignment(Qt::AlignCenter);
    gridArea->setFixedHeight(244);

    auto* size = new QHBoxLayout;
    size->addWidget(new QLabel(tr("Ends:")));
    size->addWidget(m_ends);
    size->addWidget(new QLabel(tr("Picks:")));
    size->addWidget(m_picks);
    size->addStretch();

    auto* tools = new QGridLayout;
    tools->setSpacing(2);
    int count = 0;
    const auto place = [&](QToolButton* button) {
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        tools->addWidget(button, count / 4, count % 4);
        ++count;
    };
    const auto tool = [&](const QString& name, const QString& text, const QString& help, std::function<Weave(const Weave&)> change) {
        auto* button = new QToolButton;
        button->setObjectName(name);
        button->setText(text);
        button->setToolTip(help);
        connect(button, &QToolButton::clicked, this, [this, change = std::move(change)] { replaceWeave(change(m_grid->weave())); });
        place(button);
    };
    tool(u"weaveLeft"_s, u"←"_s, tr("Move the marks one end to the left"), [](const Weave& w) { return shifted(w, -1, 0); });
    tool(u"weaveRight"_s, u"→"_s, tr("Move the marks one end to the right"), [](const Weave& w) { return shifted(w, 1, 0); });
    tool(u"weaveUp"_s, u"↑"_s, tr("Move the marks one pick up"), [](const Weave& w) { return shifted(w, 0, -1); });
    tool(u"weaveDown"_s, u"↓"_s, tr("Move the marks one pick down"), [](const Weave& w) { return shifted(w, 0, 1); });
    tool(u"weaveInvert"_s, tr("Invert"), tr("Exchange warp and weft: the back of the cloth"), [](const Weave& w) { return w.inverted(); });
    tool(u"weaveMirror"_s, u"S ↔ Z"_s, tr("Mirror from left to right: an S twill becomes a Z twill"), mirroredEnds);
    tool(u"weaveFlip"_s, tr("Flip"), tr("Mirror from top to bottom"), mirroredPicks);
    tool(u"weaveRotate"_s, tr("Rotate"), tr("Turn the marks clockwise by 90°"), rotated);
    tool(u"weaveReduce"_s, tr("Reduce"), tr("Reduce to the smallest repeat"), [](const Weave& w) { return w.reduced(); });
    m_undo->setObjectName(u"weaveUndo"_s);
    m_undo->setText(tr("Undo"));
    m_undo->setToolTip(tr("Undo the last change to this draft"));
    connect(m_undo, &QToolButton::clicked, this, [this] {
        if (m_history.empty())
            return;
        m_grid->setWeave(m_history.back());
        m_history.pop_back();
        showWeave();
    });
    place(m_undo);
    auto* copy = new QToolButton;
    copy->setText(tr("Copy"));
    copy->setToolTip(tr("Copy the draft as text: one line of 0 and 1 per pick"));
    connect(copy, &QToolButton::clicked, this, [this] {
        QString text = QString::fromStdString(m_grid->weave().toText());
        QGuiApplication::clipboard()->setText(text.replace(u'/', u'\n'));
    });
    place(copy);
    auto* pasteButton = new QToolButton;
    pasteButton->setObjectName(u"weavePaste"_s);
    pasteButton->setText(tr("Paste"));
    pasteButton->setToolTip(tr("Read a draft from text: one line of 0 and 1 per pick"));
    connect(pasteButton, &QToolButton::clicked, this, &WeavePanel::paste);
    place(pasteButton);
    auto* generate = new QToolButton;
    generate->setObjectName(u"weaveGenerate"_s);
    generate->setText(tr("Make…"));
    generate->setToolTip(tr("Make a twill, a satin or a pointed weave from its first pick and a step"));
    connect(generate, &QToolButton::clicked, this, [this] {
        const QPointer<WeavePanel> guard(this);
        WeaveGenerator dialog(window());
        if (dialog.exec() == QDialog::Accepted && guard && dialog.weave())
            showNewWeave(dialog.name(), *dialog.weave());
    });
    place(generate);

    auto* limit = new QHBoxLayout;
    limit->addWidget(new QLabel(tr("Mark floats over:")));
    limit->addWidget(m_limit);
    limit->addStretch();
    auto* save = new QHBoxLayout;
    save->addWidget(m_saveDesign);
    save->addWidget(m_saveLibrary);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_group);
    layout->addWidget(m_list);
    layout->addWidget(m_delete, 0, Qt::AlignRight);
    layout->addWidget(m_name);
    layout->addWidget(gridArea);
    layout->addLayout(size);
    layout->addLayout(tools);
    layout->addWidget(m_floats);
    layout->addLayout(limit);
    layout->addWidget(m_repeat);
    layout->addWidget(m_colored);
    layout->addLayout(save);
    layout->addStretch();

    connect(m_group, &QComboBox::currentIndexChanged, this, &WeavePanel::fillList);
    connect(m_list, &QListWidget::currentItemChanged, this, [this](const QListWidgetItem* item) { loadItem(item); });
    connect(m_list, &QListWidget::itemClicked, this, &WeavePanel::loadItem); // brings back an edited weave
    connect(m_grid, &WeaveGrid::aboutToEdit, this, &WeavePanel::rememberForUndo);
    connect(m_grid, &WeaveGrid::edited, this, &WeavePanel::showWeave);
    connect(m_ends, &QSpinBox::valueChanged, this, &WeavePanel::changeSize);
    connect(m_picks, &QSpinBox::valueChanged, this, &WeavePanel::changeSize);
    connect(m_limit, &QSpinBox::valueChanged, m_grid, &WeaveGrid::setFloatLimit);
    connect(m_colored, &QCheckBox::toggled, this, &WeavePanel::showWeave);
    connect(m_name, &QLineEdit::textChanged, this, &WeavePanel::updateButtons);
    connect(m_saveDesign, &QPushButton::clicked, this, &WeavePanel::saveInDesign);
    connect(m_saveLibrary, &QPushButton::clicked, this, &WeavePanel::saveInLibrary);
    connect(m_delete, &QPushButton::clicked, this, &WeavePanel::deleteSelected);
    connect(&workspace, &TextileWorkspace::dataChanged, this, [this] {
        if (m_group->currentData().toString() == kDesignGroup)
            fillList();
        showWeave();
    });
    connect(&workspace, &TextileWorkspace::libraryChanged, this, [this] {
        if (m_group->currentData().toString() == kLibraryGroup)
            fillList();
    });
    fillGroups();
    showWeave();
}

const Weave& WeavePanel::weave() const { return m_grid->weave(); }

void WeavePanel::fillGroups()
{
    const QSignalBlocker blocker(m_group);
    QStringList groups;
    for (const WeavePreset& preset : weavePresets()) {
        const QString group = QString::fromStdString(preset.group);
        if (!groups.contains(group)) {
            groups << group;
            m_group->addItem(engineText(preset.group), group);
        }
    }
    m_group->insertSeparator(m_group->count());
    m_group->addItem(tr("Weaves in this design"), QString(kDesignGroup));
    m_group->addItem(tr("My library"), QString(kLibraryGroup));
    fillList();
}

void WeavePanel::fillList()
{
    const QSignalBlocker blocker(m_list);
    const QString selected = m_list->currentItem() ? m_list->currentItem()->data(kKeyRole).toString() : QString();
    m_list->clear();
    const auto add = [&](const Weave& weave, const QString& name, const QString& key) {
        auto* item = new QListWidgetItem(weaveIcon(weave), name, m_list);
        item->setData(kKeyRole, key);
        item->setToolTip(tr("%1 ends × %2 picks").arg(weave.ends()).arg(weave.picks()));
        if (key == selected)
            m_list->setCurrentItem(item);
    };
    const QString group = m_group->currentData().toString();
    if (group == kDesignGroup) {
        for (const DesignWeave& item : m_workspace.data().weaves)
            add(item.weave, QString::fromStdString(item.name), QString::fromStdString(item.id));
    } else if (group == kLibraryGroup) {
        for (const LibraryWeave& item : m_workspace.libraryWeaves())
            add(item.weave, item.name, item.file);
    } else {
        for (const WeavePreset& item : weavePresets()) {
            if (QString::fromStdString(item.group) == group)
                add(item.weave, engineText(item.label), QString::fromStdString(item.id));
        }
    }
    updateButtons();
}

void WeavePanel::loadItem(const QListWidgetItem* item)
{
    if (!item) {
        updateButtons();
        return;
    }
    const QString key = item->data(kKeyRole).toString();
    if (m_group->currentData().toString() == kLibraryGroup) {
        const auto& library = m_workspace.libraryWeaves();
        const auto entry = std::find_if(library.begin(), library.end(), [&](const LibraryWeave& w) { return w.file == key; });
        if (entry != library.end())
            loadWeave(entry->name, entry->weave);
        return;
    }
    const std::string id = key.toStdString();
    if (const Weave* weave = m_workspace.data().findWeave(id))
        loadWeave(item->text(), *weave);
}

void WeavePanel::editWeave(const std::string& id)
{
    const Weave* weave = m_workspace.data().findWeave(id);
    if (!weave)
        return;
    const WeavePreset* preset = findWeavePreset(id);
    m_group->setCurrentIndex(m_group->findData(preset ? QString::fromStdString(preset->group) : QString(kDesignGroup)));
    const QString key = QString::fromStdString(id);
    for (int row = 0; row < m_list->count(); ++row) {
        if (m_list->item(row)->data(kKeyRole).toString() == key)
            m_list->setCurrentRow(row);
    }
    // Setting the row loads it, unless it was current already.
    loadWeave(m_list->currentItem() ? m_list->currentItem()->text() : QString(), *weave);
}

void WeavePanel::loadWeave(const QString& name, const Weave& weave)
{
    m_name->setText(name);
    replaceWeave(weave); // "Undo" brings an unsaved draft back
}

void WeavePanel::showNewWeave(const QString& name, const Weave& weave)
{
    m_list->setCurrentRow(-1); // none of the list is meant
    loadWeave(name, weave);
}

void WeavePanel::rememberForUndo()
{
    m_history.push_back(m_grid->weave());
    if (m_history.size() > kMaxHistory)
        m_history.erase(m_history.begin());
}

void WeavePanel::replaceWeave(const Weave& weave)
{
    if (weave == m_grid->weave())
        return;
    rememberForUndo();
    m_grid->setWeave(weave);
    showWeave();
}

void WeavePanel::showWeave()
{
    const Weave& weave = m_grid->weave();
    const QSignalBlocker endsBlocker(m_ends);
    const QSignalBlocker picksBlocker(m_picks);
    m_ends->setValue(weave.ends());
    m_picks->setValue(weave.picks());
    const FloatAnalysis floats = weave.analyseFloats();
    QString text = tr("Longest floats: warp %1 on the face, %2 on the back; weft %3 on the face, %4 on the back. "
                      "The face shows %5 % warp.")
                       .arg(floats.warpFace)
                       .arg(floats.warpBack)
                       .arg(floats.weftFace)
                       .arg(floats.weftBack)
                       .arg(qRound(floats.warpShare * 100.0));
    if (floats.looseEnds + floats.loosePicks > 0)
        text += u' ' + tr("Never bound: %1 ends, %2 picks.").arg(floats.looseEnds).arg(floats.loosePicks);
    m_floats->setText(text);
    m_repeat->setWeave(weave);
    m_repeat->setThreads(m_colored->isChecked() ? &m_workspace.data() : nullptr);
    updateButtons();
}

void WeavePanel::updateButtons()
{
    const bool named = !m_name->text().trimmed().isEmpty();
    m_undo->setEnabled(!m_history.empty());
    m_saveDesign->setEnabled(named && m_workspace.isUsable());
    m_saveLibrary->setEnabled(named);
    const QString group = m_group->currentData().toString();
    m_delete->setEnabled(m_list->currentItem() && (group == kDesignGroup || group == kLibraryGroup));
}

void WeavePanel::changeSize() { replaceWeave(resized(m_grid->weave(), m_ends->value(), m_picks->value())); }

void WeavePanel::paste()
{
    const Result<Weave> weave = Weave::fromText(QGuiApplication::clipboard()->text().toStdString());
    if (!weave)
        m_workspace.host().showStatus(engineText(weave.error().message));
    else if (weave.value().ends() > TextileData::kMaxWeaveThreads || weave.value().picks() > TextileData::kMaxWeaveThreads)
        m_workspace.host().showStatus(tr("A weave may have at most %1 ends and picks here.").arg(TextileData::kMaxWeaveThreads));
    else
        replaceWeave(weave.value());
}

void WeavePanel::saveInDesign()
{
    const std::string name = boundedName(m_name->text()).toStdString();
    if (name.empty())
        return;
    const Weave weave = m_grid->weave();
    // The same name replaces a weave of the design, a new one adds another.
    std::string id;
    const bool saved = m_workspace.change("Save Weave", [&](TextileData& data) {
        const auto entry = std::find_if(data.weaves.begin(), data.weaves.end(),
                                        [&](const DesignWeave& item) { return item.name == name; });
        if (entry != data.weaves.end()) {
            entry->weave = weave;
            id = entry->id;
        } else {
            id = newWeaveId().toStdString();
            data.weaves.push_back({id, name, weave});
        }
    });
    if (!saved)
        return;
    m_group->setCurrentIndex(m_group->findData(QString(kDesignGroup)));
    const QSignalBlocker blocker(m_list);
    for (int row = 0; row < m_list->count(); ++row) {
        if (m_list->item(row)->data(kKeyRole).toString() == QString::fromStdString(id))
            m_list->setCurrentRow(row);
    }
    updateButtons();
}

void WeavePanel::saveInLibrary()
{
    LibraryWeave entry{{}, boundedName(m_name->text()), m_grid->weave()};
    if (entry.name.isEmpty())
        return;
    for (const LibraryWeave& item : m_workspace.libraryWeaves()) {
        if (item.name.compare(entry.name, Qt::CaseInsensitive) == 0) {
            entry.file = item.file;
            break;
        }
    }
    const QPointer<WeavePanel> guard(this);
    if (!entry.file.isEmpty()
        && QMessageBox::question(this, tr("Save Weave"), tr("“%1” already exists. Replace it?").arg(entry.name))
            != QMessageBox::Yes)
        return;
    if (guard)
        m_workspace.saveWeave(entry);
}

void WeavePanel::deleteSelected()
{
    const QListWidgetItem* item = m_list->currentItem();
    if (!item)
        return;
    const QString key = item->data(kKeyRole).toString();
    const QString name = item->text();
    if (m_group->currentData().toString() == kDesignGroup) {
        // Can be undone, so there is no question. Its colours go back to the ground.
        const std::string id = key.toStdString();
        m_workspace.change("Delete Weave", [&](TextileData& data) {
            std::erase_if(data.weaves, [&](const DesignWeave& weave) { return weave.id == id; });
            for (CompoundWeave& compound : data.compounds) {
                for (Crossing& crossing : compound.crossings) {
                    if (crossing.weave == id)
                        crossing.weave = TextileData{}.groundWeave;
                }
            }
            std::erase_if(data.assignments, [&](const WeaveAssignment& entry) { return entry.weave == id; });
            if (data.groundWeave == id)
                data.groundWeave = TextileData{}.groundWeave;
        });
        return;
    }
    const QPointer<WeavePanel> guard(this);
    if (QMessageBox::question(this, tr("Delete Weave"),
                              tr("Delete “%1” from the library? This cannot be undone. Designs that use it keep their copy.").arg(name))
            == QMessageBox::Yes
        && guard)
        m_workspace.deleteWeave(key);
}

} // namespace loom::ui
