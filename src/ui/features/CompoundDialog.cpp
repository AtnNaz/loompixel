#include "ui/features/CompoundDialog.h"

#include "textile/ClothView.h"
#include "textile/LiftPlanBuilder.h"
#include "ui/EngineText.h"
#include "ui/features/SectionView.h"
#include "ui/features/TextileWorkspace.h"
#include "ui/features/ThreadSystemsEdit.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

const QString kAbove = u"above"_s; ///< in place of the id of a weave; no preset is called so
const QString kBelow = u"below"_s;
constexpr int kSampleCells = 48;
constexpr int kPicturePixels = 288;

QComboBox* namedBox(const QString& name)
{
    auto* box = new QComboBox;
    box->setObjectName(name);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(14);
    return box;
}

QSpinBox* shiftBox(const QString& name)
{
    auto* box = new QSpinBox;
    box->setObjectName(name);
    box->setRange(-TextileData::kMaxShift, TextileData::kMaxShift);
    return box;
}

} // namespace

CompoundDialog::CompoundDialog(TextileWorkspace& workspace, CompoundWeave compound, QWidget* parent,
                               std::optional<std::vector<DesignWeave>> weaves)
    : QDialog(parent), m_workspace(workspace), m_data(workspace.data()), m_compound(std::move(compound)), m_name(new QLineEdit),
      m_table(new QTableWidget(m_data.warpSystems(), m_data.weftSystems())), m_crossing(new QLabel),
      m_weave(namedBox(u"crossingWeave"_s)), m_shiftEnds(shiftBox(u"crossingShiftEnds"_s)),
      m_shiftPicks(shiftBox(u"crossingShiftPicks"_s)), m_inverted(new QCheckBox(tr("Exchange the marks (black means warp down)"))),
      m_look(namedBox(u"compoundLook"_s)), m_picture(new QLabel), m_cut(namedBox(u"compoundCut"_s)), m_section(new SectionView),
      m_note(new QLabel)
{
    if (weaves)
        m_data.weaves = std::move(*weaves);
    setObjectName(u"compoundDialog"_s);
    setWindowTitle(tr("Compound Weave"));
    m_name->setObjectName(u"compoundName"_s);
    m_name->setMaxLength(static_cast<int>(TextileData::kMaxNameLength));
    m_name->setText(QString::fromStdString(m_compound.name));
    m_table->setObjectName(u"compoundTable"_s);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setMinimumHeight(110);
    for (int i = 0; i < m_data.warpSystems(); ++i)
        m_table->setVerticalHeaderItem(i, new QTableWidgetItem(systemLabel(m_data, true, i)));
    for (int i = 0; i < m_data.weftSystems(); ++i)
        m_table->setHorizontalHeaderItem(i, new QTableWidgetItem(systemLabel(m_data, false, i)));
    m_inverted->setObjectName(u"crossingInverted"_s);
    m_note->setObjectName(u"compoundNote"_s);
    m_note->setWordWrap(true);

    auto* explanation = new QLabel(tr("Every row is a warp system and every column a weft system. Choose a field to say how the two "
                                      "cross. All marks are seen from the face."));
    explanation->setWordWrap(true);
    auto* form = new QFormLayout;
    form->addRow(tr("Name:"), m_name);
    auto* controls = new QWidget;
    auto* left = new QVBoxLayout(controls);
    left->addLayout(form);
    left->addWidget(explanation);
    left->addWidget(m_table, 1);
    left->addWidget(createCrossing());
    if (m_data.warpSystems() > 1 && m_data.weftSystems() > 1)
        left->addWidget(createBuilder());

    m_look->addItem(tr("Face of the cloth"), static_cast<int>(PlanLook::Cloth));
    m_look->addItem(tr("Back of the cloth"), static_cast<int>(PlanLook::Back));
    m_look->addItem(tr("Lift plan (black: warp up)"), static_cast<int>(PlanLook::Lift));
    m_picture->setObjectName(u"compoundPicture"_s);
    m_picture->setFixedSize(kPicturePixels, kPicturePixels);
    m_picture->setAlignment(Qt::AlignCenter);
    m_cut->addItem(tr("Cut along the weft"), true);
    m_cut->addItem(tr("Cut along the warp"), false);
    auto* right = new QVBoxLayout;
    right->addWidget(m_look);
    right->addWidget(m_picture);
    right->addWidget(m_cut);
    right->addWidget(m_section, 1);
    right->addWidget(m_note);

    auto* scroll = new QScrollArea; // the dialog has to fit on a laptop
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(controls);
    scroll->setMinimumWidth(controls->minimumSizeHint().width() + 24);
    auto* columns = new QHBoxLayout;
    columns->addWidget(scroll, 1);
    columns->addLayout(right);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(columns, 1);
    layout->addWidget(buttons);
    resize(860, 640);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_name, &QLineEdit::textChanged, this, &CompoundDialog::refresh);
    connect(m_look, &QComboBox::currentIndexChanged, this, &CompoundDialog::refresh);
    connect(m_cut, &QComboBox::currentIndexChanged, this, &CompoundDialog::refresh);
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row, int column) {
        if (row < 0 || column < 0 || m_loading)
            return;
        m_warp = row;
        m_weft = column;
        showCrossing();
    });
    showTable();
    m_table->setCurrentCell(0, 0);
    showCrossing();
    refresh();
}

