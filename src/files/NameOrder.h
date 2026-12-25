#pragma once

#include <QCollator>
#include <QLocale>

namespace loom {

/// How lists of names are sorted: as in the language of the system, "Yarn 2" before
/// "Yarn 11", and without regard to capitals.
[[nodiscard]] inline QCollator nameOrder()
{
    // A Linux system without a language only compares characters.
    const QLocale system = QCollator().locale();
    QCollator order(system.language() == QLocale::C ? QLocale(QLocale::English) : system);
    order.setNumericMode(true);
    order.setCaseSensitivity(Qt::CaseInsensitive);
    return order;
}

} // namespace loom
