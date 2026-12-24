#include "ui/Theme.h"

#include <QApplication>
#include <QColor>
#include <QGuiApplication>
#include <QPalette>
#include <QStyle>
#include <QStyleHints>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

struct Colors {
    QColor window, base, alternate, button, text, disabled, border, accent;
};

const Colors kDark{QColor(0x35, 0x36, 0x39), QColor(0x26, 0x27, 0x29), QColor(0x2D, 0x2E, 0x31),
                   QColor(0x42, 0x44, 0x48), QColor(0xE4, 0xE5, 0xE7), QColor(0x82, 0x85, 0x8A),
                   QColor(0x1D, 0x1E, 0x20), QColor(0x2F, 0x7F, 0xD0)};
const Colors kLight{QColor(0xE9, 0xEA, 0xEC), QColor(0xFF, 0xFF, 0xFF), QColor(0xF4, 0xF5, 0xF6),
                    QColor(0xF6, 0xF7, 0xF8), QColor(0x1E, 0x20, 0x23), QColor(0x93, 0x97, 0x9D),
                    QColor(0xB4, 0xB8, 0xBE), QColor(0x1F, 0x6F, 0xC4)};

QPalette paletteFrom(const Colors& c)
{
    QPalette p;
    p.setColor(QPalette::Window, c.window);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.base);
    p.setColor(QPalette::AlternateBase, c.alternate);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::PlaceholderText, c.disabled);
    p.setColor(QPalette::Button, c.button);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::ToolTipBase, c.base);
    p.setColor(QPalette::ToolTipText, c.text);
    p.setColor(QPalette::Light, c.button.lighter(115));
    p.setColor(QPalette::Midlight, c.button.lighter(107));
    p.setColor(QPalette::Mid, c.border);
    p.setColor(QPalette::Dark, c.border);
    p.setColor(QPalette::Shadow, c.border.darker(150));
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::Accent, c.accent);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, c.accent.lighter(130));
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, c.disabled);
    p.setColor(QPalette::Disabled, QPalette::Highlight, c.border);
    return p;
}

} // namespace

QString themeName(Theme theme)
{
    switch (theme) {
    case Theme::System: return u"system"_s;
    case Theme::Light: return u"light"_s;
    case Theme::Dark: return u"dark"_s;
    }
    return u"system"_s;
}

Theme themeFromName(const QString& name)
{
    if (name == "light"_L1)
        return Theme::Light;
    if (name == "system"_L1)
        return Theme::System;
    return Theme::Dark; // neutral dark surroundings suit colour work
}

void applyTheme(Theme theme)
{
    // Also switches native title bars, menus and file dialogs.
    QGuiApplication::styleHints()->setColorScheme(theme == Theme::Dark    ? Qt::ColorScheme::Dark
                                                  : theme == Theme::Light ? Qt::ColorScheme::Light
                                                                          : Qt::ColorScheme::Unknown);
    if (QApplication::style()->name().compare("fusion"_L1, Qt::CaseInsensitive) != 0)
        QApplication::setStyle(u"Fusion"_s);
    const bool dark = theme == Theme::System
        ? QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark
        : theme == Theme::Dark;
    QApplication::setPalette(paletteFrom(dark ? kDark : kLight));
}

bool isDarkThemeActive() { return QApplication::palette().color(QPalette::Window).lightness() < 128; }

} // namespace loom::ui
