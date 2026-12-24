#include "ui/features/TextileWorkspace.h"

#include "application/Background.h"
#include "textile/TextileJson.h"
#include "textile/WeaveTools.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/GeneratedNames.h"

#include <QRegularExpression>
#include <QLocale>
#include <QComboBox>
#include <QPainter>
#include <QPixmap>
#include <QSignalBlocker>
#include <QUuid>

#include <algorithm>
#include <optional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr QLatin1StringView kLibraryPrefix{"library:"};

} // namespace

TextileWorkspace::TextileWorkspace(FeatureHost& host, QObject* parent) : QObject(parent), m_host(host), m_task(this)
{
    m_files.setMaxThreadCount(1);
    host.onSessionChanged(this, [this](DocumentSession* session) {
        m_task.cancel();
        m_job.reset();
        m_attempt.reset();
        m_session = session;
        load();
        Q_EMIT jobChanged();
    });
    host.onDocumentChanged(this, [this](DocumentSession& session, const DocumentChange& change) {
        // Without data of its own, a design gets densities from its properties.
        if (change.extensions || (change.properties && !session.document().state().extensions.contains(kTextileExtension)))
            load();
        if (change.history)
            Q_EMIT jobChanged();
    });
    loadLibrary();
}

void TextileWorkspace::load()
{
    m_data = {};
    m_problem.clear();
    if (m_session) {
        Result<TextileData> data = textileDataOf(m_session->document().state());
        if (data)
            m_data = std::move(data).value();
        else
            m_problem = engineText(data.error().message);
    }
    Q_EMIT dataChanged();
}

bool TextileWorkspace::change(const std::string& undoName, const Edit& edit)
{
    if (!isUsable())
        return false;
    TextileData next = m_data;
    edit(next);
    if (next == m_data)
        return true;
    if (m_session->isBusy()) {
        // The running operation would lose its result.
        m_host.showStatus(tr("Wait until the running operation has finished."));
        Q_EMIT dataChanged();
        return false;
    }
    if (const Status valid = checkTextileData(next); !valid) {
        m_host.showStatus(engineText(valid.error().message));
        Q_EMIT dataChanged();
        return false;
    }
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction(); // an open stroke blocks every change
    DocumentState state = m_session->document().snapshot();
    state.extensions[kTextileExtension] = writeTextileData(next);
    if (m_session->document().apply(std::move(state), undoName))
        return true;
    Q_EMIT dataChanged();
    return false;
}

void TextileWorkspace::reset()
{
    if (!m_session || m_session->isBusy())
        return;
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    DocumentState state = m_session->document().snapshot();
    state.extensions.erase(kTextileExtension);
    m_session->document().apply(std::move(state), "Reset Weaving Data");
}

// ------------------------------------------------------------------- library

template <typename Work, typename Done>
void TextileWorkspace::inBackground(Work work, Done done)
{
    runInBackground(&m_files, this, std::move(work), std::move(done));
}

void TextileWorkspace::loadLibrary()
{
    struct Content {
        QList<LibraryWeave> weaves;
        QList<LibraryMachine> machines;
        QList<LibraryHarness> harnesses;
    };
    inBackground([]() -> Content { return {loadWeaves(), loadMachines(), loadHarnesses()}; }, [this](const Content& content) {
        m_weaves = content.weaves;
        m_machines = content.machines;
        m_harnesses = content.harnesses;
        Q_EMIT libraryChanged();
    });
}

void TextileWorkspace::runLibraryTask(std::function<Status()> work, const QString& failure)
{
    inBackground(std::move(work), [this, failure](const Status& status) {
        if (!status)
            m_host.showError(failure, engineText(status.error().message));
        loadLibrary();
    });
}

void TextileWorkspace::saveWeave(const LibraryWeave& weave)
{
    runLibraryTask([weave] { return loom::saveWeave(weave); }, tr("“%1” could not be saved.").arg(weave.name));
}

void TextileWorkspace::deleteWeave(const QString& file)
{
    runLibraryTask([file] { return loom::deleteWeave(file); }, tr("The weave could not be deleted."));
}

void TextileWorkspace::saveMachine(const LibraryMachine& machine)
{
    runLibraryTask([machine] { return loom::saveMachine(machine); },
                   tr("“%1” could not be saved.").arg(QString::fromStdString(machine.profile.name)));
}

void TextileWorkspace::deleteMachine(const QString& file)
{
    runLibraryTask([file] { return loom::deleteMachine(file); }, tr("The machine profile could not be deleted."));
}

void TextileWorkspace::saveHarness(const LibraryHarness& harness)
{
    runLibraryTask([harness] { return loom::saveHarness(harness); },
                   tr("“%1” could not be saved.").arg(QString::fromStdString(harness.plan.name)));
}

void TextileWorkspace::deleteHarness(const QString& file)
{
    runLibraryTask([file] { return loom::deleteHarness(file); }, tr("The harness plan could not be deleted."));
}

// ----------------------------------------------------------------------- plan

void TextileWorkspace::prepare()
{
    if (!isUsable())
        return;
    m_attempt = m_session->document().stateId();
    m_task.start<JobPtr>(
        [design = m_session->document().snapshot(), data = m_data](const OperationContext& context) -> Result<JobPtr> {
            Result<JacquardJob> job = prepareJacquard(design, data, context);
            if (!job)
                return job.error();
            return JobPtr(std::make_shared<const JacquardJob>(std::move(job).value()));
        },
        [this](Result<JobPtr> job) {
            if (job) {
                m_job = std::move(job).value();
            } else {
                m_job.reset();
                m_host.showError(tr("The lift plan could not be calculated."), engineText(job.error().message));
            }
            Q_EMIT jobChanged();
        });
    Q_EMIT jobChanged();
}

