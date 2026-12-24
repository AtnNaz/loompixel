#include "ui/features/SimulationWindow.h"

#include "colorways/Colorway.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/ParamForm.h"
#include "ui/features/SimulationDesign.h"
#include "ui/features/SimulationExport.h"
#include "ui/features/SimulationLight.h"
#include "ui/features/SimulationView.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr int kRefreshDelay = 150; ///< ms; strokes that follow each other are drawn together
constexpr auto kSettingsKey = "simulation/last"_L1;

QJsonObject toJson(const ParamSet& values)
{
    QJsonObject object;
    for (const auto& [id, value] : values.values()) {
        const QString key = QString::fromStdString(id);
        if (const auto* b = std::get_if<bool>(&value))
            object.insert(key, *b);
        else if (const auto* i = std::get_if<std::int64_t>(&value))
            object.insert(key, static_cast<qint64>(*i));
        else if (const auto* d = std::get_if<double>(&value))
            object.insert(key, *d);
        else if (const auto* s = std::get_if<std::string>(&value))
            object.insert(key, QString::fromStdString(*s));
    }
    return object;
}

/// Defaults for whatever is missing or not valid.
ParamSet parametersFrom(const QJsonObject& object, const std::vector<ParamSpec>& specs)
{
    ParamSet values;
    for (const ParamSpec& spec : specs) {
        const QJsonValue value = object.value(QString::fromStdString(spec.id));
        if (value.isBool())
            values.set(spec.id, value.toBool());
        else if (value.isDouble() && spec.type == ParamType::Integer)
            values.set(spec.id, ParamValue{std::int64_t{value.toInteger()}});
        else if (value.isDouble())
            values.set(spec.id, value.toDouble());
        else if (value.isString())
            values.set(spec.id, value.toString().toStdString());
    }
    const Result<ParamSet> valid = validate(specs, values);
    return valid ? valid.value() : defaultParameters(specs);
}

QToolButton* textButton(const QString& text, const QString& hint, const QString& name)
{
    auto* button = new QToolButton;
    button->setText(text);
    button->setToolTip(hint);
    button->setObjectName(name);
    return button;
}

} // namespace

