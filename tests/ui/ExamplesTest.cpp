#include "ui/UiTest.h"

#include "production/PileStorage.h"
#include "textile/JacquardJob.h"
#include "textile/PileCarpet.h"
#include "textile/TextileJson.h"
#include "ui/features/Examples.h"
#include "ui/features/SimulationView.h"
#include "ui/features/SimulationWindow.h"

#include <algorithm>

using namespace loom;
using namespace loom::ui;
using namespace loom::test;
using namespace Qt::StringLiterals;

class ExamplesTest final : public UiTest {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

    void theCarpetCanBeWoven()
    {
        action("help.exampleCarpet")->trigger();
        const DocumentState& state = document().state();
        QCOMPARE(state.size, (Size{240, 360}));
        const Result<PileCarpet> carpet = production::pileCarpet(state);
        QVERIFY(carpet.ok());
        QCOMPARE(carpet.value().frames.size(), std::size_t{5});
        const Result<PilePlan> plan = PilePlan::build(state, carpet.value());
        QVERIFY(plan.ok());
        QCOMPARE(plan.value().colors().size(), std::size_t{6}); // more than there are frames
        for (const PilePlan::DesignColor& color : plan.value().colors()) {
            QCOMPARE(color.missing, std::uint64_t{0});
            QVERIFY(state.palette.indexOf(color.rule.design));
        }
        action("simulation.show")->trigger();
        auto* window = m_window->findChild<SimulationWindow*>();
        QVERIFY(window);
        QTRY_VERIFY_WITH_TIMEOUT(window->view().isComplete(), 30000);
    }

    void theClothCanBeWoven()
    {
        action("help.exampleCloth")->trigger();
        const DocumentState& state = document().state();
        const Result<TextileData> data = textileDataOf(state);
        QVERIFY(data.ok());
        QVERIFY(data.value().isLayered());
        const Result<JacquardJob> job = prepareJacquard(state, data.value());
        QVERIFY(job.ok());
        for (const Finding& finding : job.value().findings)
            QVERIFY2(finding.severity != Severity::Error, finding.text.c_str());
        QCOMPARE(job.value().plan.ends(), 480);
        QCOMPARE(state.palette.entries.size(), std::size_t{3});
    }
};

QTEST_MAIN(ExamplesTest)
#include "ExamplesTest.moc"
