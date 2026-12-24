# Weaving: lift plans, data and exporters

The module `src/textile` turns a design into a lift plan. Its engine (`loom_textile`)
uses no Qt; JSON, PNG and the libraries are in `loom_textile_files`.

## Conventions

These hold everywhere: in memory, in the user interface and in exported files.

- **End** (warp thread) *n* is column *n* of the plan, counted from the left edge of
  the design. **Pick** (weft thread) *n* is row *n*, counted from the top edge.
- A set mark (1) means **warp up**: the end lies above the pick and shows on the face
  of the cloth. A cleared mark (0) means that the weft shows.
- Code counts from 0. The user interface, CSV and WIF count from 1.
- A plan holds one repeat. The repeat goes on beyond every edge, so floats are
  measured across the edges.

`endsPerPixel` and `picksPerPixel` say how many threads one design pixel becomes. A plan
has at most 32768 ends and 32768 picks.

### Which weave goes where

Every colour of the flattened design can have a weave; the match is exact, including
alpha. Transparent pixels and colours without a weave get the ground weave.

- **Origin "cloth"**: mark (e, p) of the plan is mark (e mod ends, p mod picks) of the
  weave. Equal weaves stay in step between areas. The weave repeats should divide the
  design, or they break at its edges; *Fit Size to Weaves* proposes sizes.
- **Origin "area"**: the weave begins at the top-left corner of the rectangle around
  each connected area of one colour. Pixels that touch only at a corner are not
  connected. An area that crosses the edge of the design counts as two areas.

### Memory

`LiftPlan` keeps blocks of 64 × 64 bits and stores equal blocks once. Weaves repeat, so
large plans usually take a few megabytes; the upper bound is about 130 MB.

## The data in a project

`DocumentState::extensions["textile"]` is one JSON object. `readTextileData()` refuses it
as a whole if anything in it is not valid; the design itself can still be edited, and the
data stays in the file until the user resets it. Missing members have defaults.

| Key | Content |
|---|---|
| `version` | 1. A higher number is refused, not guessed at |
| `endsPerCm`, `picksPerCm` | Densities, 0.01 to 1000 |
| `endsPerPixel`, `picksPerPixel` | 1 to 16 |
| `hooks` | Hooks the harness uses for one repeat; 0: one per end |
| `repeatsAcross` | Repeats of the design across the cloth |
| `warp`, `weft` | Colour sequences: a list of `color` (`#RRGGBB`) and `count` |
| `origin` | `cloth` or `area` |
| `groundWeave` | Id of a weave |
| `weaves` | Own weaves: `id`, `name` and `draft`, picks from top to bottom as `10/01` |
| `assignments` | `color` and `weave` (id of a preset or of an own weave) |
| `machine` | The machine profile. 0 means "not checked" |

Preset ids are stable. Weaves from the user's library are copied into the design when they
are used, so that a project does not depend on somebody's library.

**Machine profiles** hold what the user states about a machine. LoomPixel contains no data
about real machines and must not get any without a source that can be cited.

## Export formats

All formats are open, documented and belong to no loom manufacturer.

**No machine formats.** LoomPixel does not write EP, JC5, CRD or any other format of a
controller or CAD system, and does not claim that a controller accepts its files. Do not
add such a format by guessing from sample files or by imitating one. It needs published
documentation or the permission of its owner, and tests on the real system.

Two settings apply to all lift plans:

- *First pick in the file*: the top or the bottom edge of the design. With "bottom" the
  picks are written in reverse order.
- *Side facing up in the loom*: with "back" every mark is inverted, because a cloth woven
  face down lifts the ends that do *not* show on the face. The order of the ends stays.

| Id | Format | Marks |
|---|---|---|
| `lift.png` | PNG, 1 bit, palette of two | Index 1 is always "end lifted"; black by default. Resolution holds the densities |
| `lift.bmp` | Windows bitmap, 1 bit, uncompressed | As above. Rows are stored from the bottom up, as usual in BMP |
| `lift.csv` | CSV (RFC 4180) | 1 lifted, 0 down. One line per pick; optional thread numbers |
| `lift.text` | Plain text | One line per pick, one digit per end. The weave editor can paste it |
| `lift.wif` | Weaving Information File 1.1 | See below |
| `sheet.json` | Data sheet | No marks; everything else |

Text formats are refused for more than 2^26 marks.

### WIF

WIF describes shaft weaving. Ends that always move together share a shaft, and equal picks
share a treadle, both numbered in the order in which they first occur. A plan that needs
more shafts than the user allows (40 unless changed, 1024 at most) is refused.

- `Rising Shed=true`: the shafts named for a pick are lifted.
- Either `THREADING`, `TIEUP` and `TREADLING`, or `THREADING` and `LIFTPLAN` with
  `Treadles=0`. Never both.
- A pick or treadle that lifts nothing has no line in `LIFTPLAN` or `TIEUP`.
- `Spacing` is the distance between threads in centimetres.
- Text is UTF-8, so letters outside ASCII in the title may look wrong in old programs.

The original specification (mhsoft.com/wif) was not reachable when this was written. The
section and key names were compared with open-source WIF readers instead. Check the output
against the specification and with a weaving program before relying on it.

### Data sheet

`format` is `loompixel-weaving-sheet`, `version` is 1. Further keys: `title`; `design`
(pixels); `repeat` (`ends`, `picks`, `widthCm`, `heightCm`, `across`); densities, threads per
pixel and `hooks`; `warp` and `weft` as in the project; `weaveOrigin`; `ground` and `colors`,
each with `share` (0 to 1) and `weave` (`id`, `name`, `draft`); `floats` (longest ones on both
sides, threads that are never bound, `warpShare`); `machine`, or null; and `findings` with
`severity`, English `text` and, if known, `place`, whose `end` and `pick` count from 1.

## Adding an exporter

Derive from `JacquardExporter` (`textile/JacquardExporter.h`) and add it to
`jacquardExporters()` while the program starts. The plugin module uses the same way.

- `id()` is stable and must be new; `add()` returns false otherwise.
- `description()` is shown to the user. Say who defined the format and what a mark means.
- `parameters()` become a form. Begin with `liftParameters()`, and read the plan through
  `LiftRows`, which applies them.
- `validate()` lists what the format cannot hold. A finding of severity `Error` prevents
  the export.
- `write()` gets a `JacquardJob` with the plan, the data and the findings, and passes the
  bytes to a `ByteSink`. It runs on a worker thread, must not keep state, open files or use
  widgets, and should check `context.isCancelled()`.

`exportJacquardFile()` writes to a temporary file first, so a failed export does not
damage an existing one.

## Limits

- One layer of warp and one of weft: no double cloth, no extra warp or weft, no pile.
  Weft colours follow a fixed sequence, not the design.
- Hooks are only counted. There is no harness tie-up; the order of hooks is that of the
  ends.
- WIF files are written, not read.
