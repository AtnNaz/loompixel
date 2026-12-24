#include "ui/GeneratedNames.h"

#include "ui/EngineText.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace loom::ui {
namespace {

struct Names {
    Q_DECLARE_TR_FUNCTIONS(GeneratedNames)
};

} // namespace

QString shownName(const std::string& name)
{
    using namespace Qt::StringLiterals;
    const QString text = QString::fromStdString(name);
    static const QRegularExpression ending(u"^(.+) (copy|cut|selection)( \\d+)?$"_s);
    if (const QRegularExpressionMatch match = ending.match(text); match.hasMatch()) {
        const QString base = shownName(match.captured(1).toStdString());
        const QString kind = match.captured(2);
        if (kind != u"copy"_s && match.capturedLength(3) > 0)
            return text; // the engine does not number these
        // Somebody's own "Red copy" is translated as well; it means the same.
        const QString shown = kind == u"copy"_s ? Names::tr("%1 copy").arg(base)
            : kind == u"cut"_s                  ? Names::tr("%1 cut").arg(base)
                                                : Names::tr("%1 selection").arg(base);
        return shown + match.captured(3);
    }
    static const QRegularExpression numbered(u"^(Layer|Group) (\\d+)$"_s);
    if (const QRegularExpressionMatch match = numbered.match(text); match.hasMatch())
        return (match.captured(1) == u"Layer"_s ? Names::tr("Layer %1") : Names::tr("Group %1")).arg(match.captured(2));
    if (text == u"Background"_s)
        return Names::tr("Background");
    if (text == u"Default"_s)
        return Names::tr("Default");
    if (text == u"Reduced colours"_s)
        return Names::tr("Reduced colours");
    return text;
}

QString colorLabel(const Palette& palette, Rgba8 color)
{
    using namespace Qt::StringLiterals;
    const QString code = QString::fromStdString(toHex(color)); // with the opacity if it is not full
    const auto index = palette.indexOf({color.r, color.g, color.b, 255});
    const QString name = index ? engineText(palette.entries[*index].name).simplified() : QString();
    return name.isEmpty() || name == code ? code : u"%1 (%2)"_s.arg(name, code);
}

} // namespace loom::ui