SimulationWindow::SimulationWindow(FeatureHost& host, DocumentSession& session)
    : QWidget(host.window(), Qt::Window)
    , m_host(host)
    , m_session(&session)
    , m_view(new SimulationView)
{
    setObjectName(u"simulationWindow"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Simulation – %1").arg(session.displayName()));
    m_settings.material = simulation::builtInMaterial("wool");
    loadSettings();

    auto* left = new QVBoxLayout;
    left->addWidget(createBar());
    left->addWidget(m_view, 1);
    left->addWidget(createStatus());
    auto* layout = new QHBoxLayout(this);
    layout->addLayout(left, 1);
    layout->addWidget(createControls());
    resize(1180, 760);

    m_refresh.setSingleShot(true);
    m_refresh.setInterval(kRefreshDelay);
    connect(&m_refresh, &QTimer::timeout, this, &SimulationWindow::showDesign);
    m_exportTimer.setInterval(100);
    connect(&m_exportTimer, &QTimer::timeout, this, &SimulationWindow::updateProgress);

    connect(&session, &DocumentSession::changed, this, &SimulationWindow::onDesignChanged);
    connect(&session, &DocumentSession::titleChanged, this, [this] {
        if (m_session)
            setWindowTitle(tr("Simulation – %1").arg(m_session->displayName()));
    });
    connect(&session, &QObject::destroyed, this, &QWidget::close);
    connect(m_view, &SimulationView::viewChanged, this, &SimulationWindow::updateZoom);
    connect(m_view, &SimulationView::progressChanged, this, &SimulationWindow::updateProgress);

    listColorways();
    listStructures();
    m_view->setSettings(m_settings);
    updateControls();
    showDesign();
}

SimulationWindow::~SimulationWindow()
{
    if (m_export)
        m_export->cancelled = true;
}

void SimulationWindow::closeEvent(QCloseEvent* event)
{
    storeSettings();
    QWidget::closeEvent(event);
}

// ----------------------------------------------------------------- building

QWidget* SimulationWindow::createBar()
{
    auto* bar = new QWidget;
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    const auto add = [this, row](const QString& text, const QString& hint, const QString& name, void (SimulationView::*action)()) {
        QToolButton* button = textButton(text, hint, name);
        connect(button, &QToolButton::clicked, m_view, action);
        row->addWidget(button);
    };
    add(u"−"_s, tr("Zoom out"), u"zoomOut"_s, &SimulationView::zoomOut);
    add(u"+"_s, tr("Zoom in"), u"zoomIn"_s, &SimulationView::zoomIn);
    add(tr("Fit"), tr("Show everything"), u"fit"_s, &SimulationView::fitToView);
    add(tr("Tufts"), tr("Zoom in to single tufts or yarns"), u"tufts"_s, &SimulationView::zoomToTufts);
    m_zoom = new QLabel;
    m_zoom->setObjectName(u"zoomText"_s);
    row->addWidget(m_zoom);
    row->addStretch();
    m_flat = textButton(tr("Show Flat Design"), tr("Switch between the simulation and the plain design to compare them"), u"showFlat"_s);
    m_flat->setCheckable(true);
    connect(m_flat, &QToolButton::toggled, m_view, &SimulationView::setFlat);
    row->addWidget(m_flat);
    return bar;
}

QWidget* SimulationWindow::createStatus()
{
    auto* status = new QWidget;
    auto* column = new QVBoxLayout(status);
    column->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    m_message = new QLabel;
    m_message->setObjectName(u"simulationMessage"_s);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setMaximumWidth(220);
    m_progress->setTextVisible(false);
    m_stopExport = new QPushButton(tr("Stop Export"));
    m_stopExport->setObjectName(u"stopExport"_s);
    m_stopExport->hide();
    connect(m_stopExport, &QPushButton::clicked, this, [this] {
        if (m_export)
            m_export->cancelled = true;
    });
    m_exportButton = new QPushButton(tr("Export Picture…"));
    m_exportButton->setObjectName(u"exportPicture"_s);
    connect(m_exportButton, &QPushButton::clicked, this, &SimulationWindow::exportPicture);
    row->addWidget(m_message, 1);
    row->addWidget(m_progress);
    row->addWidget(m_stopExport);
    row->addWidget(m_exportButton);
    column->addLayout(row);
    auto* note = new QLabel(tr("This is a visual simulation. It is not a physically accurate prediction of the product: "
                               "materials are visual settings, not measured data."));
    note->setObjectName(u"simulationNote"_s);
    note->setWordWrap(true);
    QFont small = note->font();
    small.setItalic(true);
    note->setFont(small);
    column->addWidget(note);
    return status;
}

QWidget* SimulationWindow::createControls()
{
    auto* content = new QWidget;
    auto* column = new QVBoxLayout(content);
    const auto group = [column](const QString& title) {
        auto* box = new QGroupBox(title);
        auto* layout = new QVBoxLayout(box);
        column->addWidget(box);
        return layout;
    };

    QVBoxLayout* design = group(tr("Design"));
    m_colors = new QComboBox;
    m_colors->setObjectName(u"simulationColors"_s);
    m_colors->setToolTip(tr("The colours of the design or of one of its colourways"));
    connect(m_colors, &QComboBox::currentIndexChanged, this, &SimulationWindow::showDesign);
    m_structure = new QComboBox;
    m_structure->setObjectName(u"simulationStructure"_s);
    m_structure->setToolTip(tr("A regular surface with the settings below, or what is really woven: with the lift plan, all thread systems and "
                               "the yarns of the Textile menu, or with the frames of the pile carpet"));
    connect(m_structure, &QComboBox::currentIndexChanged, this, [this] {
        updateControls();
        showDesign();
    });
    m_structureNote = new QLabel;
    m_structureNote->setObjectName(u"simulationStructureNote"_s);
    m_structureNote->setWordWrap(true);
    m_structureNote->hide();
    m_repeats = new QCheckBox(tr("Show repeats"));
    m_repeats->setObjectName(u"simulationRepeats"_s);
    m_repeats->setToolTip(tr("Repeats the design as set in the Rapport menu"));
    connect(m_repeats, &QCheckBox::toggled, this, &SimulationWindow::showDesign);
    m_live = new QCheckBox(tr("Follow changes of the design"));
    m_live->setObjectName(u"simulationLive"_s);
    m_live->setChecked(true);
    m_refreshNow = new QPushButton(tr("Update Now"));
    m_refreshNow->setObjectName(u"simulationUpdate"_s);
    m_refreshNow->setEnabled(false);
    connect(m_live, &QCheckBox::toggled, this, [this](bool on) {
        if (on && m_outdated)
            showDesign();
    });
    connect(m_refreshNow, &QPushButton::clicked, this, &SimulationWindow::showDesign);
    design->addWidget(m_colors);
    design->addWidget(m_structure);
    design->addWidget(m_structureNote);
    design->addWidget(m_repeats);
    design->addWidget(m_live);
    design->addWidget(m_refreshNow);

    QVBoxLayout* light = group(tr("Light"));
    m_dial = new LightDial;
    m_light = new ParamForm;
    m_light->setParameters(simulation::lightParameters(), simulation::toParameters(m_settings.light));
    m_dial->setDirection(m_settings.light.azimuth, m_settings.light.elevation);
    connect(m_light, &ParamForm::changed, this, &SimulationWindow::applyForms);
    connect(m_dial, &LightDial::changed, this, [this] {
        ParamSet values = m_light->values();
        values.set("azimuth", m_dial->azimuth());
        values.set("elevation", m_dial->elevation());
        m_light->setValues(values);
        applyForms();
    });
    light->addWidget(m_dial, 0, Qt::AlignHCenter);
    light->addWidget(m_light);

    m_construction = new ParamForm;
    m_construction->setParameters(simulation::constructionParameters(), simulation::constructionValues(m_settings),
                                  [this] {
                                      std::vector<Rgba8> colors;
                                      for (const PaletteEntry& entry : m_session->document().state().palette.entries)
                                          colors.push_back(entry.color);
                                      return colors;
                                  }());
    connect(m_construction, &ParamForm::changed, this, &SimulationWindow::applyForms);
    group(tr("Construction"))->addWidget(m_construction);

    QVBoxLayout* material = group(tr("Material"));
    m_material = new QComboBox;
    m_material->setObjectName(u"simulationMaterial"_s);
    m_material->setToolTip(tr("Visual presets chosen by eye, not measured data of these fibres"));
    connect(m_material, &QComboBox::currentIndexChanged, this, &SimulationWindow::chooseMaterial);
    auto* buttons = new QHBoxLayout;
    QToolButton* saveAs = textButton(tr("Save As…"), tr("Keep these settings under a new name for all designs"), u"saveMaterialAs"_s);
    m_saveMaterial = textButton(tr("Save"), tr("Replace this own material"), u"saveMaterial"_s);
    m_resetMaterial = textButton(tr("Reset"), tr("Undo the changes to this material"), u"resetMaterial"_s);
    m_deleteMaterial = textButton(tr("Delete"), tr("Delete this own material"), u"deleteMaterial"_s);
    connect(saveAs, &QToolButton::clicked, this, [this] { saveMaterial(true); });
    connect(m_saveMaterial, &QToolButton::clicked, this, [this] { saveMaterial(false); });
    connect(m_resetMaterial, &QToolButton::clicked, this, &SimulationWindow::chooseMaterial);
    connect(m_deleteMaterial, &QToolButton::clicked, this, &SimulationWindow::deleteMaterial);
    for (QToolButton* button : {saveAs, m_saveMaterial, m_resetMaterial, m_deleteMaterial})
        buttons->addWidget(button);
    buttons->addStretch();
    m_materialForm = new ParamForm;
    m_materialForm->setParameters(simulation::materialParameters(), simulation::toParameters(m_settings.material));
    connect(m_materialForm, &ParamForm::changed, this, &SimulationWindow::applyForms);
    material->addWidget(m_material);
    material->addLayout(buttons);
    material->addWidget(m_materialForm);
    if (!m_materials.problems().isEmpty()) {
        auto* problems = new QLabel(tr("%n material file(s) could not be read.", nullptr, static_cast<int>(m_materials.problems().size())));
        problems->setObjectName(u"materialProblems"_s);
        problems->setWordWrap(true);
        problems->setToolTip(m_materials.problems().join(u'\n').toHtmlEscaped());
        material->addWidget(problems);
    }
    listMaterials(m_settings.material.id);
    column->addStretch();

    auto* scroll = new QScrollArea;
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(content->sizeHint().width() + 24);
    return scroll;
}

// ------------------------------------------------------------------- design

void SimulationWindow::listColorways()
{
    if (!m_session)
        return;
    const QVariant current = m_colors->currentData();
    const QSignalBlocker blocker(m_colors);
    m_colors->clear();
    m_colors->addItem(tr("Colours of the design"), qulonglong{0});
    for (const Colorway& colorway : m_session->document().state().colorways)
        m_colors->addItem(tr("Colourway: %1").arg(QString::fromStdString(colorway.name).simplified()), qulonglong{colorway.id});
    m_colors->setCurrentIndex(std::max(0, m_colors->findData(current)));
}

SimulatedAs SimulationWindow::chosenStructure() const { return static_cast<SimulatedAs>(m_structure->currentData().toInt()); }

bool SimulationWindow::listStructures()
{
    if (!m_session)
        return false;
    const DocumentState& state = m_session->document().state();
    const SimulatedAs before = m_structure->count() > 0 ? chosenStructure() : SimulatedAs::Settings;
    bool isLost = false;
    {
        const QSignalBlocker blocker(m_structure);
        m_structure->clear();
        QString problem;
        const auto offer = [&](SimulatedAs as, const QString& name) {
            std::string why;
            if (SimulationDesign::isPossible(state, as, &why))
                m_structure->addItem(name, static_cast<int>(as));
            else if (as == before)
                problem = engineText(why);
        };
        offer(SimulatedAs::Settings, tr("Regular surface (settings below)"));
        offer(SimulatedAs::ClothFace, tr("As woven: face of the cloth"));
        offer(SimulatedAs::ClothBack, tr("As woven: back of the cloth"));
        offer(SimulatedAs::CarpetUpper, tr("As woven: pile carpet with frames"));
        offer(SimulatedAs::CarpetLower, tr("As woven: lower carpet (mirrored)"));
        const int index = m_structure->findData(static_cast<int>(before));
        isLost = index < 0;
        m_structure->setCurrentIndex(std::max(0, index));
        m_structureNote->setText(problem);
        m_structureNote->setVisible(!problem.isEmpty());
    }
    updateControls();
    return isLost;
}

void SimulationWindow::onDesignChanged(const DocumentChange& change)
{
    if (change.colorways)
        listColorways();
    const bool isLost = (change.extensions || change.canvasSize) && listStructures();
    // Weaves, yarns and frames count only if they are shown.
    const bool data = isLost || (change.extensions && chosenStructure() != SimulatedAs::Settings);
    if (change.pixels.isEmpty() && !change.canvasSize && !change.layers && !change.properties && !change.colorways && !change.rapport && !data)
        return;
    const bool more = data || change.canvasSize || change.properties || change.colorways || change.rapport;
    if (!m_outdated)
        m_changed = change.pixels;
    else if (m_changed)
        m_changed = m_changed->united(change.pixels);
    if (more)
        m_changed.reset();
    m_outdated = true;
    if (!m_live->isChecked()) {
        m_refreshNow->setEnabled(true);
        updateProgress();
    } else if (!m_refresh.isActive()) {
        m_refresh.start();
    }
}

void SimulationWindow::showDesign()
{
    if (!m_session)
        return;
    m_refresh.stop();
    const DocumentState& state = m_session->document().state();
    std::vector<ColorMapping> mappings;
    if (const Colorway* colorway = findColorway(state, m_colors->currentData().toULongLong()))
        mappings = colorway->mappings;
    // Nothing but these pixels is different, unless a control was used.
    const std::optional<Rect> changed = m_outdated ? m_changed : std::nullopt;
    const bool onlyPixels = changed && sender() != m_colors && sender() != m_repeats && sender() != m_structure
        && chosenStructure() == SimulatedAs::Settings;
    m_outdated = false;
    m_changed.reset();
    m_refreshNow->setEnabled(false);
    m_exportResult.clear(); // was about the picture before
    m_view->setDesign(std::make_shared<const SimulationDesign>(m_session->document().snapshot(), m_repeats->isChecked(), std::move(mappings),
                                                               chosenStructure()),
                      onlyPixels ? changed : std::nullopt);
    updateProgress();
}

// ---------------------------------------------------------------- materials

void SimulationWindow::listMaterials(const std::string& current)
{
    const QSignalBlocker blocker(m_material);
    m_material->clear();
    for (const simulation::Material& material : simulation::builtInMaterials())
        m_material->addItem(tr("%1 (visual preset)").arg(engineText(material.name)), QString::fromStdString(material.id));
    if (!m_materials.materials().empty())
        m_material->insertSeparator(m_material->count());
    for (const simulation::Material& material : m_materials.materials())
        m_material->addItem(QString::fromStdString(material.name), QString::fromStdString(material.id));
    m_material->setCurrentIndex(std::max(0, m_material->findData(QString::fromStdString(current))));
}

void SimulationWindow::chooseMaterial()
{
    const simulation::Material* material = m_materials.find(m_material->currentData().toString().toStdString());
    if (!material)
        return;
    m_materialForm->setValues(simulation::toParameters(*material));
    applyForms();
}

void SimulationWindow::saveMaterial(bool asNew)
{
    simulation::Material material = m_settings.material;
    if (asNew) {
        bool accepted = false;
        const QString suggestion = tr("My %1").arg(m_materials.find(material.id) ? engineText(material.name) : tr("material"));
        const QString name = SimulationMaterials::cleanName(
            QInputDialog::getText(this, tr("Save Material"), tr("Name:"), QLineEdit::Normal, suggestion, &accepted));
        if (!accepted || name.isEmpty())
            return;
        material.name = name.toStdString();
        const Result<std::string> id = m_materials.add(material);
        if (!id) {
            m_host.showError(tr("The material could not be saved."), engineText(id.error().message));
            return;
        }
        material.id = id.value();
    } else if (const Status saved = m_materials.replace(material); !saved) {
        m_host.showError(tr("The material could not be saved."), engineText(saved.error().message));
        return;
    }
    listMaterials(material.id);
    applyForms();
}

void SimulationWindow::deleteMaterial()
{
    const simulation::Material* material = m_materials.find(m_settings.material.id);
    if (!material
        || QMessageBox::question(this, tr("Delete Material"),
                                 tr("Delete the material “%1”? This cannot be undone.").arg(QString::fromStdString(material->name)))
            != QMessageBox::Yes)
        return;
    if (const Status removed = m_materials.remove(material->id); !removed) {
        m_host.showError(tr("The material could not be deleted."), engineText(removed.error().message));
        return;
    }
    listMaterials({});
    chooseMaterial();
}

// ----------------------------------------------------------------- settings

void SimulationWindow::applyForms()
{
    simulation::applyConstruction(m_construction->values(), m_settings);
    m_settings.light = simulation::lightFrom(m_light->values());
    m_dial->setDirection(m_settings.light.azimuth, m_settings.light.elevation);
    const std::string id = m_material->currentData().toString().toStdString();
    const simulation::Material* chosen = m_materials.find(id);
    if (Result<simulation::Material> material = simulation::materialFrom(m_materialForm->values(), id, chosen ? chosen->name : id))
        m_settings.material = std::move(material).value();
    updateControls();
    m_view->setSettings(m_settings);
}

void SimulationWindow::updateControls()
{
    const SimulatedAs as = m_structure->count() > 0 ? chosenStructure() : SimulatedAs::Settings;
    const bool regular = as == SimulatedAs::Settings;
    const bool flat = regular ? m_settings.construction == simulation::Construction::FlatWeave : as == SimulatedAs::ClothFace || as == SimulatedAs::ClothBack;
    const auto enable = [](QWidget* form, const char* id, bool on) {
        if (auto* field = form->findChild<QWidget*>(QLatin1StringView(id)))
            field->setEnabled(on);
    };
    enable(m_construction, "construction", regular);
    enable(m_construction, "density", regular);
    enable(m_construction, "weave", regular && flat);
    enable(m_construction, "warpFollowsDesign", regular && flat);
    enable(m_construction, "warpColor", regular && flat && !m_settings.warpFollowsDesign);
    enable(m_construction, "pileDirection", !flat);
    for (const char* id : {"pileHeight", "lean", "unevenness"})
        enable(m_materialForm, id, !flat);

    const simulation::Material* saved = m_materials.find(m_settings.material.id);
    const bool own = saved && m_settings.material.id != simulation::builtInMaterial(m_settings.material.id).id;
    const bool changed = !saved || !(*saved == m_settings.material);
    m_saveMaterial->setEnabled(own && changed);
    m_resetMaterial->setEnabled(changed);
    m_deleteMaterial->setEnabled(own);
}

void SimulationWindow::loadSettings()
{
    const QByteArray stored = QSettings().value(kSettingsKey).toByteArray();
    const QJsonObject object = QJsonDocument::fromJson(stored).object();
    if (object.isEmpty())
        return;
    simulation::applyConstruction(parametersFrom(object.value("construction"_L1).toObject(), simulation::constructionParameters()), m_settings);
    m_settings.light = simulation::lightFrom(parametersFrom(object.value("light"_L1).toObject(), simulation::lightParameters()));
    const std::string id = object.value("material"_L1).toString().toStdString();
    const simulation::Material* material = m_materials.find(id);
    if (!material)
        return; // deleted since
    m_settings.material = *material;
    const ParamSet values = parametersFrom(object.value("parameters"_L1).toObject(), simulation::materialParameters());
    if (Result<simulation::Material> edited = simulation::materialFrom(values, material->id, material->name))
        m_settings.material = std::move(edited).value();
}

void SimulationWindow::storeSettings() const
{
    const QJsonObject object{{u"construction"_s, toJson(simulation::constructionValues(m_settings))},
                             {u"light"_s, toJson(simulation::toParameters(m_settings.light))},
                             {u"material"_s, QString::fromStdString(m_settings.material.id)},
                             {u"parameters"_s, toJson(simulation::toParameters(m_settings.material))}};
    QSettings().setValue(kSettingsKey, QJsonDocument(object).toJson(QJsonDocument::Compact));
}

// ------------------------------------------------------------------- status

void SimulationWindow::updateZoom()
{
    const double tuft = m_view->tuftPixels();
    m_zoom->setText(tr("%L1 pixels per mm, %L2 per tuft").arg(m_view->scale(), 0, 'g', 3).arg(tuft, 0, 'f', tuft < 10.0 ? 1 : 0)
                    + (m_view->showsTufts() ? QString() : u" – "_s + tr("zoom in to see tufts")));
    updateProgress();
}

void SimulationWindow::updateProgress()
{
    if (m_export) {
        m_message->setText(tr("Exporting the picture…"));
        m_progress->setValue(m_export->permille);
        m_progress->show();
        return;
    }
    m_progress->setVisible(m_view->isDrawing());
    m_progress->setValue(static_cast<int>(m_view->completeness() * 1000.0));
    if (m_view->isDrawing())
        m_message->setText(tr("Drawing…"));
    else if (!m_view->failure().isEmpty())
        m_message->setText(m_view->failure());
    else if (m_outdated && !m_live->isChecked())
        m_message->setText(tr("The design has changed since."));
    else if (!m_exportResult.isEmpty())
        m_message->setText(m_exportResult);
    else if (const std::uint64_t missing = m_view->design() ? m_view->design()->missingTufts() : 0; missing > 0)
        m_message->setText(tr("%L1 tufts are left out because no frame has their yarn there. See “Pile Carpet with Frames”.").arg(missing));
    else
        m_message->setText(tr("Drag to move, turn the wheel to zoom."));
}

void SimulationWindow::exportPicture()
{
    if (m_export || !m_session || !m_view->outline())
        return;
    const QPointer<SimulationWindow> self(this);
    const QString name = QFileInfo(m_session->displayName()).completeBaseName() + tr(" simulation") + ".png"_L1;
    SimulationExportDialog dialog(m_view->outline(), m_view->visiblePicture(), m_view->scale(), QDir(m_host.lastDirectory()).filePath(name), this);
    const int answer = dialog.exec();
    if (!self || answer != QDialog::Accepted)
        return;
    SimulationExport request = dialog.request();
    request.design = m_view->design();
    request.settings = m_view->settings();
    m_host.rememberDirectory(request.path);

    const auto state = m_export = std::make_shared<ExportState>();
    m_exportResult.clear();
    m_exportButton->setEnabled(false);
    m_stopExport->show();
    m_exportTimer.start();
    updateProgress();
    OperationContext context;
    context.cancelled = [state] { return state->cancelled.load(); };
    context.progress = [state](double fraction) { state->permille = static_cast<int>(fraction * 1000.0); };
    m_host.fileTasks().runTask(
        tr("Exporting the simulation"), this,
        [request, context, state]() -> Status {
            Status result = exportSimulation(request, context);
            // Stopping on request is not a failure that belongs in the log.
            return !result && state->cancelled ? okStatus() : result;
        },
        [this, state, path = request.path](const Status& status) {
            m_export.reset();
            m_exportTimer.stop();
            m_exportButton->setEnabled(true);
            m_stopExport->hide();
            if (status && state->cancelled && state->permille < 1000)
                m_exportResult = tr("The export was stopped.");
            else if (status)
                m_exportResult = tr("Exported %1.").arg(QFileInfo(path).fileName());
            updateProgress();
            if (!status)
                m_host.showError(tr("The simulation could not be exported."), engineText(status.error().message));
        });
}

} // namespace loom::ui
