#include "application/ApplicationLog.h"
#include "core/Logger.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileOpenEvent>
#include <QIcon>

namespace {

/// macOS delivers files opened from Finder as events, not as arguments.
class Application final : public QApplication {
public:
    using QApplication::QApplication;

    void setWindow(loom::ui::MainWindow* window)
    {
        m_window = window;
        if (!m_pending.isEmpty())
            window->openPaths(std::exchange(m_pending, {}));
    }

protected:
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::FileOpen) {
            const QString path = static_cast<QFileOpenEvent*>(event)->file();
            if (m_window)
                m_window->openPaths({path});
            else
                m_pending << path;
            return true;
        }
        return QApplication::event(event);
    }

private:
    loom::ui::MainWindow* m_window = nullptr;
    QStringList m_pending;
};

} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication::setOrganizationName(QStringLiteral("LoomPixel"));
    QCoreApplication::setApplicationName(QStringLiteral("LoomPixel"));
    QCoreApplication::setApplicationVersion(QStringLiteral(LOOM_VERSION));
    // Fractional Windows scaling (125 %, 150 %) is used exactly as set.
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    Application application(argc, argv);
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/loompixel/app/loompixel.svg")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate("main", "Textile and carpet design CAD"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"),
                                 QCoreApplication::translate("main", "Projects or images to open."),
                                 QStringLiteral("[files…]"));
    parser.process(application);

    loom::installApplicationLog();
    loom::log::info("app", "LoomPixel " LOOM_VERSION " with Qt " + std::string(qVersion()) + " on "
                               + QSysInfo::prettyProductName().toStdString() + " ("
                               + QSysInfo::currentCpuArchitecture().toStdString() + ")");

    loom::ui::MainWindow window;
    window.show();
    application.setWindow(&window);
    window.openPaths(parser.positionalArguments());
    const int code = QApplication::exec();
    loom::log::info("app", "exit");
    return code;
}
