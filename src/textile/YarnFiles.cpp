#include "textile/YarnFiles.h"

#include <QBuffer>
#include <QByteArray>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr int kVersion = 1;
constexpr std::array<const char*, 5> kUnits{"tex", "dtex", "denier", "Nm", "Ne"};

Error corrupt() { return Error{ErrorCode::CorruptData, "The data of the yarns is damaged."}; }
QString text(const std::string& value) { return QString::fromStdString(value); }

std::optional<YarnTexture> textureFromJson(const QJsonObject& object)
{
    const QByteArray data = QByteArray::fromBase64(object["png"_L1].toString().toLatin1());
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "png");
    // The size is looked at before anything is unpacked.
    const QSize size = reader.size();
    if (size.isEmpty() || size.width() > YarnTexture::kMaxWidth || size.height() > YarnTexture::kMaxHeight)
        return std::nullopt;
    const QImage image = reader.read().convertToFormat(QImage::Format_RGBX8888);
    if (image.size() != size)
        return std::nullopt;
    YarnTexture texture{size.width(), size.height(), object["length"_L1].toDouble(), {}};
    texture.pixels.resize(static_cast<std::size_t>(size.width()) * static_cast<std::size_t>(size.height()));
    for (int y = 0; y < size.height(); ++y)
        std::memcpy(texture.pixels.data() + static_cast<std::ptrdiff_t>(y) * size.width(), image.constScanLine(y),
                    static_cast<std::size_t>(size.width()) * sizeof(Rgba8));
    for (Rgba8& pixel : texture.pixels)
        pixel.a = 255;
    return texture;
}

} // namespace

QImage toImage(const YarnTexture& texture)
{
    QImage image(texture.width, texture.height, QImage::Format_RGBA8888);
    for (int y = 0; y < texture.height; ++y)
        std::memcpy(image.scanLine(y), texture.pixels.data() + static_cast<std::ptrdiff_t>(y) * texture.width,
                    static_cast<std::size_t>(texture.width) * sizeof(Rgba8));
    return image;
}

Result<YarnScan> toScan(const QImage& source)
{
    if (source.isNull() || qint64{source.width()} * source.height() > 200'000'000)
        return Error{ErrorCode::LimitExceeded, "The picture is too large. Cut out the part with the yarn first."};
    // Transparent pixels count as white paper.
    QImage image(source.size(), QImage::Format_RGBA8888);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
    const QImage straight = source.convertToFormat(QImage::Format_RGBA8888);
    YarnScan scan{source.width(), source.height(), {}};
    scan.pixels.resize(static_cast<std::size_t>(scan.width) * static_cast<std::size_t>(scan.height));
    for (int y = 0; y < scan.height; ++y)
        std::memcpy(scan.pixels.data() + static_cast<std::ptrdiff_t>(y) * scan.width, straight.constScanLine(y),
                    static_cast<std::size_t>(scan.width) * sizeof(Rgba8));
    for (Rgba8& pixel : scan.pixels) {
        if (pixel.a != 255) {
            const auto over = [&](std::uint8_t c) { return static_cast<std::uint8_t>((c * pixel.a + 255 * (255 - pixel.a) + 127) / 255); };
            pixel = {over(pixel.r), over(pixel.g), over(pixel.b), 255};
        }
    }
    return scan;
}

QJsonObject yarnToJson(const YarnSample& yarn)
{
    QJsonObject object{{u"id"_s, text(yarn.id)}, {u"name"_s, text(yarn.name)}, {u"material"_s, text(yarn.material)},
                       {u"unit"_s, QString::fromLatin1(kUnits[static_cast<std::size_t>(yarn.unit)])}, {u"color"_s, text(toHex(yarn.color))}};
    if (yarn.count)
        object.insert(u"count"_s, *yarn.count);
    if (yarn.turns)
        object.insert(u"turns"_s, *yarn.turns);
    if (yarn.twist != YarnTwist::Unknown)
        object.insert(u"twist"_s, yarn.twist == YarnTwist::S ? u"S"_s : u"Z"_s);
    if (yarn.diameter)
        object.insert(u"diameter"_s, *yarn.diameter);
    if (yarn.texture) {
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        toImage(*yarn.texture).convertToFormat(QImage::Format_RGB888).save(&buffer, "png");
        object.insert(u"texture"_s, QJsonObject{{u"length"_s, yarn.texture->length}, {u"png"_s, QString::fromLatin1(buffer.data().toBase64())}});
    }
    return object;
}

