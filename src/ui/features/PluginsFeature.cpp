#include "core/Logger.h"
#include "plugins/PluginManager.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/Features.h"

#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

class PluginDialog final : public QDialog {
    Q_OBJECT

public:
    PluginDialog(FeatureHost& host, const QHash<QString, QString>& failures)
        : QDialog(host.window()), m_host(host), m_failures(failures), m_list(new QTreeWidget)
    {
        setWindowTitle(tr("Plug-ins"));
        resize(640, 380);
        auto* note = new QLabel(tr("Plug-ins are programs with full access to your computer. Enable only those whose "
                                   "origin you trust. Changes take effect after a restart."));
        note->setWordWrap(true);
        m_list->setHeaderLabels({tr("Name"), tr("Version"), tr("Author"), tr("State")});
        m_list->setRootIsDecorated(false);
        m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        auto* install = buttons->addButton(tr("Install…"), QDialogButtonBox::ActionRole);
        connect(install, &QPushButton::clicked, this, &PluginDialog::install);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(note);
        layout->addWidget(m_list);
        layout->addWidget(buttons);
        refresh(QSettings().value(u"plugins/enabled"_s).toStringList());
    }

    [[nodiscard]] QStringList enabled() const
    {
        QStringList ids;
        for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
            const QTreeWidgetItem* item = m_list->topLevelItem(i);
            if (item->flags().testFlag(Qt::ItemIsUserCheckable) && item->checkState(0) == Qt::Checked)
                ids << item->data(0, Qt::UserRole).toString();
        }
        return ids;
    }

private:
    void refresh(const QStringList& enabledIds)
    {
        m_list->clear();
        for (const PluginDescription& plugin : PluginManager::scan(PluginManager::defaultDirectory())) {
            const QString failure = m_failures.value(plugin.id);
            QString state = tr("Ready");
            if (!plugin.problem.isEmpty())
                state = engineText(plugin.problem.toStdString());
            else if (!failure.isEmpty())
                state = failure;
            auto* item = new QTreeWidgetItem(m_list, {plugin.name, plugin.version, plugin.author, state});
            item->setToolTip(0, plugin.description);
            item->setToolTip(3, state);
            item->setData(0, Qt::UserRole, plugin.id);
            if (plugin.problem.isEmpty())
                item->setCheckState(0, enabledIds.contains(plugin.id) ? Qt::Checked : Qt::Unchecked);
            else
                item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
        }
    }

    void install()
    {
        const QString source = QFileDialog::getOpenFileName(this, tr("Install Plug-in"), m_host.lastDirectory(),
                                                            tr("Plug-ins (*.dll *.dylib *.so)"));
        if (source.isEmpty())
            return;
        const PluginDescription plugin = PluginManager::describe(source);
        if (!plugin.problem.isEmpty()) {
            m_host.showError(tr("“%1” cannot be installed.").arg(QFileInfo(source).fileName()),
                             engineText(plugin.problem.toStdString()));
            return;
        }
        const QString directory = PluginManager::defaultDirectory();
        const QString target = QDir(directory).filePath(QFileInfo(source).fileName());
        if (QFile::exists(target)
            && QMessageBox::question(this, windowTitle(), tr("“%1” is installed already. Replace it?").arg(plugin.name))
                != QMessageBox::Yes)
            return;
        if (QFileInfo(source) == QFileInfo(target)) {
            refresh(enabled());
            return; // chosen from the plug-in folder itself
        }
        // Copied under another name first, so that a failure cannot cost the
        // installed version. Windows keeps a loaded library locked; removing it
        // then fails.
        const QString fresh = target + u".new"_s;
        QFile::remove(fresh);
        const bool copied = QDir().mkpath(directory) && QFile::copy(source, fresh)
            && (!QFile::exists(target) || QFile::remove(target)) && QFile::rename(fresh, target);
        QFile::remove(fresh);
        if (!copied) {
            m_host.showError(tr("“%1” could not be installed.").arg(plugin.name),
                             tr("The file could not be written. If the plug-in is in use, disable it and restart LoomPixel first."));
            return;
        }
        refresh(enabled()); // the new one is listed, but not enabled
    }

    FeatureHost& m_host;
    QHash<QString, QString> m_failures;
    QTreeWidget* m_list;
};

} // namespace

void installPluginsFeature(FeatureHost& host)
{
    // Lives as long as the program: operations refer to code in the libraries.
    static PluginManager manager;
    QMenu* menu = host.menu(MenuId::Tools)->addMenu(PluginDialog::tr("Plug-&ins"));
    QHash<QString, QString> failures;

    const QStringList enabled = QSettings().value(u"plugins/enabled"_s).toStringList();
    for (const PluginDescription& plugin : PluginManager::scan(PluginManager::defaultDirectory())) {
        if (!enabled.contains(plugin.id) || !plugin.problem.isEmpty())
            continue;
        Result<PluginManager::Loaded> loaded = manager.load(plugin);
        if (!loaded) {
            failures.insert(plugin.id, engineText(loaded.error().message));
            log::warning("plugins", plugin.id.toStdString() + ": " + loaded.error().message);
            continue;
        }
        log::info("plugins", "loaded " + plugin.id.toStdString() + " " + plugin.version.toStdString());
        for (Operation& operation : loaded.value().operations) {
            if (host.operations().registry().find(operation.id))
                continue; // the same plug-in installed under two file names
            const std::string id = operation.id;
            const QString label = QString::fromStdString(operation.label) + (operation.parameters.empty() ? u""_s : u"…"_s);
            host.operations().registry().add(std::move(operation));
            menu->addAction(label, host.window(), [&host, id] { host.askAndRunOperation(id); });
        }
        for (std::unique_ptr<JacquardExporter>& exporter : loaded.value().exporters)
            jacquardExporters().add(std::move(exporter)); // refuses an id that is in use
        for (ToolDescriptor& tool : loaded.value().tools) {
            if (!host.editor().tools().find(tool.id))
                host.editor().tools().add(std::move(tool));
        }
    }
    if (!menu->isEmpty())
        menu->addSeparator();
    QAction* manage = host.addAction(
        MenuId::Tools, u"tools.plugins"_s, PluginDialog::tr("&Manage Plug-ins…"),
        [&host, failures] {
            PluginDialog dialog(host, failures);
            if (dialog.exec() == QDialog::Accepted)
                QSettings().setValue(u"plugins/enabled"_s, dialog.enabled());
        },
        {}, {}, false);
    host.menu(MenuId::Tools)->removeAction(manage);
    menu->addAction(manage);
    host.menu(MenuId::Tools)->addSeparator();
}

} // namespace loom::ui

#include "PluginsFeature.moc"
