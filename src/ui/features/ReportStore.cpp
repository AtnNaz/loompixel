#include "ui/features/ReportStore.h"

#include "application/DocumentSession.h"
#include "reports/ReportOutput.h"
#include "reports/ReportWorkbook.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFuture>
#include <QLocale>
#include <QPointer>
#include <QSettings>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;
using reports::ReportTemplate;
using reports::StoredTemplate;

const QString kLastUsed = u"reports/template"_s;

QString askForPath(FeatureHost& host, QWidget* parent, const ReportSource& source, const QString& title, const QString& suffix,
                   const QString& filter)
{
    QString base = QFileInfo(source.info.fileName).completeBaseName();
    if (base.isEmpty())
        base = u"report"_s;
    QString path = QFileDialog::getSaveFileName(parent, title, host.lastDirectory() + u'/' + base + suffix, filter);
    if (path.isEmpty())
        return {};
    if (QFileInfo(path).suffix().isEmpty())
        path += suffix;
    host.rememberDirectory(path);
    return path;
}

void write(FeatureHost& host, const QString& path, std::function<Status()> work, std::function<void(const QString&)> done)
{
    const QString name = QFileInfo(path).fileName();
    host.fileTasks().runTask(ReportStore::tr("Exporting %1").arg(name), host.window(), std::move(work),
                             [&host, path, name, done = std::move(done)](const Status& status) {
                                 if (!status) {
                                     host.showError(ReportStore::tr("“%1” could not be written.").arg(name),
                                                    engineText(status.error().message));
                                     return;
                                 }
                                 host.showStatus(ReportStore::tr("Exported %1").arg(name));
                                 if (done)
                                     done(path);
                             });
}

} // namespace

// -------------------------------------------------------------- ReportStore

ReportStore::ReportStore(FeatureHost& host, QObject* parent) : QObject(parent), m_host(host) { m_pool.setMaxThreadCount(1); }

ReportStore::~ReportStore() { m_pool.waitForDone(); }

void ReportStore::run(QObject* context, std::function<Status()> work, std::function<void()> done, const QString& problem)
{
    QtConcurrent::run(&m_pool, std::move(work)).then(this, [this, context = QPointer<QObject>(context), done = std::move(done), problem](Status status) {
        if (!status)
            m_host.showError(problem, engineText(status.error().message));
        else if (context && done)
            done();
    });
}

void ReportStore::load(QObject* context, std::function<void()> ready)
{
    if (m_loaded)
        return ready();
    const auto loaded = std::make_shared<QList<StoredTemplate>>();
    run(
        this,
        [loaded] {
            *loaded = reports::loadTemplates(reports::templateDirectory());
            return okStatus();
        },
        [this, loaded, context = QPointer<QObject>(context), ready = std::move(ready)] {
            if (!m_loaded)
                m_templates = *loaded;
            m_loaded = true;
            if (context)
                ready();
        },
        tr("The report templates could not be read."));
}

int ReportStore::add(ReportTemplate report)
{
    report.name = reports::freeTemplateName(m_templates, report.name.simplified().isEmpty() ? tr("New template") : report.name.simplified());
    m_templates.append({reports::newTemplateFile(reports::templateDirectory()), std::move(report)});
    const int index = static_cast<int>(m_templates.size()) - 1;
    save(index);
    return index;
}

void ReportStore::update(int index, ReportTemplate report)
{
    if (!m_templates[index].builtIn())
        m_templates[index].report = std::move(report);
}

void ReportStore::save(int index)
{
    if (m_templates[index].builtIn())
        return;
    run(
        this,
        [stored = m_templates[index]]() mutable { return reports::saveTemplate(stored, reports::templateDirectory()); }, {},
        tr("The report template “%1” could not be saved.").arg(m_templates[index].report.name));
}

void ReportStore::remove(int index)
{
    if (m_templates[index].builtIn())
        return;
    const StoredTemplate stored = m_templates.takeAt(index);
    run(
        this, [stored] { return reports::removeTemplate(stored); }, {},
        tr("The report template “%1” could not be deleted.").arg(stored.report.name));
}

void ReportStore::importFile(const QString& path, QObject* context, std::function<void(int)> done)
{
    const auto report = std::make_shared<ReportTemplate>();
    run(
        this,
        [path, report]() -> Status {
            Result<ReportTemplate> read = reports::readTemplateFile(path);
            if (!read)
                return read.error();
            *report = std::move(read).value();
            return okStatus();
        },
        [this, report, context = QPointer<QObject>(context), done = std::move(done)] {
            const int index = add(std::move(*report));
            if (context)
                done(index);
        },
        tr("“%1” could not be imported.").arg(QFileInfo(path).fileName()));
}

void ReportStore::exportFile(int index, const QString& path)
{
    const QString name = QFileInfo(path).fileName();
    run(
        this, [report = m_templates[index].report, path] { return reports::writeTemplateFile(reports::normalized(report), path); },
        [this, name] { m_host.showStatus(tr("Exported %1").arg(name)); }, tr("“%1” could not be written.").arg(name));
}

QString ReportStore::idOf(int index) const
{
    const StoredTemplate& stored = m_templates[index];
    // Built-in templates come first, and their names depend on the language.
    return stored.builtIn() ? u"builtin:%1"_s.arg(index) : QFileInfo(stored.file).fileName();
}

int ReportStore::lastUsed() const
{
    const QString id = QSettings().value(kLastUsed).toString();
    for (int i = 0; i < static_cast<int>(m_templates.size()); ++i) {
        if (idOf(i) == id)
            return i;
    }
    return 0;
}

void ReportStore::setLastUsed(int index) { QSettings().setValue(kLastUsed, idOf(index)); }

// ------------------------------------------------------------------- output

ReportSource ReportSource::of(const DocumentSession& session)
{
    ReportSource source;
    source.state = session.document().snapshot();
    source.info = {session.displayName(), QCoreApplication::applicationName() + u' ' + QCoreApplication::applicationVersion(),
                   QDateTime::currentDateTime(), QLocale()};
    return source;
}

Result<reports::ReportContentPtr> ReportSource::collect() const
{
    return content ? Result<reports::ReportContentPtr>(content) : reports::collectContent(state, info);
}

void askForReportPdf(FeatureHost& host, QWidget* parent, ReportSource source, ReportTemplate report,
                     std::function<void(const QString&)> done)
{
    const QString path = askForPath(host, parent, source, ReportStore::tr("Export “%1” as PDF").arg(report.name), u".pdf"_s,
                                    ReportStore::tr("PDF document (*.pdf)"));
    if (path.isEmpty())
        return;
    write(
        host, path,
        [source = std::move(source), report = std::move(report), path]() -> Status {
            const Result<reports::ReportContentPtr> content = source.collect();
            if (!content)
                return content.error();
            const Result<reports::ReportDocument> document = reports::layoutReport(report, content.value());
            return document ? reports::exportPdf(document.value(), path) : Status(document.error());
        },
        std::move(done));
}

void askForReportWorkbook(FeatureHost& host, QWidget* parent, ReportSource source, std::function<void(const QString&)> done)
{
    const QString path = askForPath(host, parent, source, ReportStore::tr("Export Excel Workbook"), u".xlsx"_s,
                                    ReportStore::tr("Excel workbook (*.xlsx)"));
    if (path.isEmpty())
        return;
    write(
        host, path,
        [source = std::move(source), path]() -> Status {
            const Result<reports::ReportContentPtr> content = source.collect();
            return content ? reports::exportWorkbook(*content.value(), path) : Status(content.error());
        },
        std::move(done));
}

} // namespace loom::ui
