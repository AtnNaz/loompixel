#include "macros/MacroFile.h"

#include "colors/Color.h"
#include "files/SaveFile.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace loom::macro_file {
namespace {

using namespace Qt::StringLiterals;

constexpr int kMaxIdLength = 100;
constexpr int kMaxParameters = 200;
constexpr int kMaxColors = 65536;
constexpr auto kFormatName = "loompixel-macro"_L1;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(MacroFile)
};

Error corrupt(const QString& text) { return {ErrorCode::CorruptData, text.toStdString()}; }

/// Ids go into messages and may be looked up by other programs, so they are
/// plain: letters, digits, point, hyphen and underscore.
bool isId(const QString& text)
{
    return !text.isEmpty() && text.size() <= kMaxIdLength && std::all_of(text.begin(), text.end(), [](QChar c) {
        const char16_t u = c.unicode();
        return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z') || (u >= u'0' && u <= u'9') || u == u'.' || u == u'-'
            || u == u'_';
    });
}

bool hasOnly(const QJsonObject& object, std::initializer_list<QLatin1StringView> keys)
{
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (std::none_of(keys.begin(), keys.end(), [&](QLatin1StringView key) { return it.key() == key; }))
            return false;
    }
    return true;
}

// JSON knows only "number", and Qt writes 16.0 as 16. The type is therefore
// stored with every value.
QJsonObject toJson(const ParamValue& value)
{
    if (const bool* b = std::get_if<bool>(&value))
        return {{u"type"_s, u"bool"_s}, {u"value"_s, *b}};
    if (const std::int64_t* i = std::get_if<std::int64_t>(&value))
        return {{u"type"_s, u"integer"_s}, {u"value"_s, static_cast<qint64>(*i)}};
    if (const double* d = std::get_if<double>(&value))
        return {{u"type"_s, u"real"_s}, {u"value"_s, *d}};
    if (const std::string* s = std::get_if<std::string>(&value))
        return {{u"type"_s, u"text"_s}, {u"value"_s, QString::fromStdString(*s)}};
    QJsonArray colors;
    for (const std::string& color : std::get<std::vector<std::string>>(value))
        colors.append(QString::fromStdString(color));
    return {{u"type"_s, u"colors"_s}, {u"value"_s, colors}};
}

Result<ParamValue> valueFromJson(const QJsonValue& json, const QString& where)
{
    const auto wrong = [&where] { return corrupt(Text::tr("%1 has a value that does not fit its type.").arg(where)); };
    const QJsonObject object = json.toObject();
    if (!json.isObject() || object.size() != 2 || !object.value("type"_L1).isString() || !object.contains("value"_L1))
        return corrupt(Text::tr("%1 must have a type and a value.").arg(where));
    const QString type = object.value("type"_L1).toString();
    const QJsonValue value = object.value("value"_L1);
    if (type == "bool"_L1) {
        if (!value.isBool())
            return wrong();
        return ParamValue(value.toBool());
    }
    if (type == "integer"_L1) {
        // The argument is what toInteger() returns for anything but a whole number.
        if (!value.isDouble() || value.toInteger(0) != value.toInteger(1))
            return wrong();
        return ParamValue(static_cast<std::int64_t>(value.toInteger()));
    }
    if (type == "real"_L1) {
        if (!value.isDouble() || !std::isfinite(value.toDouble()))
            return wrong();
        return ParamValue(value.toDouble());
    }
    if (type == "text"_L1) {
        if (!value.isString())
            return wrong();
        return ParamValue(value.toString().toStdString());
    }
    if (type == "colors"_L1) {
        const QJsonArray list = value.toArray();
        if (!value.isArray() || list.size() > kMaxColors)
            return wrong();
        std::vector<std::string> colors;
        colors.reserve(static_cast<std::size_t>(list.size()));
        for (const QJsonValue& color : list) {
            std::string text = color.toString().toStdString();
            if (!color.isString() || !text.starts_with('#') || !colorFromHex(text))
                return wrong();
            colors.push_back(std::move(text));
        }
        return ParamValue(std::move(colors));
    }
    return corrupt(Text::tr("%1 has the unknown type “%2”.").arg(where, type.left(kMaxIdLength)));
}

