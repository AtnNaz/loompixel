#include "application/Background.h"

#include <QTest>

#include <algorithm>
#include <memory>
#include <stdexcept>

using namespace loom;

class BackgroundTest final : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void theResultNeverArrivesInTheMiddleOfTheCaller()
    {
        QThreadPool pool;
        QObject context;
        int arrived = 0;
        for (int i = 0; i < 500; ++i) {
            const int before = arrived;
            runInBackground(&pool, &context, [i] { return i; }, [&arrived](int) { ++arrived; });
            QCOMPARE(arrived, before);
        }
        pool.waitForDone();
        QCOMPARE(arrived, 0);
        QTRY_COMPARE(arrived, 500);
        QTRY_VERIFY(context.children().isEmpty());
    }

    void resultsOfOneThreadKeepTheirOrder()
    {
        QThreadPool pool;
        pool.setMaxThreadCount(1);
        QObject context;
        QList<int> order;
        for (int i = 0; i < 50; ++i)
            runInBackground(&pool, &context, [i] { return std::make_unique<int>(i); }, [&order](std::unique_ptr<int> value) { order << *value; });
        QTRY_COMPARE(order.size(), 50);
        QVERIFY(std::is_sorted(order.begin(), order.end()));
    }

    void nothingArrivesWithoutAReceiverOrAResult()
    {
        QThreadPool pool;
        QObject context;
        auto gone = std::make_unique<QObject>();
        bool called = false;
        bool finished = false;
        runInBackground(&pool, gone.get(), [] { return 1; }, [&called](int) { called = true; });
        gone.reset();
        // Depends on a variable, or MSVC finds unreachable code in Qt's header.
        const auto failing = [fail = !called] {
            if (fail)
                throw std::runtime_error("no");
            return 1;
        };
        runInBackground(&pool, &context, failing, [&called](int) { called = true; });
        pool.waitForDone();
        runInBackground(&pool, &context, [] {}, [&finished] { finished = true; });
        QTRY_VERIFY(finished);
        QVERIFY(!called);
    }
};

QTEST_GUILESS_MAIN(BackgroundTest)
#include "BackgroundTest.moc"
