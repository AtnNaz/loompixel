#include "ui/features/YarnDialog.h"

#include "application/Background.h"
#include "textile/YarnFiles.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/features/TextileWorkspace.h"
#include "ui/features/YarnScanDialog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

enum Column { ColorColumn, UseColumn, YarnColumn, DyedColumn, Columns };

/// Zero stands for a value that is not known.
QDoubleSpinBox* valueBox(const QString& name, double maximum, int decimals, const QString& suffix)
{
    auto* box = new QDoubleSpinBox;
    box->setObjectName(name);
    box->setRange(0.0, maximum);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
    box->setSpecialValueText(YarnDialog::tr("not known"));
    box->setKeyboardTracking(false);
    return box;
}
std::optional<double> valueOf(const QDoubleSpinBox& box) { return box.value() > 0.0 ? std::optional<double>(box.value()) : std::nullopt; }

QPixmap yarnPicture(const YarnSample& yarn, QSize size)
{
    if (yarn.texture)
        return texturePicture(*yarn.texture, size);
    QPixmap pixmap(size);
    pixmap.fill(toQColor(yarn.color));
    return pixmap;
}

} // namespace

YarnDialog::YarnDialog(YarnSet set, std::vector<Thread> threads, const QString& directory, QWidget* parent)
    : QDialog(parent), m_set(std::move(set)), m_threads(std::move(threads)), m_directory(directory), m_list(new QListWidget), m_name(new QLineEdit),
      m_material(new QLineEdit), m_count(valueBox(u"yarnCount"_s, YarnSample::kMaxCount, 2, {})), m_unit(new QComboBox),
      m_turns(valueBox(u"yarnTurns"_s, YarnSample::kMaxTurns, 0, tr(" turns per metre"))), m_twist(new QComboBox),
      m_diameter(valueBox(u"yarnDiameter"_s, YarnSample::kMaxDiameter, 3, u" mm"_s)), m_color(new QPushButton), m_texture(new QLabel),
      m_noTexture(new QPushButton(tr("Remove Picture"))), m_table(new QTableWidget(0, Columns)),
      m_production(new QCheckBox(tr("Enter these yarns in the production data as well"))), m_status(new QLabel)
{
    setObjectName(u"yarnDialog"_s);
    setWindowTitle(tr("Yarns"));
    m_files.setMaxThreadCount(1);
    auto* upper = new QHBoxLayout;
    upper->addWidget(createLibrary(), 1);
    upper->addWidget(createForm(), 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_status->setObjectName(u"yarnStatus"_s);
    m_status->setWordWrap(true);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(upper, 1);
    layout->addWidget(createThreads(), 1);
    layout->addWidget(m_status);
    layout->addWidget(buttons);
    resize(840, 720);

    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(600);
    connect(&m_saveSoon, &QTimer::timeout, this, &YarnDialog::save);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        for (QDoubleSpinBox* box : {m_count, m_turns, m_diameter})
            box->interpretText();
        save();
        applyThreads();
        if (const Status valid = checkYarnSet(m_set); !valid) {
            m_status->setText(engineText(valid.error().message));
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    showYarn();
    showThreads();
    reload({});
}

YarnDialog::~YarnDialog() { m_files.waitForDone(); }

void YarnDialog::done(int result)
{
    // Numbers that are still being typed count as well.
    for (QDoubleSpinBox* box : {m_count, m_turns, m_diameter})
        box->interpretText();
    save();
    QDialog::done(result);
}

bool YarnDialog::forProduction() const { return m_production->isChecked(); }

QWidget* YarnDialog::createLibrary()
{
    auto* box = new QGroupBox(tr("Library, for all designs"));
    auto* layout = new QVBoxLayout(box);
    m_list->setObjectName(u"yarnList"_s);
    m_list->setIconSize({72, 18});
    layout->addWidget(m_list);
    auto* bar = new QHBoxLayout;
    const auto button = [&](const QString& name, const QString& text, auto handler) {
        auto* created = new QPushButton(text);
        created->setObjectName(name);
        created->setAutoDefault(false);
        bar->addWidget(created);
        connect(created, &QPushButton::clicked, this, handler);
    };
    button(u"yarnNew"_s, tr("New"), [this] {
        YarnSample yarn;
        yarn.name = tr("New yarn").toStdString();
        add(std::move(yarn));
    });
    button(u"yarnScanNew"_s, tr("From a Scan…"), [this] { scan(true); });
    button(u"yarnCopy"_s, tr("Copy"), [this] {
        if (current() < 0)
            return;
        YarnSample yarn = m_library[current()].yarn;
        yarn.name = boundedName(tr("Copy of %1").arg(QString::fromStdString(yarn.name))).toStdString();
        add(std::move(yarn));
    });
    button(u"yarnDelete"_s, tr("Delete"), [this] { remove(); });
    layout->addLayout(bar);
    connect(m_list, &QListWidget::currentRowChanged, this, [this] {
        save();
        showYarn();
    });
    return box;
}

QWidget* YarnDialog::createForm()
{
    auto* box = new QGroupBox(tr("Selected yarn"));
    m_form = box;
    auto* form = new QFormLayout(box);
    m_name->setObjectName(u"yarnName"_s);
    m_material->setObjectName(u"yarnMaterial"_s);
    m_material->setPlaceholderText(tr("such as wool or polypropylene"));
    for (QLineEdit* edit : {m_name, m_material})
        edit->setMaxLength(static_cast<int>(YarnSample::kMaxText));
    m_unit->setObjectName(u"yarnUnit"_s);
    m_unit->addItems({u"tex"_s, u"dtex"_s, u"denier"_s, u"Nm"_s, u"Ne"_s});
    m_twist->setObjectName(u"yarnTwist"_s);
    m_twist->addItems({tr("direction not known"), tr("S twist"), tr("Z twist")});
    m_diameter->setSingleStep(0.05);
    m_diameter->setToolTip(tr("The simulation draws the yarn this thick. Without it threads fill the space they have."));
    m_color->setObjectName(u"yarnColor"_s);
    m_color->setAutoDefault(false);
    m_texture->setObjectName(u"yarnTexture"_s);
    m_texture->setFixedHeight(40);
    m_noTexture->setObjectName(u"yarnNoTexture"_s);
    m_noTexture->setAutoDefault(false);
    auto* rescan = new QPushButton(tr("From a Scan…"));
    rescan->setObjectName(u"yarnRescan"_s);
    rescan->setAutoDefault(false);
    auto* count = new QHBoxLayout;
    count->addWidget(m_count, 1);
    count->addWidget(m_unit);
    auto* twist = new QHBoxLayout;
    twist->addWidget(m_turns, 1);
    twist->addWidget(m_twist);
    auto* picture = new QHBoxLayout;
    picture->addWidget(rescan);
    picture->addWidget(m_noTexture);
    picture->addStretch();
    form->addRow(tr("Name:"), m_name);
    form->addRow(tr("Material:"), m_material);
    form->addRow(tr("Count:"), count);
    form->addRow(tr("Twist:"), twist);
    form->addRow(tr("Diameter:"), m_diameter);
    form->addRow(tr("Colour:"), m_color);
    form->addRow(tr("Picture:"), m_texture);
    form->addRow({}, picture);

    connect(m_name, &QLineEdit::textEdited, this, &YarnDialog::edited);
    connect(m_material, &QLineEdit::textEdited, this, &YarnDialog::edited);
    for (QDoubleSpinBox* value : {m_count, m_turns, m_diameter})
        connect(value, &QDoubleSpinBox::valueChanged, this, &YarnDialog::edited);
    for (QComboBox* choice : {m_unit, m_twist})
        connect(choice, &QComboBox::activated, this, &YarnDialog::edited);
    connect(m_color, &QPushButton::clicked, this, [this] {
        const int row = current();
        if (row < 0)
            return;
        const QColor chosen = QColorDialog::getColor(toQColor(m_library[row].yarn.color), this, tr("Colour of the Yarn"));
        if (!chosen.isValid() || row >= m_library.size())
            return;
        m_library[row].yarn.color = {static_cast<std::uint8_t>(chosen.red()), static_cast<std::uint8_t>(chosen.green()),
                                     static_cast<std::uint8_t>(chosen.blue()), 255};
        edited();
        showYarn();
    });
    connect(m_noTexture, &QPushButton::clicked, this, [this] {
        if (current() < 0)
            return;
        m_library[current()].yarn.texture.reset();
        edited();
        showYarn();
    });
    connect(rescan, &QPushButton::clicked, this, [this] { scan(false); });
    return box;
}

QWidget* YarnDialog::createThreads()
{
    auto* box = new QGroupBox(tr("Threads of this design"));
    auto* layout = new QVBoxLayout(box);
    m_table->setObjectName(u"yarnThreads"_s);
    m_table->setMinimumHeight(70);
    m_table->setHorizontalHeaderLabels({tr("Thread colour"), tr("Used for"), tr("Made of"), tr("Dyed")});
    m_table->verticalHeader()->hide();
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(YarnColumn, QHeaderView::Stretch);
    m_production->setObjectName(u"yarnProduction"_s);
    m_production->setToolTip(tr("Adds them with their counts to the yarns of the Production panel, unless there is one of the same name."));
    layout->addWidget(m_table);
    layout->addWidget(m_production);
    return box;
}

int YarnDialog::current() const
{
    const int row = m_list->currentRow();
    return row < m_library.size() ? row : -1;
}

const YarnSample* YarnDialog::findYarn(const std::string& id) const
{
    const auto found = std::find_if(m_library.begin(), m_library.end(), [&](const LibraryYarn& entry) { return entry.yarn.id == id; });
    return found != m_library.end() ? &found->yarn : m_set.find(id);
}

void YarnDialog::run(std::function<Status()> work)
{
    runInBackground(&m_files, this, std::move(work), [this](const Status& status) {
        m_status->setText(status ? QString() : tr("The yarn could not be saved.") + u' ' + engineText(status.error().message));
    });
}

void YarnDialog::reload(const std::string& select)
{
    runInBackground(&m_files, this, [] { return loadYarns(); }, [this, select](const QList<LibraryYarn>& yarns) {
        m_unsaved = -1;
        m_library = yarns;
        int row = 0;
        for (int i = 0; i < m_library.size(); ++i) {
            if (m_library[i].yarn.id == select)
                row = i;
        }
        showList(row);
        showThreads();
    });
}

void YarnDialog::showList(int row)
{
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        for (const LibraryYarn& entry : m_library)
            new QListWidgetItem(yarnPicture(entry.yarn, {72, 18}), QString::fromStdString(entry.yarn.name), m_list);
        m_list->setCurrentRow(std::min(row, static_cast<int>(m_library.size()) - 1));
    }
    showYarn();
}

void YarnDialog::showYarn()
{
    const int row = current();
    m_form->setEnabled(row >= 0);
    m_loading = true;
    const YarnSample yarn = row < 0 ? YarnSample{} : m_library[row].yarn;
    m_name->setText(QString::fromStdString(yarn.name));
    m_material->setText(QString::fromStdString(yarn.material));
    m_count->setValue(yarn.count.value_or(0.0));
    m_unit->setCurrentIndex(static_cast<int>(yarn.unit));
    m_turns->setValue(yarn.turns.value_or(0.0));
    m_twist->setCurrentIndex(static_cast<int>(yarn.twist));
    m_diameter->setValue(yarn.diameter.value_or(0.0));
    QPixmap color(32, 16);
    color.fill(toQColor(yarn.color));
    m_color->setIcon(color);
    m_color->setText(QString::fromStdString(toHex(yarn.color)));
    m_texture->setPixmap(yarn.texture ? texturePicture(*yarn.texture, {300, 36}) : QPixmap());
    m_texture->setText(yarn.texture ? QString() : tr("none"));
    m_noTexture->setEnabled(yarn.texture.has_value());
    m_loading = false;
}

void YarnDialog::edited()
{
    const int row = current();
    if (m_loading || row < 0)
        return;
    YarnSample& yarn = m_library[row].yarn;
    if (const QString name = boundedName(m_name->text()); !name.isEmpty())
        yarn.name = name.toStdString();
    yarn.material = boundedName(m_material->text()).toStdString();
    yarn.count = valueOf(*m_count);
    yarn.unit = static_cast<YarnCountUnit>(m_unit->currentIndex());
    yarn.turns = valueOf(*m_turns);
    yarn.twist = static_cast<YarnTwist>(m_twist->currentIndex());
    yarn.diameter = valueOf(*m_diameter);
    QListWidgetItem* item = m_list->item(row);
    item->setText(QString::fromStdString(yarn.name));
    item->setIcon(yarnPicture(yarn, {72, 18}));
    for (int thread = 0; thread < m_table->rowCount(); ++thread) {
        auto* box = qobject_cast<QComboBox*>(m_table->cellWidget(thread, YarnColumn));
        if (const int index = box->findData(QString::fromStdString(yarn.id)); index >= 0) {
            box->setItemText(index, item->text());
            box->setItemIcon(index, yarnPicture(yarn, {48, 14}));
        }
    }
    m_unsaved = row;
    m_saveSoon.start();
}

void YarnDialog::save()
{
    m_saveSoon.stop();
    if (m_unsaved < 0 || m_unsaved >= m_library.size())
        return;
    run([yarn = m_library[std::exchange(m_unsaved, -1)]] { return saveYarn(yarn); });
}

void YarnDialog::add(YarnSample yarn)
{
    save();
    yarn.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    run([yarn] { return saveYarn({{}, yarn}); });
    applyThreads();
    reload(yarn.id);
}

void YarnDialog::scan(bool asNew)
{
    if (!asNew && current() < 0)
        return;
    YarnScanDialog dialog(m_directory, this);
    if (dialog.exec() != QDialog::Accepted || !dialog.result())
        return;
    m_directory = dialog.directory();
    YarnSample yarn = asNew ? YarnSample{} : m_library[current()].yarn;
    const ScannedYarn& scanned = *dialog.result();
    yarn.color = scanned.color;
    if (scanned.diameter)
        yarn.diameter = scanned.diameter;
    yarn.texture = scanned.texture;
    if (!(yarn.texture->length > 0.0)) // without a scale the pixels of the texture are taken as square
        yarn.texture->length = yarn.diameter.value_or(1.0) * yarn.texture->width / yarn.texture->height;
    if (asNew) {
        yarn.name = tr("Scanned yarn").toStdString();
        add(std::move(yarn));
        return;
    }
    m_library[current()].yarn = std::move(yarn);
    showYarn();
    edited();
}

void YarnDialog::remove()
{
    const int row = current();
    if (row < 0
        || QMessageBox::question(this, tr("Delete Yarn"),
                                 tr("Delete “%1” from the library? Designs that use it keep their copy.").arg(QString::fromStdString(m_library[row].yarn.name)))
            != QMessageBox::Yes)
        return;
    m_saveSoon.stop();
    m_unsaved = -1;
    applyThreads(); // the design keeps what it uses
    run([file = m_library[row].file] { return deleteYarn(file); });
    m_library.removeAt(row);
    showList(row);
    showThreads();
}

void YarnDialog::showThreads()
{
    m_table->setRowCount(static_cast<int>(m_threads.size()));
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const Thread& thread = m_threads[static_cast<std::size_t>(row)];
        const YarnLink* link = m_set.linkOf(thread.color);
        QPixmap swatch(16, 16);
        swatch.fill(toQColor(thread.color));
        auto* color = new QTableWidgetItem(swatch, QString::fromStdString(toHex(thread.color)));
        auto* use = new QTableWidgetItem(thread.use);
        for (QTableWidgetItem* item : {color, use})
            item->setFlags(Qt::ItemIsEnabled);
        m_table->setItem(row, ColorColumn, color);
        m_table->setItem(row, UseColumn, use);
        auto* yarn = new QComboBox;
        yarn->setObjectName(u"threadYarn%1"_s.arg(row));
        yarn->setIconSize({48, 14});
        yarn->addItem(tr("no particular yarn"), QString());
        for (const LibraryYarn& entry : m_library)
            yarn->addItem(yarnPicture(entry.yarn, {48, 14}), QString::fromStdString(entry.yarn.name), QString::fromStdString(entry.yarn.id));
        for (const YarnSample& own : m_set.yarns) {
            if (yarn->findData(QString::fromStdString(own.id)) < 0)
                yarn->addItem(yarnPicture(own, {48, 14}), tr("%1 (only in this design)").arg(QString::fromStdString(own.name)), QString::fromStdString(own.id));
        }
        yarn->setCurrentIndex(link ? std::max(0, yarn->findData(QString::fromStdString(link->yarn))) : 0);
        auto* dyed = new QCheckBox;
        dyed->setObjectName(u"threadDyed%1"_s.arg(row));
        dyed->setToolTip(tr("The thread keeps its own colour and takes only the structure of the yarn"));
        dyed->setChecked(link && link->dyed);
        dyed->setEnabled(yarn->currentIndex() > 0);
        connect(yarn, &QComboBox::activated, this, [this, dyed](int index) {
            dyed->setEnabled(index > 0);
            applyThreads();
        });
        connect(dyed, &QCheckBox::toggled, this, &YarnDialog::applyThreads);
        m_table->setCellWidget(row, YarnColumn, yarn);
        m_table->setCellWidget(row, DyedColumn, dyed);
    }
}

void YarnDialog::applyThreads()
{
    const YarnSet before = m_set;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const auto* yarn = qobject_cast<QComboBox*>(m_table->cellWidget(row, YarnColumn));
        const auto* dyed = qobject_cast<QCheckBox*>(m_table->cellWidget(row, DyedColumn));
        const std::string id = yarn->currentData().toString().toStdString();
        // Not findYarn(): a yarn may have lost its last link a row before.
        const YarnSample* chosen = findYarn(id);
        m_set.link(m_threads[static_cast<std::size_t>(row)].color, chosen ? chosen : before.find(id), dyed->isChecked());
    }
}

} // namespace loom::ui