Result<MacroStep> stepFromJson(const QJsonValue& json, qsizetype number)
{
    const QString where = Text::tr("Step %1").arg(number);
    const QJsonObject object = json.toObject();
    if (!json.isObject() || !hasOnly(object, {"operation"_L1, "enabled"_L1, "parameters"_L1}))
        return corrupt(Text::tr("%1 is not a valid step.").arg(where));
    const QString operation = object.value("operation"_L1).toString();
    if (!isId(operation))
        return corrupt(Text::tr("%1 does not name a valid operation.").arg(where));
    if (!object.value("enabled"_L1).isBool() || !object.value("parameters"_L1).isObject())
        return corrupt(Text::tr("%1 is not a valid step.").arg(where));

    MacroStep step;
    step.operation = operation.toStdString();
    step.enabled = object.value("enabled"_L1).toBool();
    const QJsonObject parameters = object.value("parameters"_L1).toObject();
    if (parameters.size() > kMaxParameters)
        return corrupt(Text::tr("%1 has too many parameters.").arg(where));
    for (auto it = parameters.begin(); it != parameters.end(); ++it) {
        if (!isId(it.key()))
            return corrupt(Text::tr("%1 has a parameter without a valid name.").arg(where));
        Result<ParamValue> value = valueFromJson(it.value(), Text::tr("%1, parameter “%2”,").arg(where, it.key()));
        if (!value)
            return value.error();
        step.parameters.set(it.key().toStdString(), std::move(value).value());
    }
    return step;
}

} // namespace

QString cleanName(const QString& name) { return name.simplified().left(kMaxNameLength).trimmed(); }

Result<Macro> parse(const QByteArray& json)
{
    if (json.size() > kMaxFileSize)
        return Error{ErrorCode::LimitExceeded, Text::tr("The macro is larger than 64 MB.").toStdString()};
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    const QJsonObject root = document.object();
    if (parseError.error != QJsonParseError::NoError || !document.isObject()
        || root.value("format"_L1).toString() != kFormatName)
        return corrupt(Text::tr("This is not a LoomPixel macro."));
    const QJsonValue version = root.value("version"_L1);
    if (!version.isDouble() || version.toInteger(0) < 1)
        return corrupt(Text::tr("The macro has no valid version number."));
    // Before the strict checks: a newer format may well have other keys.
    if (version.toInteger() > kVersion)
        return Error{ErrorCode::UnsupportedVersion,
                     Text::tr("The macro was made with a newer version of LoomPixel.").toStdString()};
    if (!hasOnly(root, {"format"_L1, "version"_L1, "name"_L1, "description"_L1, "steps"_L1}))
        return corrupt(Text::tr("The macro contains unknown entries."));

    Macro macro;
    macro.name = root.value("name"_L1).toString();
    macro.description = root.value("description"_L1).toString();
    if (macro.name.isEmpty() || macro.name != cleanName(macro.name))
        return corrupt(Text::tr("The macro has no valid name."));
    if (!root.value("description"_L1).isString() || macro.description.size() > kMaxDescriptionLength)
        return corrupt(Text::tr("The macro has no valid description."));
    const QJsonArray steps = root.value("steps"_L1).toArray();
    if (!root.value("steps"_L1).isArray())
        return corrupt(Text::tr("The macro has no list of steps."));
    if (steps.size() > kMaxSteps)
        return Error{ErrorCode::LimitExceeded, Text::tr("A macro can have up to %1 steps.").arg(kMaxSteps).toStdString()};
    macro.steps.reserve(static_cast<std::size_t>(steps.size()));
    for (qsizetype i = 0; i < steps.size(); ++i) {
        Result<MacroStep> step = stepFromJson(steps.at(i), i + 1);
        if (!step)
            return step.error();
        macro.steps.push_back(std::move(step).value());
    }
    return macro;
}

Result<QByteArray> serialize(const Macro& macro)
{
    QJsonArray steps;
    for (const MacroStep& step : macro.steps) {
        QJsonObject parameters;
        for (const auto& [id, value] : step.parameters.values())
            parameters.insert(QString::fromStdString(id), toJson(value));
        steps.append(QJsonObject{{u"operation"_s, QString::fromStdString(step.operation)},
                                 {u"enabled"_s, step.enabled},
                                 {u"parameters"_s, parameters}});
    }
    const QJsonObject root{{u"format"_s, QString(kFormatName)},
                           {u"version"_s, kVersion},
                           {u"name"_s, macro.name},
                           {u"description"_s, macro.description},
                           {u"steps"_s, steps}};
    QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Indented);
    // Finds everything that could not be read again, such as an infinite number.
    if (const Result<Macro> check = parse(json); !check)
        return check.error();
    return json;
}

Status writeBytes(const QByteArray& json, const QString& path)
{
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

Status write(const Macro& macro, const QString& path)
{
    const Result<QByteArray> json = serialize(macro);
    if (!json)
        return json.error();
    return writeBytes(json.value(), path);
}

Result<Macro> read(const QString& path)
{
    QFile file(path);
    if (!file.exists())
        return Error{ErrorCode::FileNotFound, Text::tr("The file does not exist.").toStdString()};
    if (!file.open(QIODevice::ReadOnly))
        return Error{ErrorCode::ReadFailed, file.errorString().toStdString()};
    const QByteArray json = file.read(kMaxFileSize + 1);
    if (file.error() != QFileDevice::NoError)
        return Error{ErrorCode::ReadFailed, file.errorString().toStdString()};
    return parse(json);
}

} // namespace loom::macro_file