bool TextileWorkspace::isJobCurrent() const
{
    return m_job && !isPreparing() && m_session && m_session->document().stateId() == m_attempt;
}

bool TextileWorkspace::canRefresh() const { return isUsable() && m_session->document().stateId() != m_attempt; }

void TextileWorkspace::showOnCanvas(const Rect& threads)
{
    CanvasViewport* viewport = m_host.currentViewport();
    if (!viewport || !m_job)
        return;
    const double ends = m_job->data.threadsPerPixelX();
    const double picks = m_job->data.threadsPerPixelY();
    viewport->centreOn({(threads.x + threads.width / 2.0) / ends, (threads.y + threads.height / 2.0) / picks});
}

// ------------------------------------------------------------------- helpers

QIcon weaveIcon(const Weave& weave, int side)
{
    // Whole pixels per thread; large repeats show their first corner only.
    const int cell = std::max(2, side / std::max(8, std::max(weave.ends(), weave.picks())));
    QPixmap pixmap(side, side);
    pixmap.fill(Qt::white);
    QPainter painter(&pixmap);
    for (int pick = 0; pick * cell < side; ++pick) {
        for (int end = 0; end * cell < side; ++end) {
            if (weave.isWarpUp(end, pick))
                painter.fillRect(end * cell, pick * cell, cell, cell, Qt::black);
        }
    }
    painter.setPen(Qt::gray);
    painter.drawRect(0, 0, side - 1, side - 1);
    return pixmap;
}

void fillWeaveBox(QComboBox& box, const TextileWorkspace& workspace, const TextileData& data)
{
    const QSignalBlocker blocker(&box);
    box.clear();
    for (const DesignWeave& item : data.weaves)
        box.addItem(weaveIcon(item.weave, 16), QString::fromStdString(item.name), QString::fromStdString(item.id));
    if (box.count() > 0)
        box.insertSeparator(box.count());
    for (const WeavePreset& item : weavePresets())
        box.addItem(weaveIcon(item.weave, 16), engineText(item.label), QString::fromStdString(item.id));
    if (!workspace.libraryWeaves().isEmpty())
        box.insertSeparator(box.count());
    for (const LibraryWeave& item : workspace.libraryWeaves())
        box.addItem(weaveIcon(item.weave, 16), TextileWorkspace::tr("%1 (library)").arg(item.name),
                    QString(kLibraryPrefix + item.file));
}

void fillWeaveBox(QComboBox& box, const TextileWorkspace& workspace)
{
    const TextileData& data = workspace.data();
    fillWeaveBox(box, workspace, data);
    const QSignalBlocker blocker(&box);
    int place = 0;
    for (const CompoundWeave& item : data.compounds) {
        const std::optional<Weave> draft = data.draftOf(item.id);
        box.insertItem(place++, draft ? weaveIcon(*draft, 16) : QIcon(), QString::fromStdString(item.name),
                       QString::fromStdString(item.id));
    }
    if (place > 0)
        box.insertSeparator(place);
}

void selectWeave(QComboBox& box, const std::string& id)
{
    const QSignalBlocker blocker(&box);
    box.setCurrentIndex(box.findData(QString::fromStdString(id)));
}

std::string chosenWeave(const QComboBox& box, const TextileWorkspace& workspace, TextileData& data)
{
    const QString key = box.currentData().toString();
    if (!key.startsWith(kLibraryPrefix))
        return key.toStdString();
    const QString file = key.sliced(kLibraryPrefix.size());
    const QList<LibraryWeave>& library = workspace.libraryWeaves();
    const auto entry = std::find_if(library.begin(), library.end(), [&](const LibraryWeave& item) { return item.file == file; });
    if (entry == library.end())
        return {};
    const std::string name = entry->name.toStdString();
    for (const DesignWeave& item : data.weaves) {
        if (item.name == name && item.weave == entry->weave)
            return item.id;
    }
    data.weaves.push_back({newWeaveId().toStdString(), name, entry->weave});
    return data.weaves.back().id;
}

QString boundedName(const QString& text)
{
    QString name = text.simplified();
    while (name.toUtf8().size() > static_cast<qsizetype>(TextileData::kMaxNameLength))
        name.chop(name.back().isLowSurrogate() ? 2 : 1);
    return name;
}

QString findingText(const Finding& finding, const Palette* palette)
{
    std::vector<std::string> values = finding.values;
    // The engine writes numbers with a point.
    static const QRegularExpression number(u"^-?\\d+\\.\\d+$"_s);
    for (std::string& value : values) {
        if (QString text = QString::fromStdString(value); number.match(text).hasMatch())
            value = text.replace(u'.', QLocale().decimalPoint()).toStdString();
        else if (const std::optional<Rgba8> color = palette && value.starts_with('#') ? colorFromHex(value) : std::nullopt)
            value = colorLabel(*palette, *color).toStdString();
    }
    return QString::fromStdString(describe({finding.severity, engineText(finding.text).toStdString(), values, finding.place}));
}

std::string weaveIdFor(const Weave& draft, TextileData& data, const QString& name)
{
    for (const DesignWeave& item : data.weaves) {
        if (item.weave == draft)
            return item.id;
    }
    for (const WeavePreset& item : weavePresets()) {
        if (item.weave == draft)
            return item.id;
    }
    data.weaves.push_back({newWeaveId().toStdString(), boundedName(name).toStdString(), draft});
    return data.weaves.back().id;
}

QString newWeaveId() { return u"own-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces); }

} // namespace loom::ui
