#include "fileio/ProjectFile.h"

#include "core/Parallel.h"
#include "document/Document.h"
#include "fileio/Crc32.h"
#include "files/SaveFile.h"

#include <QByteArray>
#include <QFile>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace loom::project {
namespace {

using namespace Qt::StringLiterals;

// PNG-style signature: catches text-mode transfers and truncation early.
constexpr char kMagic[8] = {'\x89', 'L', 'P', 'X', '\r', '\n', '\x1A', '\n'};
constexpr qint64 kHeaderSize = 16;
constexpr qint64 kChunkHeaderSize = 16;
constexpr quint32 kCritical = 1;
constexpr qint64 kMaxManifestSize = 64 * 1024 * 1024;
constexpr qsizetype kTileRecordHeader = 17;
constexpr qint64 kMaxTileRecord = kTileRecordHeader + static_cast<qint64>(kTileBytes) * 2;
constexpr std::size_t kTilesPerBatch = 256;
constexpr int kCompressionLevel = 3;
constexpr std::size_t kMaxLayers = 4096;

enum TileEncoding : quint8 { Raw = 0, Deflate = 1, Solid = 2 };

Error corrupt(const QString& detail)
{
    return {ErrorCode::CorruptData, u"The project file is damaged: %1."_s.arg(detail).toStdString()};
}

Error writeError(const QIODevice& device)
{
    return {ErrorCode::WriteFailed, u"Could not write the project: %1"_s.arg(device.errorString()).toStdString()};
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

QString text(const std::string& s) { return QString::fromStdString(s); }

// ------------------------------------------------------------------ writing

bool writeChunk(QIODevice& device, const char (&type)[5], quint32 flags, const QByteArray& payload)
{
    QByteArray header(type, 4);
    append<quint32>(header, flags);
    append<quint64>(header, static_cast<quint64>(payload.size()));
    Crc32 crc;
    crc.add(header.constData(), static_cast<std::size_t>(header.size()));
    crc.add(payload.constData(), static_cast<std::size_t>(payload.size()));
    QByteArray trailer;
    append<quint32>(trailer, crc.value());
    return device.write(header) == header.size() && device.write(payload) == payload.size()
        && device.write(trailer) == trailer.size();
}

QByteArray encodeTile(LayerId layer, TileCoord coord, const Tile& tile)
{
    QByteArray out;
    append<quint64>(out, layer);
    append<qint32>(out, coord.x);
    append<qint32>(out, coord.y);

    const Rgba8 first = tile.pixels.front();
    if (std::all_of(tile.pixels.begin(), tile.pixels.end(), [first](Rgba8 c) { return c == first; })) {
        out.append(static_cast<char>(Solid));
        out.append(reinterpret_cast<const char*>(&first), sizeof first);
        return out;
    }
    const auto* bytes = reinterpret_cast<const uchar*>(tile.pixels.data());
    const QByteArray packed = qCompress(bytes, static_cast<qsizetype>(kTileBytes), kCompressionLevel);
    if (!packed.isEmpty() && packed.size() < static_cast<qsizetype>(kTileBytes)) {
        out.append(static_cast<char>(Deflate));
        out.append(packed);
    } else {
        out.append(static_cast<char>(Raw));
        out.append(reinterpret_cast<const char*>(bytes), static_cast<qsizetype>(kTileBytes));
    }
    return out;
}

QString shiftName(RapportShift shift)
{
    switch (shift) {
    case RapportShift::None: return u"none"_s;
    case RapportShift::Columns: return u"columns"_s;
    case RapportShift::Rows: return u"rows"_s;
    case RapportShift::HalfDrop: return u"halfDrop"_s;
    case RapportShift::Brick: return u"brick"_s;
    }
    return u"none"_s;
}

QJsonObject manifestFor(const DocumentState& state)
{
    QJsonArray layers;
    for (const Layer& layer : state.layers) {
        QJsonObject metadata;
        for (const auto& [key, value] : layer.metadata)
            metadata.insert(text(key), text(value));
        layers.append(QJsonObject{
            {u"id"_s, QString::number(layer.id)}, // 64-bit: a JSON number would lose precision
            {u"name"_s, text(layer.name)},
            {u"group"_s, QString::number(layer.group)},
            {u"visible"_s, layer.visible},
            {u"locked"_s, layer.locked},
            {u"opacity"_s, static_cast<double>(layer.opacity)},
            {u"blendMode"_s, u"normal"_s},
            {u"metadata"_s, metadata},
        });
    }
    QJsonArray groups;
    for (const LayerGroup& group : state.groups) {
        groups.append(QJsonObject{{u"id"_s, QString::number(group.id)},
                                  {u"name"_s, text(group.name)},
                                  {u"visible"_s, group.visible},
                                  {u"locked"_s, group.locked},
                                  {u"opacity"_s, static_cast<double>(group.opacity)}});
    }
    const RapportSettings& r = state.rapport;
    const QJsonObject rapport{{u"preview"_s, r.preview},          {u"drawAcross"_s, r.drawAcross},
                              {u"boundaries"_s, r.showBoundaries}, {u"shiftMode"_s, shiftName(r.shiftMode)},
                              {u"shift"_s, r.shift},              {u"mirrorX"_s, r.mirrorX},
                              {u"mirrorY"_s, r.mirrorY},          {u"repeatsX"_s, r.repeatsX},
                              {u"repeatsY"_s, r.repeatsY}};
    QJsonArray colorways;
    for (const Colorway& colorway : state.colorways) {
        QJsonArray mappings;
        for (const ColorMapping& mapping : colorway.mappings)
            mappings.append(QJsonArray{text(toHex(mapping.from)), text(toHex(mapping.to))});
        colorways.append(QJsonObject{{u"id"_s, QString::number(colorway.id)},
                                     {u"name"_s, text(colorway.name)},
                                     {u"notes"_s, text(colorway.notes)},
                                     {u"mappings"_s, mappings}});
    }
    QJsonArray motifs;
    for (const MotifReference& motif : state.motifs)
        motifs.append(QJsonObject{{u"id"_s, text(motif.id)}, {u"name"_s, text(motif.name)}});
    QJsonObject extensions;
    for (const auto& [module, json] : state.extensions)
        extensions.insert(text(module), text(json.str()));

    QJsonArray entries;
    for (const PaletteEntry& entry : state.palette.entries)
        entries.append(QJsonObject{{u"color"_s, text(toHex(entry.color))}, {u"name"_s, text(entry.name)}});

    const std::string_view unit = unitSymbol(state.properties.unit);
    return {
        {u"generator"_s, u"LoomPixel"_s},
        {u"canvas"_s, QJsonObject{{u"width"_s, state.size.width}, {u"height"_s, state.size.height}}},
        {u"tileSize"_s, kTileSize},
        {u"layers"_s, layers},
        {u"groups"_s, groups},
        {u"rapport"_s, rapport},
        {u"colorways"_s, colorways},
        {u"motifs"_s, motifs},
        {u"extensions"_s, extensions},
        {u"activeLayer"_s, QString::number(state.activeLayer)},
        {u"properties"_s,
         QJsonObject{{u"pixelsPerInchX"_s, state.properties.pixelsPerInchX},
                     {u"pixelsPerInchY"_s, state.properties.pixelsPerInchY},
                     {u"unit"_s, QString::fromUtf8(unit.data(), static_cast<qsizetype>(unit.size()))}}},
        {u"palette"_s, QJsonObject{{u"name"_s, text(state.palette.name)}, {u"entries"_s, entries}}},
        {u"metadata"_s,
         QJsonObject{{u"title"_s, text(state.metadata.title)},
                     {u"author"_s, text(state.metadata.author)},
                     {u"notes"_s, text(state.metadata.notes)},
                     {u"createdUtc"_s, text(state.metadata.createdUtc)}}},
    };
}

// ------------------------------------------------------------------ reading

struct Chunk {
    QByteArray type;
    quint32 flags = 0;
    QByteArray payload;
};

/// Reads exactly `size` bytes; fails on a short read. Grows the buffer as data
/// arrives so that a forged length cannot allocate more than the file holds.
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

Result<Chunk> readChunk(QIODevice& device)
{
    QByteArray header;
    if (!readExactly(device, kChunkHeaderSize, header))
        return corrupt(u"it ends too early"_s);
    Chunk chunk;
    chunk.type = header.left(4);
    chunk.flags = readAt<quint32>(header, 4);
    const quint64 length = readAt<quint64>(header, 8);
    if (length > static_cast<quint64>(std::numeric_limits<qint32>::max()))
        return corrupt(u"a block has an impossible size"_s);
    const auto size = static_cast<qint64>(length);
    if ((chunk.type == "META" && size > kMaxManifestSize) || (chunk.type == "TILE" && size > kMaxTileRecord))
        return corrupt(u"a block has an impossible size"_s);

    QByteArray trailer;
    if (!readExactly(device, size, chunk.payload) || !readExactly(device, 4, trailer))
        return corrupt(u"it ends too early"_s);
    Crc32 crc;
    crc.add(header.constData(), static_cast<std::size_t>(header.size()));
    crc.add(chunk.payload.constData(), static_cast<std::size_t>(chunk.payload.size()));
    if (crc.value() != readAt<quint32>(trailer, 0))
        return corrupt(u"a checksum does not match"_s);
    return chunk;
}

Result<DocumentState> parseManifest(const QByteArray& json, QStringList& warnings)
{
    QJsonParseError parseError;
    const QJsonDocument parsed = QJsonDocument::fromJson(json, &parseError);
    if (!parsed.isObject())
        return corrupt(u"the manifest is not valid JSON"_s);
    const QJsonObject root = parsed.object();

    if (root[u"tileSize"_s].toInt() != kTileSize)
        return Error{ErrorCode::UnsupportedFormat, "The project uses a tile size this version cannot read."};

    DocumentState state;
    const QJsonObject canvas = root[u"canvas"_s].toObject();
    state.size = {canvas[u"width"_s].toInt(), canvas[u"height"_s].toInt()};
    if (state.size.isEmpty())
        return corrupt(u"the canvas has no valid size"_s);
    if (state.size.width > kMaxCanvasDimension || state.size.height > kMaxCanvasDimension) {
        return Error{ErrorCode::LimitExceeded,
                     u"The canvas is larger than %1 pixels per side."_s.arg(kMaxCanvasDimension).toStdString()};
    }

    const QJsonArray layers = root[u"layers"_s].toArray();
    if (layers.isEmpty() || static_cast<std::size_t>(layers.size()) > kMaxLayers)
        return corrupt(u"the layer list is not valid"_s);
    // Checked before any layer exists: a tiny file could ask for gigabytes.
    if (!fitsTileBudget(state.size, static_cast<std::size_t>(layers.size())))
        return Error{ErrorCode::LimitExceeded, "The project has too many layers for its canvas size."};
    std::set<LayerId> ids;
    for (const QJsonValue& value : layers) {
        const QJsonObject object = value.toObject();
        Layer layer;
        bool idOk = false;
        layer.id = object[u"id"_s].toString().toULongLong(&idOk);
        if (!idOk || layer.id == 0 || !ids.insert(layer.id).second)
            return corrupt(u"a layer has no unique id"_s);
        layer.name = object[u"name"_s].toString().toStdString();
        layer.group = object[u"group"_s].toString().toULongLong();
        layer.visible = object[u"visible"_s].toBool(true);
        layer.locked = object[u"locked"_s].toBool(false);
        layer.opacity = static_cast<float>(std::clamp(object[u"opacity"_s].toDouble(1.0), 0.0, 1.0));
        if (const QString mode = object[u"blendMode"_s].toString(u"normal"_s); mode != "normal"_L1) {
            warnings << u"Layer \"%1\" uses the unknown blend mode \"%2\" and is shown as normal."_s.arg(
                text(layer.name), mode);
        }
        const QJsonObject metadata = object[u"metadata"_s].toObject();
        for (auto it = metadata.begin(); it != metadata.end(); ++it)
            layer.metadata.emplace(it.key().toStdString(), it.value().toString().toStdString());
        layer.pixels = TileGrid(state.size);
        state.layers.push_back(std::move(layer));
    }
    // Added in format 1.1; all of it is absent from older files.
    for (const QJsonValue& value : root[u"groups"_s].toArray()) {
        LayerGroup group;
        group.id = value[u"id"_s].toString().toULongLong();
        group.name = value[u"name"_s].toString().toStdString();
        group.visible = value[u"visible"_s].toBool(true);
        group.locked = value[u"locked"_s].toBool(false);
        group.opacity = static_cast<float>(std::clamp(value[u"opacity"_s].toDouble(1.0), 0.0, 1.0));
        state.groups.push_back(std::move(group));
    }
    const QJsonObject rapport = root[u"rapport"_s].toObject();
    const auto bounded = [&rapport](const QString& key, int fallback, int low, int high) {
        return std::clamp(rapport[key].toInt(fallback), low, high);
    };
    state.rapport.preview = rapport[u"preview"_s].toBool(false);
    state.rapport.drawAcross = rapport[u"drawAcross"_s].toBool(false);
    state.rapport.showBoundaries = rapport[u"boundaries"_s].toBool(true);
    for (const RapportShift shift : {RapportShift::Columns, RapportShift::Rows, RapportShift::HalfDrop, RapportShift::Brick}) {
        if (rapport[u"shiftMode"_s].toString() == shiftName(shift))
            state.rapport.shiftMode = shift;
    }
    state.rapport.shift = bounded(u"shift"_s, 0, -kMaxCanvasDimension, kMaxCanvasDimension);
    state.rapport.mirrorX = rapport[u"mirrorX"_s].toBool(false);
    state.rapport.mirrorY = rapport[u"mirrorY"_s].toBool(false);
    state.rapport.repeatsX = bounded(u"repeatsX"_s, 3, 1, RapportSettings::kMaxRepeats);
    state.rapport.repeatsY = bounded(u"repeatsY"_s, 3, 1, RapportSettings::kMaxRepeats);
    for (const QJsonValue& value : root[u"colorways"_s].toArray()) {
        Colorway colorway;
        colorway.id = value[u"id"_s].toString().toULongLong();
        colorway.name = value[u"name"_s].toString().toStdString();
        colorway.notes = value[u"notes"_s].toString().toStdString();
        for (const QJsonValue& pair : value[u"mappings"_s].toArray()) {
            const auto from = colorFromHex(pair[0].toString().toStdString());
            const auto to = colorFromHex(pair[1].toString().toStdString());
            if (from && to)
                colorway.mappings.push_back({*from, *to});
            else
                warnings << u"A colour of the colourway \"%1\" is not valid and was skipped."_s.arg(text(colorway.name));
        }
        state.colorways.push_back(std::move(colorway));
    }
    for (const QJsonValue& value : root[u"motifs"_s].toArray())
        state.motifs.push_back({value[u"id"_s].toString().toStdString(), value[u"name"_s].toString().toStdString()});
    const QJsonObject extensions = root[u"extensions"_s].toObject();
    for (auto it = extensions.begin(); it != extensions.end(); ++it)
        state.extensions.emplace(it.key().toStdString(), it.value().toString().toStdString());

    state.activeLayer = root[u"activeLayer"_s].toString().toULongLong();
    if (!state.findLayer(state.activeLayer))
        state.activeLayer = state.layers.back().id;

    const QJsonObject properties = root[u"properties"_s].toObject();
    const auto density = [&](const QString& key) {
        const double v = properties[key].toDouble(0.0);
        if (std::isfinite(v) && v > 0.0)
            return v;
        warnings << u"The pixel density was missing or invalid and was reset to the default."_s;
        return DesignProperties{}.pixelsPerInchX;
    };
    state.properties.pixelsPerInchX = density(u"pixelsPerInchX"_s);
    state.properties.pixelsPerInchY = density(u"pixelsPerInchY"_s);
    state.properties.unit
        = unitFromSymbol(properties[u"unit"_s].toString().toStdString()).value_or(DesignProperties{}.unit);

    const QJsonObject palette = root[u"palette"_s].toObject();
    state.palette.name = palette[u"name"_s].toString().toStdString();
    for (const QJsonValue& value : palette[u"entries"_s].toArray()) {
        const std::optional<Rgba8> color = colorFromHex(value[u"color"_s].toString().toStdString());
        if (color)
            state.palette.entries.push_back({*color, value[u"name"_s].toString().toStdString()});
        else
            warnings << u"A palette entry has no valid colour and was skipped."_s;
    }

    const QJsonObject metadata = root[u"metadata"_s].toObject();
    state.metadata = {metadata[u"title"_s].toString().toStdString(), metadata[u"author"_s].toString().toStdString(),
                      metadata[u"notes"_s].toString().toStdString(),
                      metadata[u"createdUtc"_s].toString().toStdString()};
    if (!isValidState(state))
        return corrupt(u"its layers or groups contradict each other"_s);
    return state;
}

std::shared_ptr<Tile> decodeTile(const QByteArray& record)
{
    const auto encoding = static_cast<quint8>(record[16]);
    const QByteArrayView data = QByteArrayView(record).sliced(kTileRecordHeader);
    constexpr auto kSize = static_cast<qsizetype>(kTileBytes);
    auto tile = std::make_shared<Tile>();
    switch (encoding) {
    case Raw:
        if (data.size() != kSize)
            return nullptr;
        std::memcpy(tile->pixels.data(), data.data(), kTileBytes);
        return tile;
    case Deflate: {
        // qUncompress allocates whatever its 4-byte size prefix asks for.
        if (data.size() < 4 || qFromBigEndian<quint32>(data.data()) != kTileBytes)
            return nullptr;
        const QByteArray pixels = qUncompress(reinterpret_cast<const uchar*>(data.data()), data.size());
        if (pixels.size() != kSize)
            return nullptr;
        std::memcpy(tile->pixels.data(), pixels.constData(), kTileBytes);
        return tile;
    }
    case Solid: {
        Rgba8 color;
        if (data.size() != sizeof color)
            return nullptr;
        std::memcpy(&color, data.data(), sizeof color);
        tile->pixels.fill(color);
        return tile;
    }
    default: return nullptr;
    }
}

/// Decodes a batch in parallel and stores the tiles in their layers. Solid
/// tiles of one colour share memory, as they do after TileGrid::fill().
Status storeTiles(std::vector<QByteArray>& records, DocumentState& state, std::map<quint32, TilePtr>& solids)
{
    std::vector<TilePtr> tiles(records.size());
    parallelFor(records.size(), [&](std::size_t i) { tiles[i] = decodeTile(records[i]); });
    for (std::size_t i = 0; i < records.size(); ++i) {
        const QByteArray& record = records[i];
        Layer* layer = state.findLayer(readAt<quint64>(record, 0));
        const TileCoord coord{readAt<qint32>(record, 8), readAt<qint32>(record, 12)};
        if (!tiles[i] || !layer || !layer->pixels.containsTile(coord))
            return corrupt(u"a pixel block is not valid"_s);
        if (static_cast<quint8>(record[16]) == Solid)
            tiles[i] = solids.try_emplace(readAt<quint32>(record, kTileRecordHeader), tiles[i]).first->second;
        layer->pixels.setTile(coord, std::move(tiles[i]));
    }
    records.clear();
    return okStatus();
}

} // namespace

Status write(const DocumentState& state, QIODevice& device)
{
    QByteArray header(kMagic, sizeof kMagic);
    append<quint16>(header, kFormatMajor);
    append<quint16>(header, kFormatMinor);
    append<quint32>(header, 0);
    if (device.write(header) != header.size())
        return writeError(device);

    const QByteArray manifest = QJsonDocument(manifestFor(state)).toJson(QJsonDocument::Compact);
    if (!writeChunk(device, "META", kCritical, manifest))
        return writeError(device);

    struct Source {
        LayerId layer;
        TileCoord coord;
        const Tile* tile;
    };
    std::vector<Source> sources;
    for (const Layer& layer : state.layers) {
        for (int y = 0; y < layer.pixels.rows(); ++y) {
            for (int x = 0; x < layer.pixels.columns(); ++x) {
                if (const Tile* tile = layer.pixels.tileData({x, y}))
                    sources.push_back({layer.id, {x, y}, tile});
            }
        }
    }
    std::vector<QByteArray> encoded;
    for (std::size_t begin = 0; begin < sources.size(); begin += kTilesPerBatch) {
        encoded.assign(std::min(kTilesPerBatch, sources.size() - begin), {});
        parallelFor(encoded.size(), [&](std::size_t i) {
            const Source& source = sources[begin + i];
            encoded[i] = encodeTile(source.layer, source.coord, *source.tile);
        });
        for (const QByteArray& record : encoded) {
            if (!writeChunk(device, "TILE", kCritical, record))
                return writeError(device);
        }
    }
    if (!writeChunk(device, "DONE", kCritical, {}))
        return writeError(device);
    return okStatus();
}

Result<Loaded> read(QIODevice& device)
{
    QByteArray header;
    if (!readExactly(device, kHeaderSize, header) || std::memcmp(header.constData(), kMagic, sizeof kMagic) != 0)
        return Error{ErrorCode::UnsupportedFormat, "This is not a LoomPixel project."};
    const int major = readAt<quint16>(header, 8);
    const int minor = readAt<quint16>(header, 10);
    if (major != kFormatMajor) {
        return Error{ErrorCode::UnsupportedVersion,
                     u"The project uses format version %1.%2; this version of LoomPixel reads version %3."_s.arg(major)
                         .arg(minor)
                         .arg(kFormatMajor)
                         .toStdString()};
    }

    Loaded loaded;
    if (minor > kFormatMinor) {
        loaded.warnings << u"The project was saved by a newer version of LoomPixel. "
                           u"Information unknown to this version will be lost if you save it."_s;
    }

    bool haveManifest = false;
    std::vector<QByteArray> records;
    std::map<quint32, TilePtr> solids;
    for (;;) {
        Result<Chunk> next = readChunk(device);
        if (!next)
            return next.error();
        Chunk& chunk = next.value();
        if (chunk.type == "META") {
            if (haveManifest)
                return corrupt(u"it has two manifests"_s);
            Result<DocumentState> state = parseManifest(chunk.payload, loaded.warnings);
            if (!state)
                return state.error();
            loaded.state = std::move(state).value();
            haveManifest = true;
        } else if (!haveManifest) {
            return corrupt(u"the manifest is missing"_s);
        } else if (chunk.type == "TILE") {
            if (chunk.payload.size() < kTileRecordHeader)
                return corrupt(u"a pixel block is not valid"_s);
            records.push_back(std::move(chunk.payload));
            if (records.size() == kTilesPerBatch) {
                if (Status stored = storeTiles(records, loaded.state, solids); !stored)
                    return stored.error();
            }
        } else if (chunk.type == "DONE") {
            if (Status stored = storeTiles(records, loaded.state, solids); !stored)
                return stored.error();
            return loaded;
        } else if ((chunk.flags & kCritical) != 0) {
            return Error{ErrorCode::UnsupportedVersion,
                         "The project needs a feature this version of LoomPixel does not have."};
        }
        // Other optional chunks come from newer versions and are skipped.
    }
}

Status save(const DocumentState& state, const QString& path, bool keepBackup)
{
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return writeError(file);
    if (Status written = write(state, file); !written)
        return written; // the destructor discards the temporary file
    if (keepBackup && QFile::exists(path)) {
        // Copied, not renamed: at no moment is there no project under its name.
        const QString backup = path + u".bak"_s;
        const QString fresh = backup + u".new"_s;
        QFile::remove(fresh);
        if (!QFile::copy(path, fresh))
            return Error{ErrorCode::WriteFailed, "The backup copy could not be written, so the project was not saved."};
        QFile::remove(backup);
        QFile::rename(fresh, backup);
    }
    if (!file.commit())
        return writeError(file);
    return okStatus();
}

Result<Loaded> load(const QString& path)
{
    QFile file(path);
    if (!file.exists())
        return Error{ErrorCode::FileNotFound, "The file does not exist."};
    if (!file.open(QIODevice::ReadOnly))
        return Error{ErrorCode::ReadFailed, file.errorString().toStdString()};
    return read(file);
}

} // namespace loom::project