Result<YarnSample> yarnFromJson(const QJsonObject& object)
{
    YarnSample yarn;
    yarn.id = object["id"_L1].toString().toStdString();
    yarn.name = object["name"_L1].toString().toStdString();
    yarn.material = object["material"_L1].toString().toStdString();
    const std::string unit = object["unit"_L1].toString().toStdString();
    const auto known = std::find(kUnits.begin(), kUnits.end(), unit);
    const std::optional<Rgba8> color = colorFromHex(object["color"_L1].toString().toStdString());
    if (known == kUnits.end() || !color)
        return corrupt();
    yarn.unit = static_cast<YarnCountUnit>(known - kUnits.begin());
    yarn.color = *color;
    const auto number = [&](QLatin1StringView key, std::optional<double>& target) {
        if (const QJsonValue value = object.value(key); value.isDouble())
            target = value.toDouble();
    };
    number("count"_L1, yarn.count);
    number("turns"_L1, yarn.turns);
    number("diameter"_L1, yarn.diameter);
    const QString twist = object["twist"_L1].toString();
    yarn.twist = twist == u"S"_s ? YarnTwist::S : twist == u"Z"_s ? YarnTwist::Z : YarnTwist::Unknown;
    if (object.contains("texture"_L1)) {
        yarn.texture = textureFromJson(object["texture"_L1].toObject());
        if (!yarn.texture)
            return corrupt();
    }
    if (!checkYarn(yarn))
        return corrupt();
    return yarn;
}

std::string writeYarnSet(const YarnSet& set)
{
    QJsonArray yarns;
    for (const YarnSample& yarn : set.yarns)
        yarns.append(yarnToJson(yarn));
    QJsonArray links;
    for (const YarnLink& link : set.links)
        links.append(QJsonObject{{u"thread"_s, text(toHex(link.thread))}, {u"yarn"_s, text(link.yarn)}, {u"dyed"_s, link.dyed}});
    return QJsonDocument(QJsonObject{{u"version"_s, kVersion}, {u"yarns"_s, yarns}, {u"threads"_s, links}}).toJson(QJsonDocument::Compact).toStdString();
}

Result<YarnSet> readYarnSet(std::string_view json)
{
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray(json.data(), static_cast<qsizetype>(json.size())));
    const QJsonObject root = document.object();
    const int version = root["version"_L1].toInt();
    if (version < 1)
        return corrupt();
    if (version > kVersion)
        return Error{ErrorCode::UnsupportedVersion, "The data of the yarns was written by a newer version of LoomPixel."};
    const QJsonArray yarns = root["yarns"_L1].toArray();
    const QJsonArray links = root["threads"_L1].toArray();
    if (yarns.size() > static_cast<qsizetype>(YarnSet::kMaxYarns) || links.size() > static_cast<qsizetype>(YarnSet::kMaxLinks))
        return corrupt();
    YarnSet set;
    for (const QJsonValue& entry : yarns) {
        Result<YarnSample> yarn = yarnFromJson(entry.toObject());
        if (!yarn)
            return yarn.error();
        set.yarns.push_back(std::move(yarn).value());
    }
    for (const QJsonValue& entry : links) {
        const QJsonObject object = entry.toObject();
        const std::optional<Rgba8> thread = colorFromHex(object["thread"_L1].toString().toStdString());
        if (!thread)
            return corrupt();
        set.links.push_back({*thread, object["yarn"_L1].toString().toStdString(), object["dyed"_L1].toBool()});
    }
    if (!checkYarnSet(set))
        return corrupt();
    return set;
}

Result<YarnSet> yarnsOf(const DocumentState& state)
{
    const auto found = state.extensions.find(kYarnExtension);
    return found == state.extensions.end() ? Result<YarnSet>(YarnSet{}) : readYarnSet(found->second.str());
}

void setYarns(DocumentState& state, const YarnSet& set)
{
    if (set == YarnSet{})
        state.extensions.erase(kYarnExtension);
    else
        state.extensions[kYarnExtension] = writeYarnSet(set);
}

} // namespace loom
