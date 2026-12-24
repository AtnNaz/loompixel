# The .loompixel project format, version 1.1

A project is one binary file: a header followed by chunks. All integers are
little-endian. Reader and writer: `src/fileio/ProjectFile.cpp`.

## Header, 16 bytes

| Offset | Size | Content |
|---|---|---|
| 0 | 8 | Signature `89 4C 50 58 0D 0A 1A 0A` (`\x89LPX\r\n\x1A\n`) |
| 8 | 2 | Major version, 1 |
| 10 | 2 | Minor version, 1 |
| 12 | 4 | Reserved, 0 |

## Chunks

| Size | Content |
|---|---|
| 4 | Type, ASCII |
| 4 | Flags. Bit 0: critical |
| 8 | Payload length |
| n | Payload |
| 4 | CRC-32 (as in zlib and PNG) of type, flags, length and payload |

There are three chunks, all critical. `META` comes first and occurs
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

Added in version 1.1, all optional:

| Key | Content |
|---|---|
| `layers[].group` | Group id as a string, `0` for none. Members of a group are adjacent |
| `groups` | Each has `id`, `name`, `visible`, `locked` and `opacity`, which multiplies that of its layers |
| `rapport` | `shiftMode` (`none`, `columns`, `rows`, `halfDrop`, `brick`), `shift` in pixels, `mirrorX`, `mirrorY`, and for viewing `preview`, `drawAcross`, `boundaries`, `repeatsX`, `repeatsY` |
| `colorways` | Each has `id`, `name`, `notes` and `mappings`, a list of `[from, to]` colours |
| `motifs` | Library motifs that were used: `id` and `name` |
| `extensions` | One JSON text per module, for example `production`. Modules define their content |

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
- `tests/data/format-1.0.loompixel` and `format-1.1.loompixel` are reference files
  that every future version has to open. Never regenerate them. Add another file when the format changes.

# The .loommotif package format, version 1.0

Passes on motifs of the library together with their details. Reader and writer:
`src/motifs/MotifPackage.cpp`. The file has the same structure as a project: a header
of 16 bytes and chunks with a checksum each, all integers little-endian.

The header differs in its signature, `89 4C 4D 54 0D 0A 1A 0A` (`\x89LMT\r\n\x1a\n`),
and in the version, 1.0.

Any number of `MOTF` chunks, one per motif, are followed by the empty chunk `DONE`.
Both are critical. A file without `DONE` is truncated and must be rejected. No chunk is
longer than 512 MB.

### MOTF

| Size | Content |
|---|---|
| 4 | Length of the details in bytes, at most 1 MB |
| n | Details, UTF-8 JSON |
| rest | The pixels, a PNG file with straight alpha and at most 8192 × 8192 pixels |

| Key | Content |
|---|---|
| `id` | UUID in lower case without braces, unique in the file |
| `name` | At most 200 characters |
| `category` | At most 100 characters, may be empty |
| `tags` | List of texts, at most 64 with 60 characters each |
| `collections` | Names of the collections the motif belongs to |
| `notes` | At most 10000 characters |
| `createdUtc` | ISO 8601 |

Only `id` is required. A reader shortens texts that are too long. On import a motif keeps
its id. If the library has a motif with the same id and the same pixels, it is skipped; if
the pixels differ, the imported motif gets a new id. Missing collections are created.

The compatibility rules of projects apply here, too.

## The library itself

`library/motifs` in the application's data folder holds `motifs.db`, an SQLite index
(schema: `src/motifs/MotifLibrary.cpp`), and `<id>.png` for the pixels of each motif.
`<id>.deleted` is a file whose deletion had not finished when the program ended. Opening
the library adds PNG files without an entry again, rereads files that were changed, and
hides entries whose file is missing until it is back.

# The .loommacro format, version 1

A macro: operations with their parameters, in the order in which they run. Reader and
writer: `src/macros/MacroFile.cpp`. The file is UTF-8 JSON, at most 64 MB:

```json
{
    "format": "loompixel-macro",
    "version": 1,
    "name": "Sixteen colours",
    "description": "",
    "steps": [
        {
            "operation": "colors.reduce",
            "enabled": true,
            "parameters": {
                "count": { "type": "integer", "value": 16 },
                "keep": { "type": "colors", "value": ["#FFFFFF"] }
            }
        }
    ]
}
```

| Key | Content |
|---|---|
| `format` | Always `loompixel-macro` |
| `version` | Whole number, 1 |
| `name` | 1 to 200 characters on one line, without spaces at the ends or double spaces |
| `description` | At most 10000 characters, may be empty |
| `steps` | At most 1000. May be empty |
| `steps[].operation` | Id of an operation |
| `steps[].enabled` | `false`: the step is kept, but does not run |
| `steps[].parameters` | Values by parameter id, at most 200 |

Ids have 1 to 100 characters: letters A to Z, digits, point, hyphen and underscore.

Every value states its type, because JSON does not distinguish 16 from 16.0:

| `type` | `value` |
|---|---|
| `bool` | `true` or `false` |
| `integer` | Whole number of 64 bits |
| `real` | Number |
| `text` | Text. Also single colours (`#RRGGBB` or `#RRGGBBAA`), the ids of choices, and encoded motifs and patterns |
| `colors` | List of at most 65536 colours |

All keys are required. A reader refuses a file with a missing key, an unknown key or a
value that does not fit its type. It accepts operations and parameters that it does not
know: such a step is marked and cannot run. Parameters that a step does not mention have
their default values. Any change to the format needs a new version number; readers refuse
versions that are newer than theirs.

`library/macros` in the application's data folder holds the user's macros, one file each.
