#include "motifs/MotifPackage.h"

#include "fileio/Crc32.h"
#include "files/SaveFile.h"
#include "motifs/Motif.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QtEndian>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

namespace loom::motif_package {
namespace {

using namespace Qt::StringLiterals;

constexpr char kMagic[8] = {'\x89', 'L', 'M', 'T', '\r', '\n', '\x1A', '\n'};
constexpr qint64 kHeaderSize = 16;
constexpr qint64 kChunkHeaderSize = 16;
constexpr quint32 kCritical = 1;
constexpr qint64 kMaxDetailsSize = 1024 * 1024;
constexpr qint64 kMaxChunkSize = qint64{512} * 1024 * 1024;
constexpr qsizetype kMaxCollections = 100;

Error corrupt(const QString& detail)
{
    return {ErrorCode::CorruptData, u"The motif package is damaged: %1."_s.arg(detail).toStdString()};
}

template <typename T>
void append(QByteArray& out, T value)
{
    const T little = qToLittleEndian(value);
    out.append(reinterpret_cast<const char*>(&little), sizeof little);
}

template <typename T>
T readAt(const QByteArray& data, qsizetype offset)
{
    return qFromLittleEndian<T>(data.constData() + offset);
}

bool writeChunk(QIODevice& device, const char (&type)[5], const QByteArray& payload)
{
    QByteArray header(type, 4);
    append<quint32>(header, kCritical);
    append<quint64>(header, static_cast<quint64>(payload.size()));
    Crc32 crc;
    crc.add(header.constData(), static_cast<std::size_t>(header.size()));
    crc.add(payload.constData(), static_cast<std::size_t>(payload.size()));
    QByteArray trailer;
    append<quint32>(trailer, crc.value());
    return device.write(header) == header.size() && device.write(payload) == payload.size()
        && device.write(trailer) == trailer.size();
}

/// Grows the buffer as data arrives, so that a forged length cannot allocate
/// more than the file holds.
bool readExactly(QIODevice& device, qint64 size, QByteArray& out)
{
    constexpr qint64 kStep = 16 * 1024 * 1024;
    out.clear();
    while (out.size() < size) {
        const QByteArray part = device.read(std::min(kStep, size - out.size()));
        if (part.isEmpty())
            return false;
        out.append(part);
    }
    return true;
}

QStringList strings(const QJsonValue& value, qsizetype limit)
{
    QStringList result;
    for (const QJsonValue& entry : value.toArray()) {
        if (entry.isString() && result.size() < limit)
            result << entry.toString();
    }
    return result;
}

Result<NewMotif> parseMotif(const QByteArray& payload)
{
    if (payload.size() < 4)
        return corrupt(u"a motif is incomplete"_s);
    const qint64 length = readAt<quint32>(payload, 0);
    if (length > kMaxDetailsSize || length > payload.size() - 4)
        return corrupt(u"a motif is incomplete"_s);
    const QJsonDocument json = QJsonDocument::fromJson(payload.mid(4, length));
    if (!json.isObject())
        return corrupt(u"the details of a motif are not valid JSON"_s);
    const QJsonObject object = json.object();
    NewMotif motif;
    motif.id = object[u"id"_s].toString();
    if (!isMotifId(motif.id))
        return corrupt(u"a motif has no valid id"_s);
    motif.details = cleanMotifDetails({object[u"name"_s].toString(), object[u"category"_s].toString(),
                                       strings(object[u"tags"_s], 1000), object[u"notes"_s].toString()});
    for (const QString& name : strings(object[u"collections"_s], kMaxCollections)) {
        if (const QString clean = cleanMotifText(name, kMaxMotifNameLength); !clean.isEmpty())
            motif.collections << clean;
    }
    motif.createdUtc = object[u"createdUtc"_s].toString();
    motif.png = payload.mid(4 + length);
    if (const Result<PixelImage> image = decodeMotifPng(motif.png); !image)
        return image.error();
    return motif;
}

} // namespace

Status save(const MotifLibrary& library, const QStringList& ids, const QString& path)
{
    SaveFile file(path);
    const auto writeError = [&file] {
        return Error{ErrorCode::WriteFailed, u"Could not write the package: %1"_s.arg(file.errorString()).toStdString()};
    };
    if (!file.open(QIODevice::WriteOnly))
        return writeError();
    QByteArray header(kMagic, sizeof kMagic);
    append<quint16>(header, kFormatMajor);
    append<quint16>(header, kFormatMinor);
    append<quint32>(header, 0);
    if (file.write(header) != header.size())
        return writeError();
    for (const QString& id : ids) {
        const Result<MotifInfo> info = library.info(id);
        if (!info)
            return info.error();
        const Result<QStringList> collections = library.collectionsOf(id);
        if (!collections)
            return collections.error();
        const Result<QByteArray> png = library.png(id);
        if (!png)
            return png.error();
        const MotifDetails& details = info.value().details;
        const QByteArray json = QJsonDocument(QJsonObject{
                                                  {u"id"_s, id},
                                                  {u"name"_s, details.name},
                                                  {u"category"_s, details.category},
                                                  {u"tags"_s, QJsonArray::fromStringList(details.tags)},
                                                  {u"collections"_s, QJsonArray::fromStringList(collections.value())},
                                                  {u"notes"_s, details.notes},
                                                  {u"createdUtc"_s, info.value().createdUtc},
                                              })
                                    .toJson(QJsonDocument::Compact);
        QByteArray payload;
        append<quint32>(payload, static_cast<quint32>(json.size()));
        payload += json;
        payload += png.value();
        if (!writeChunk(file, "MOTF", payload))
            return writeError();
    }
    if (!writeChunk(file, "DONE", {}) || !file.commit())
        return writeError();
    return okStatus();
}

Result<QList<NewMotif>> read(QIODevice& device)
{
    QByteArray header;
    if (!readExactly(device, kHeaderSize, header) || std::memcmp(header.constData(), kMagic, sizeof kMagic) != 0)
        return Error{ErrorCode::UnsupportedFormat, "This is not a LoomPixel motif package."};
    if (readAt<quint16>(header, 8) != kFormatMajor)
        return Error{ErrorCode::UnsupportedVersion, "The motif package was written by a newer version of LoomPixel."};

    QList<NewMotif> motifs;
    QSet<QString> ids;
    for (;;) {
        QByteArray chunk;
        if (!readExactly(device, kChunkHeaderSize, chunk))
            return corrupt(u"it ends too early"_s);
        const QByteArray type = chunk.left(4);
        const quint64 length = readAt<quint64>(chunk, 8);
        if (length > static_cast<quint64>(kMaxChunkSize))
            return corrupt(u"a block has an impossible size"_s);
        QByteArray payload;
        QByteArray trailer;
        if (!readExactly(device, static_cast<qint64>(length), payload) || !readExactly(device, 4, trailer))
            return corrupt(u"it ends too early"_s);
        Crc32 crc;
        crc.add(chunk.constData(), static_cast<std::size_t>(chunk.size()));
        crc.add(payload.constData(), static_cast<std::size_t>(payload.size()));
        if (crc.value() != readAt<quint32>(trailer, 0))
            return corrupt(u"a checksum does not match"_s);

        if (type == "DONE")
            return motifs;
        if (type == "MOTF") {
            Result<NewMotif> motif = parseMotif(payload);
            if (!motif)
                return motif.error();
            if (ids.contains(motif.value().id))
                return corrupt(u"it lists a motif twice"_s);
            ids.insert(motif.value().id);
            motifs << std::move(motif).value();
        } else if ((readAt<quint32>(chunk, 4) & kCritical) != 0) {
            return Error{ErrorCode::UnsupportedVersion,
                         "The motif package needs a newer version of LoomPixel."};
        }
    }
}

Result<Imported> load(MotifLibrary& library, const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return Error{ErrorCode::ReadFailed, file.errorString().toStdString()};
    const Result<QList<NewMotif>> motifs = read(file);
    if (!motifs)
        return motifs.error();
    Imported result;
    QList<NewMotif> wanted;
    for (const NewMotif& motif : motifs.value()) {
        if (const Result<PixelImage> own = library.image(motif.id)) {
            const Result<PixelImage> theirs = decodeMotifPng(motif.png);
            if (theirs && theirs.value() == own.value()) {
                ++result.alreadyThere;
                continue;
            }
        }
        wanted << motif;
    }
    const Result<QStringList> added = library.add(wanted);
    if (!added)
        return added.error();
    result.added = added.value();
    return result;
}

bool isPackagePath(const QString& path)
{
    return QFileInfo(path).suffix().compare(u"loommotif"_s, Qt::CaseInsensitive) == 0;
}

} // namespace loom::motif_package