QWidget* CompoundDialog::createCrossing()
{
    auto* box = new QGroupBox(tr("Crossing"));
    fillWeaveBox(*m_weave, m_workspace, m_data);
    m_weave->insertItem(0, tr("Warp above all picks"), kAbove);
    m_weave->insertItem(1, tr("Warp below all picks"), kBelow);
    m_weave->insertSeparator(2);
    m_shiftEnds->setToolTip(tr("Moves the weave to the right, counted in the ends of this system"));
    m_shiftPicks->setToolTip(tr("Moves the weave down, counted in the picks of this system"));
    auto* form = new QFormLayout(box);
    form->addRow(m_crossing);
    form->addRow(tr("Weave:"), m_weave);
    form->addRow(tr("Shift by ends:"), m_shiftEnds);
    form->addRow(tr("Shift by picks:"), m_shiftPicks);
    form->addRow(m_inverted);
    connect(m_weave, &QComboBox::activated, this, &CompoundDialog::changeCrossing);
    connect(m_shiftEnds, &QSpinBox::valueChanged, this, &CompoundDialog::changeCrossing);
    connect(m_shiftPicks, &QSpinBox::valueChanged, this, &CompoundDialog::changeCrossing);
    connect(m_inverted, &QCheckBox::toggled, this, &CompoundDialog::changeCrossing);
    return box;
}

QWidget* CompoundDialog::createBuilder()
{
    auto* box = new QGroupBox(tr("Fill the table for a double cloth"));
    auto* form = new QFormLayout(box);
    const auto systems = [this](const QString& name, bool warp, int chosen) {
        QComboBox* list = namedBox(name);
        for (int i = 0; i < (warp ? m_data.warpSystems() : m_data.weftSystems()); ++i)
            list->addItem(systemLabel(m_data, warp, i));
        list->setCurrentIndex(chosen);
        return list;
    };
    const auto weaves = [this](const QString& name, const std::string& chosen) {
        QComboBox* list = namedBox(name);
        fillWeaveBox(*list, m_workspace, m_data);
        selectWeave(*list, chosen);
        return list;
    };
    const auto row = [form](const QString& label, std::initializer_list<QWidget*> widgets) {
        auto* line = new QHBoxLayout;
        for (QWidget* widget : widgets)
            line->addWidget(widget);
        form->addRow(label, line);
    };
    row(tr("Face:"), {systems(u"faceWarp"_s, true, 0), systems(u"faceWeft"_s, false, 0), weaves(u"faceWeave"_s, "plain")});
    row(tr("Back:"), {systems(u"backWarp"_s, true, 1), systems(u"backWeft"_s, false, 1), weaves(u"backWeave"_s, "plain")});
    auto* binding = namedBox(u"binding"_s);
    binding->addItem(tr("The layers stay apart"));
    binding->addItem(tr("Ends of the back over picks of the face"));
    binding->addItem(tr("Ends of the face under picks of the back"));
    binding->addItem(tr("Both"));
    row(tr("Binding:"), {binding, weaves(u"bindingWeave"_s, "sateen8")});
    row(tr("Shift of the binding:"), {shiftBox(u"bindingEnds"_s), shiftBox(u"bindingPicks"_s)});
    auto* fill = new QPushButton(tr("Fill the Table"));
    fill->setObjectName(u"compoundBuild"_s);
    form->addRow(fill);
    connect(fill, &QPushButton::clicked, this, &CompoundDialog::build);
    return box;
}

