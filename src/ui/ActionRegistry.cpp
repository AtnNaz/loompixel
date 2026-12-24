#include "ui/ActionRegistry.h"

#include "ui/Icons.h"

#include <QSettings>
#include <QWidget>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

QStringList toStrings(const QList<QKeySequence>& shortcuts)
{
    QStringList list;
    for (const QKeySequence& shortcut : shortcuts)
        list << shortcut.toString(QKeySequence::PortableText);
    return list;
}

/// "Canvas Size" for "Canvas &Size…".
QString withoutMenuMarks(QString text)
{
    text.remove(u'&');
    text.remove(u'…');
    return text;
}

} // namespace

ActionRegistry::ActionRegistry(QWidget* window) : QObject(window), m_window(window) {}

QAction* ActionRegistry::add(const QString& id, const QString& text, const QList<QKeySequence>& shortcuts,
                             const QString& iconName)
{
    auto* action = new QAction(text, m_window);
    action->setObjectName(id);
    action->setShortcuts(shortcuts);
    if (!iconName.isEmpty())
        action->setIcon(themedIcon(iconName));
    m_window->addAction(action);
    m_entries.append({id, withoutMenuMarks(text), action, shortcuts, iconName});
    updateToolTip(m_entries.constLast());
    return action;
}

void ActionRegistry::updateToolTip(const Entry& entry)
{
    const QString shortcut = entry.action->shortcut().toString(QKeySequence::NativeText);
    entry.action->setToolTip(shortcut.isEmpty() ? entry.name : u"%1 (%2)"_s.arg(entry.name, shortcut));
}

void ActionRegistry::refreshIcons()
{
    for (const Entry& entry : std::as_const(m_entries)) {
        if (!entry.iconName.isEmpty())
            entry.action->setIcon(themedIcon(entry.iconName));
    }
}

void ActionRegistry::loadShortcuts(QSettings& settings)
{
    settings.beginGroup(u"shortcuts"_s);
    for (const Entry& entry : std::as_const(m_entries)) {
        QList<QKeySequence> shortcuts = entry.defaultShortcuts;
        if (settings.contains(entry.id)) {
            shortcuts.clear();
            for (const QString& text : settings.value(entry.id).toStringList()) {
                if (!text.isEmpty())
                    shortcuts << QKeySequence::fromString(text, QKeySequence::PortableText);
            }
        }
        entry.action->setShortcuts(shortcuts);
        updateToolTip(entry);
    }
    settings.endGroup();
}

void ActionRegistry::saveShortcuts(QSettings& settings) const
{
    settings.beginGroup(u"shortcuts"_s);
    for (const Entry& entry : m_entries) {
        const QStringList current = toStrings(entry.action->shortcuts());
        if (current == toStrings(entry.defaultShortcuts))
            settings.remove(entry.id);
        else
            settings.setValue(entry.id, current.isEmpty() ? QStringList{QString()} : current);
    }
    settings.endGroup();
}

} // namespace loom::ui
