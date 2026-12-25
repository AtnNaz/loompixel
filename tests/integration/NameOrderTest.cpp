#include "files/NameOrder.h"

#include <QStringList>

#include <gtest/gtest.h>

#include <algorithm>

using namespace Qt::StringLiterals;

TEST(NameOrder, CountsAndIgnoresCapitalsAlsoWithoutALanguage)
{
    const QLocale before;
    for (const QLocale& locale : {QLocale::c(), QLocale(QLocale::Turkish), QLocale(QLocale::English)}) {
        QLocale::setDefault(locale);
        QStringList names{u"Yün"_s, u"Yarn 11"_s, u"Yarn 2026"_s, u"yarn 2"_s};
        std::sort(names.begin(), names.end(), loom::nameOrder());
        EXPECT_EQ(names, (QStringList{u"yarn 2"_s, u"Yarn 11"_s, u"Yarn 2026"_s, u"Yün"_s})) << locale.name().toStdString();
    }
    QLocale::setDefault(before);
}