void CompoundDialog::build()
{
    const auto box = [this](const char* name) { return findChild<QComboBox*>(QLatin1StringView(name)); };
    DoubleCloth cloth;
    cloth.faceWarp = box("faceWarp")->currentIndex();
    cloth.faceWeft = box("faceWeft")->currentIndex();
    cloth.backWarp = box("backWarp")->currentIndex();
    cloth.backWeft = box("backWeft")->currentIndex();
    if (cloth.faceWarp == cloth.backWarp || cloth.faceWeft == cloth.backWeft) {
        m_note->setText(tr("The two layers need different warp and weft systems."));
        return;
    }
    cloth.faceWeave = chosenWeave(*box("faceWeave"), m_workspace, m_data);
    cloth.backWeave = chosenWeave(*box("backWeave"), m_workspace, m_data);
    const int binding = box("binding")->currentIndex();
    if (binding != 0) {
        const std::string weave = chosenWeave(*box("bindingWeave"), m_workspace, m_data);
        if (binding != 2)
            cloth.backEndsUp = weave;
        if (binding != 1)
            cloth.faceEndsDown = weave;
        cloth.stitchShiftEnds = findChild<QSpinBox*>(u"bindingEnds"_s)->value();
        cloth.stitchShiftPicks = findChild<QSpinBox*>(u"bindingPicks"_s)->value();
    }
    CompoundWeave next = doubleCloth(cloth, m_data.warpSystems(), m_data.weftSystems());
    m_compound.crossings = std::move(next.crossings);
    showTable();
    showCrossing();
    refresh();
}

void CompoundDialog::showTable()
{
    m_loading = true;
    for (int warp = 0; warp < m_compound.warps; ++warp) {
        for (int weft = 0; weft < m_compound.wefts; ++weft) {
            const Crossing& crossing = m_compound.at(warp, weft);
            auto* item = new QTableWidgetItem;
            if (crossing.kind != Crossing::Kind::Weave) {
                item->setText(crossing.kind == Crossing::Kind::WarpAbove ? tr("warp above") : tr("warp below"));
            } else {
                item->setText(engineText(m_data.weaveName(crossing.weave)));
                if (const Weave* weave = m_data.findWeave(crossing.weave))
                    item->setIcon(weaveIcon(crossing.inverted ? weave->inverted() : *weave, 16));
            }
            item->setToolTip(item->text());
            m_table->setItem(warp, weft, item);
        }
    }
    m_table->setCurrentCell(m_warp, m_weft);
    m_loading = false;
}

void CompoundDialog::showCrossing()
{
    const Crossing& crossing = m_compound.at(m_warp, m_weft);
    m_loading = true;
    m_crossing->setText(tr("%1 across %2").arg(systemLabel(m_data, true, m_warp), systemLabel(m_data, false, m_weft)));
    selectWeave(*m_weave, crossing.kind == Crossing::Kind::WarpAbove ? kAbove.toStdString()
                    : crossing.kind == Crossing::Kind::WarpBelow   ? kBelow.toStdString()
                                                                   : crossing.weave);
    const bool woven = crossing.kind == Crossing::Kind::Weave;
    m_shiftEnds->setValue(crossing.shiftEnds);
    m_shiftPicks->setValue(crossing.shiftPicks);
    m_inverted->setChecked(crossing.inverted);
    for (QWidget* widget : std::initializer_list<QWidget*>{m_shiftEnds, m_shiftPicks, m_inverted})
        widget->setEnabled(woven);
    m_loading = false;
}

