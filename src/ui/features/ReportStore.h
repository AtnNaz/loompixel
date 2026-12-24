#pragma once

#include "core/Result.h"
#include "reports/ReportContent.h"
#include "reports/ReportLibrary.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QThreadPool>

#include <functional>

class QWidget;

namespace loom {
class DocumentSession;
}

namespace loom::ui {

class FeatureHost;

/// The report templates, kept in memory and written behind the scenes. All file
/// work runs on one thread, one after another, so the last change wins. The
/// destructor waits until everything is written.
class ReportStore final : public QObject {
    Q_OBJECT

public:
    explicit ReportStore(FeatureHost& host, QObject* parent = nullptr);
    ~ReportStore() override;

    /// Calls `ready` at once, or after the files have been read the first time.
    void load(QObject* context, std::function<void()> ready);
    [[nodiscard]] const QList<reports::StoredTemplate>& templates() const { return m_templates; }

    int add(reports::ReportTemplate report); ///< returns its index
    /// Changes the template in memory; save() writes it.
    void update(int index, reports::ReportTemplate report);
    void save(int index);
    void remove(int index);

    void importFile(const QString& path, QObject* context, std::function<void(int index)> done);
    void exportFile(int index, const QString& path);

    /// The template used last, or the first one.
    [[nodiscard]] int lastUsed() const;
    void setLastUsed(int index);

private:
    [[nodiscard]] QString idOf(int index) const;
    void run(QObject* context, std::function<Status()> work, std::function<void()> done, const QString& problem);

    FeatureHost& m_host;
    QThreadPool m_pool;
    QList<reports::StoredTemplate> m_templates;
    bool m_loaded = false;
};

/// The design a report is about. `content` saves counting again if it is there.
struct ReportSource {
    DocumentState state;
    reports::ReportInfo info;
    reports::ReportContentPtr content;

    [[nodiscard]] static ReportSource of(const DocumentSession& session);
    /// Slow without `content`.
    [[nodiscard]] Result<reports::ReportContentPtr> collect() const;
};

// Ask for a file name and write the file in the background. `done` is called with
// the path when that has worked; otherwise the user is told.
void askForReportPdf(FeatureHost& host, QWidget* parent, ReportSource source, reports::ReportTemplate report,
                     std::function<void(const QString& path)> done = {});
void askForReportWorkbook(FeatureHost& host, QWidget* parent, ReportSource source,
                          std::function<void(const QString& path)> done = {});

} // namespace loom::ui
