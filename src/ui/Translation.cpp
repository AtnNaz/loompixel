#include "ui/Translation.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QTranslator>

#include <memory>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

/// Looks texts up in a JSON object {"English": "translation"}. One flat table is
/// enough here: the interface never needs two translations of one text. It also
/// spares the build Qt's linguist tools. An entry may be qualified as
/// "Context|English" should that ever change.
class JsonTranslator final : public QTranslator {
public:
    bool loadFile(const QString& path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        const QJsonObject table = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = table.begin(); it != table.end(); ++it)
            m_texts.insert(it.key(), it.value().toString());
        return !m_texts.isEmpty();
    }
    bool isEmpty() const override { return m_texts.isEmpty(); }
    QString translate(const char* context, const char* source, const char*, int) const override
    {
        if (!source || !*source)
            return {};
        const QString text = QString::fromUtf8(source);
        const auto qualified = m_texts.constFind(QString::fromUtf8(context) + u'|' + text);
        return qualified != m_texts.constEnd() ? qualified.value() : m_texts.value(text);
    }

private:
    QHash<QString, QString> m_texts;
};

} // namespace

QList<Language> availableLanguages() { return {{u"en"_s, u"English"_s}, {u"tr"_s, u"Türkçe"_s}}; }

void installLanguage(const QString& setting)
{
    static std::unique_ptr<JsonTranslator> current;
    if (current) {
        QCoreApplication::removeTranslator(current.get());
        current.reset();
    }
    QString code = setting;
    if (code.isEmpty() || code == "system"_L1)
        code = QLocale::system().uiLanguages().value(0).section(u'-', 0, 0);
    if (code == "en"_L1)
        return;
    auto translator = std::make_unique<JsonTranslator>();
    if (translator->loadFile(u":/loompixel/i18n/%1.json"_s.arg(code))) {
        current = std::move(translator);
        QCoreApplication::installTranslator(current.get());
    }
}

} // namespace loom::ui