void CompoundDialog::changeCrossing()
{
    if (m_loading)
        return;
    Crossing& crossing = m_compound.at(m_warp, m_weft);
    const QString key = m_weave->currentData().toString();
    if (key == kAbove || key == kBelow) {
        crossing = {};
        crossing.kind = key == kAbove ? Crossing::Kind::WarpAbove : Crossing::Kind::WarpBelow;
    } else {
        const std::string weave = chosenWeave(*m_weave, m_workspace, m_data);
        if (weave.empty())
            return;
        const bool isNew = crossing.kind != Crossing::Kind::Weave;
        crossing = {Crossing::Kind::Weave, weave, isNew ? 0 : m_shiftEnds->value(), isNew ? 0 : m_shiftPicks->value(),
                    !isNew && m_inverted->isChecked()};
    }
    showTable();
    showCrossing();
    refresh();
}

void CompoundDialog::refresh()
{
    m_compound.name = boundedName(m_name->text()).toStdString();
    const auto place = std::find_if(m_data.compounds.begin(), m_data.compounds.end(),
                                    [this](const CompoundWeave& item) { return item.id == m_compound.id; });
    CompoundWeave stored = m_compound;
    if (stored.name.empty())
        stored.name = "?";
    if (place == m_data.compounds.end())
        m_data.compounds.push_back(stored);
    else
        *place = stored;

    // A small piece of the cloth, woven with this weave only.
    TextileData sample = m_data;
    sample.assignments.clear();
    sample.groundWeave = m_compound.id;
    sample.endsPerPixel = 1;
    sample.picksPerPixel = 1;
    const std::optional<Weave> draft = m_data.draftOf(m_compound.id);
    m_ok->setEnabled(draft.has_value() && !m_compound.name.empty());
    if (!draft) {
        m_picture->setText(tr("These weaves cannot be combined:\ntogether they repeat too late."));
        m_section->setSection({});
        m_note->clear();
        return;
    }
    const Size design{std::max(kSampleCells, draft->ends() / static_cast<int>(sample.warpOrder.size())),
                      std::max(kSampleCells, draft->picks() / static_cast<int>(sample.weftOrder.size()))};
    const Result<WovenPlan> woven = buildLiftPlan(DocumentState::create(design, kTransparent), sample);
    if (!woven) {
        m_picture->setText(engineText(woven.error().message));
        return;
    }
    const LiftPlan& plan = woven.value().plan;
    QImage image(kPicturePixels, kPicturePixels, QImage::Format_RGBA8888);
    const auto look = static_cast<PlanLook>(m_look->currentData().toInt());
    auto* pixels = reinterpret_cast<Rgba8*>(image.bits());
    const Rect area{0, 0, kPicturePixels, kPicturePixels};
    if (look == PlanLook::Lift)
        PlanRenderer(plan, sample).render(look, {8, 1}, area, pixels, image.bytesPerLine() / 4);
    else
        ClothView(plan, sample).render(look == PlanLook::Back ? ClothSide::Back : ClothSide::Face, {8, 1}, area, pixels,
                                       image.bytesPerLine() / 4);
    m_picture->setPixmap(QPixmap::fromImage(image));
    const bool alongWeft = m_cut->currentData().toBool();
    const int round = static_cast<int>((alongWeft ? sample.warpOrder : sample.weftOrder).size());
    m_section->setSection(crossSection(plan, sample, alongWeft, 0, std::max(16, round * 8), 0));

    QString note = tr("The repeat has %1 ends and %2 picks.").arg(draft->ends()).arg(draft->picks());
    if (const Result<PlanFloats> floats = analyseLayeredFloats(plan, sample, {})) {
        const FloatAnalysis& summary = floats.value().summary;
        note += u' '
            + tr("Longest floats: warp %1 on the face, %2 on the back; weft %3 on the face, %4 on the back.")
                  .arg(summary.warpFace)
                  .arg(summary.warpBack)
                  .arg(summary.weftFace)
                  .arg(summary.weftBack);
        if (summary.looseEnds + summary.loosePicks > 0)
            note += u' ' + tr("Some threads are never bound.");
    }
    m_note->setText(note);
}

} // namespace loom::ui
