# The .loompixel project format, version 1.0

A project is one binary file: a header followed by chunks. All integers are
little-endian. Reader and writer: `src/fileio/ProjectFile.cpp`.

## Header, 16 bytes

| Offset | Size | Content |
|---|---|---|
| 0 | 8 | Signature `89 4C 50 58 0D 0A 1A 0A` (`\x89LPX\r\n\x1A\n`) |
| 8 | 2 | Major version, 1 |
| 10 | 2 | Minor version, 0 |
| 12 | 4 | Reserved, 0 |

## Chunks

| Size | Content |
|---|---|
| 4 | Type, ASCII |
| 4 | Flags. Bit 0: critical |
| 8 | Payload length |
| n | Payload |
| 4 | CRC-32 (as in zlib and PNG) of type, flags, length and payload |

Version 1.0 defines three chunks, all critical. `META` comes first and occurs
once, any number of `TILE` chunks follow, and `DONE`, which is empty, ends the
file. A file without `DONE` is truncated and must be rejected.

### META

UTF-8 JSON:

| Key | Content |
|---|---|
| `generator` | Program name, for information |
| `canvas` | `width` and `height` in pixels, 1 to 32768 |
| `tileSize` | 128 |
| `layers` | Bottom to top. Each has `id` (decimal string, unique, not 0), `name`, `visible`, `locked`, `opacity` (0 to 1), `blendMode` (`normal`) and `metadata` (string to string) |
| `activeLayer` | Layer id as a string |
| `properties` | `pixelsPerInchX`, `pixelsPerInchY` and `unit` (`mm`, `cm`, `m` or `in`) |
| `palette` | `name` and `entries`, each with `color` (`#RRGGBB` or `#RRGGBBAA`) and `name` |
| `metadata` | `title`, `author`, `notes` and `createdUtc` (ISO 8601) |

Physical size is not stored: it follows from pixels and density.

### TILE

One 128 × 128 pixel tile of one layer. Missing tiles are fully transparent.

| Size | Content |
|---|---|
| 8 | Layer id |
| 4 | Column, signed |
| 4 | Row, signed |
| 1 | Encoding |
| n | Data |

| Encoding | Data |
|---|---|
| 0, raw | 65536 bytes: rows from top to bottom, each pixel R, G, B, A |
| 1, deflate | Uncompressed size as a **big-endian** 32-bit integer (always 65536), then a zlib stream of the raw data |
| 2, solid | One R, G, B, A pixel that fills the tile |

Colours are 8-bit sRGB with straight alpha. Pixels of edge tiles that lie outside
the canvas have no meaning and must be ignored.

## Compatibility

- A reader accepts every minor version of its major version. For a newer minor
  version it warns that saving will drop what it does not know.
- Unknown chunks are skipped unless they are critical; then the file is refused.
- A change that old readers would misinterpret needs a new major version, and
  LoomPixel must keep reading the previous ones.
- `tests/data/format-1.0.loompixel` is a reference file that every future version
  has to open. Never regenerate it. Add another file when the format changes.
