#include "transforms/TransformOperations.h"
#include "transforms/TransformTools.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/Features.h"

#include <QAction>
#include <QCoreApplication>
#include <QKeySequence>
#include <QMenu>
#include <QObject>
#include <QPointer>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

/// Moves by arrow keys. An operation runs in the background, and a held key
/// repeats faster than a large design can follow: steps that arrive meanwhile
/// are added up and applied together.
class Nudger final : public QObject {
public:
    explicit Nudger(FeatureHost& host) : QObject(host.window()), m_host(host)
    {
        // Queued: when the signal comes, the finished result is not applied yet.
        connect(&host.operations(), &OperationRunner::activityChanged, this, &Nudger::run, Qt::QueuedConnection);
    }
    void nudge(int dx, int dy)
    {
        if (m_session != m_host.currentSession())
            m_pending = {};
        m_session = m_host.currentSession();
        m_pending.x = std::clamp(m_pending.x + dx, -kMaxCanvasDimension, kMaxCanvasDimension);
        m_pending.y = std::clamp(m_pending.y + dy, -kMaxCanvasDimension, kMaxCanvasDimension);
        run();
    }

private:
    void run()
    {
        if (m_pending == Point{} || m_host.operations().isRunning())
            return;
        const Point by = std::exchange(m_pending, Point{});
        if (!m_session || m_session != m_host.currentSession())
            return;
        // Keys must not open a dialog about a locked layer again and again.
        if (const auto problem = activeLayerProblem(m_session->document().state()))
            m_host.showStatus(engineText(*problem));
        else
            m_host.runOperation("transform.nudge", {{"dx", std::int64_t{by.x}}, {"dy", std::int64_t{by.y}}});
    }

    FeatureHost& m_host;
    QPointer<DocumentSession> m_session;
    Point m_pending;
};

} // namespace

void installTransformFeature(FeatureHost& host)
{
    registerTransformOperations(host.operations().registry());
    registerTransformTools(host.editor().tools());

    for (const char* id : {"transform.flipHorizontal", "transform.flipVertical", "transform.rotate90", "transform.rotate270",
                           "transform.rotate180", "transform.rotate", "transform.scale", "transform.skew", "transform.offset"})
        host.addOperationAction(MenuId::Transform, id);
    host.menu(MenuId::Transform)->addSeparator();
    host.addOperationAction(MenuId::Transform, "transform.nudge");
    host.addOperationAction(MenuId::Transform, "transform.kaleidoscope");

    auto* nudger = new Nudger(host);
    struct Direction {
        const char* id;
        const char* one;
        const char* ten;
        Qt::Key key;
        Point step;
    };
    const Direction directions[] = {
        {"Left", QT_TRANSLATE_NOOP("Transform", "Move Left 1 Pixel"), QT_TRANSLATE_NOOP("Transform", "Move Left 10 Pixels"),
         Qt::Key_Left, {-1, 0}},
        {"Right", QT_TRANSLATE_NOOP("Transform", "Move Right 1 Pixel"), QT_TRANSLATE_NOOP("Transform", "Move Right 10 Pixels"),
         Qt::Key_Right, {1, 0}},
        {"Up", QT_TRANSLATE_NOOP("Transform", "Move Up 1 Pixel"), QT_TRANSLATE_NOOP("Transform", "Move Up 10 Pixels"),
         Qt::Key_Up, {0, -1}},
        {"Down", QT_TRANSLATE_NOOP("Transform", "Move Down 1 Pixel"), QT_TRANSLATE_NOOP("Transform", "Move Down 10 Pixels"),
         Qt::Key_Down, {0, 1}},
    };
    for (const int distance : {1, 10}) {
        for (const Direction& d : directions) {
            const Point by{d.step.x * distance, d.step.y * distance};
            const Qt::KeyboardModifiers modifiers = distance == 1 ? Qt::ControlModifier : Qt::ControlModifier | Qt::ShiftModifier;
            host.addAction(MenuId::Transform, u"transform.move%1%2"_s.arg(QLatin1StringView(d.id)).arg(distance),
                           QCoreApplication::translate("Transform", distance == 1 ? d.one : d.ten),
                           [nudger, by] { nudger->nudge(by.x, by.y); }, {QKeySequence(QKeyCombination(modifiers, d.key))});
        }
    }

    host.menu(MenuId::Image)->addSeparator();
    host.addOperationAction(MenuId::Image, "transform.canvasResize");
    host.addOperationAction(MenuId::Image, "transform.sizeVariant");
    for (const char* id : {"transform.canvasRotate90", "transform.canvasRotate270", "transform.canvasRotate180",
                           "transform.canvasFlipHorizontal", "transform.canvasFlipVertical"})
        host.addOperationAction(MenuId::Image, id);
}

} // namespace loom::ui
