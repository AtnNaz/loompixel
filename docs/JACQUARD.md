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

### Several thread systems

A cloth can have up to 8 warp systems and 8 weft systems, each with its own colours. An
**order** such as 1 1 2 says which system each thread belongs to; it is repeated without
end. One design pixel becomes `endsPerPixel` rounds of the warp order and `picksPerPixel`
rounds of the weft order. The densities are totals of all systems. The lift plan stays what
it was: ends by picks, one mark each, threads of all systems in their order.

A **compound weave** states for every pair of a warp and a weft system whether the ends lie
above the picks, below them, or weave with them, and in the last case with which base weave,
moved by how many ends and picks, and whether inverted. `composeWeave()` makes one draft of
it, `decomposeWeave()` takes a draft apart again. `doubleCloth()` fills in the usual case.

**Cells.** Threads of different systems can lie above one another. For pictures and floats a
round of the order is divided into as many cells as its largest system has threads
(`ThreadCells`). The face shows the thread that lies above all it crosses in a cell.

### Floats

With one system a float is a run of equal marks along a thread. With several systems a thread
floats on the face while it lies above *everything* it crosses, and on the back while it lies
below everything; what is hidden between two layers is no float. Lengths count cells. A thread
is never bound if it stays on the same side of all threads of each system. The back can have
limits of its own; without them those of the face hold.

*Repair Long Floats* adds **binding points**: single marks that are changed after the weaves
have been put together. A place is taken only if the crossing thread does not get a float that
is too long itself. What cannot be repaired is reported. Points belong to a plan of one size;
if the size of the design changes they are kept but not used, and the check says so.

### Thread colours from the design

A **yarn rule** says which warp or weft system shows a colour of the design with which yarn.
Every pick then takes the yarn that its row needs, every end that of its column. A row that
needs more yarns than its system has threads there is reported with its place; the yarns with
the most pixels win.

### Harness

A harness plan lists **sections** from the left edge of the cloth: straight, pointed, by hand
(`1-400 399-2 5x3 0`; 0 is an end without a hook) and selvedges, which follow a weave of their
own. Reserved hooks have no ends: empty ones, always or never lifted ones, those that follow a
weave, and those lifted at the picks of one colour. The plan is looked up in both directions
and checked for conflicts. *Columns* in the export chooses ends of the design, hooks, or all
ends of the cloth. With the back facing up only the design and the selvedges are inverted:
reserved hooks state what is lifted, and ends without a hook stay down. In WIF every end has
the colour of the end of the design that it follows; selvedges, whose yarn is not stated, get
that of the first one. What a function needs is up to the user; LoomPixel knows no machine.

### Memory

`LiftPlan` keeps blocks of 64 × 64 bits and stores equal blocks once. Weaves repeat, so
large plans usually take a few megabytes; the upper bound is about 130 MB.

## The data in a project

`DocumentState::extensions["textile"]` is one JSON object. `readTextileData()` refuses it
as a whole if anything in it is not valid; the design itself can still be edited, and the
data stays in the file until the user resets it. Missing members have defaults.

| Key | Content |
|---|---|
| `version` | 1 or 2. Version 2 is written only if one of the keys marked (2) is needed, so that older programs can read everything else. A higher number is refused, not guessed at |
| `endsPerCm`, `picksPerCm` | Densities, 0.01 to 1000 |
| `endsPerPixel`, `picksPerPixel` | 1 to 16 |
| `hooks` | Hooks the harness uses for one repeat; 0: one per end |
| `repeatsAcross` | Repeats of the design across the cloth |
| `warp`, `weft` | Colour sequences: a list of `color` (`#RRGGBB`) and `count` |
| `origin` | `cloth` or `area` |
| `groundWeave` | Id of a weave |
| `weaves` | Own weaves: `id`, `name` and `draft`, picks from top to bottom as `10/01` |
| `assignments` | `color` and `weave` (id of a preset or of an own weave) |
| `machine` | The machine profile. 0 means "not checked"; `maxWarpFloatBack` and `maxWeftFloatBack` (2) |
| `warpName`, `weftName` (2) | Names of the first systems |
| `extraWarps`, `extraWefts` (2) | Further systems: `name` and `colors` |
| `warpOrder`, `weftOrder` (2) | System of every thread of a round, from 0 |
| `compounds` (2) | Compound weaves: `id`, `name`, `warps`, `wefts` and `crossings` with `kind`, `weave`, `shiftEnds`, `shiftPicks`, `inverted` |
| `yarnRules` (2) | `design`, `warp`, `system`, `yarn` |
| `harness` (2) | `name`, `hooks`, `sections`, `reserved` |
| `bindings` (2) | `ends` and `picks` of the plan they belong to, and `points`: end, pick, 1 for warp up, one after another |

Two further entries belong to weaving. `extensions["yarns"]` holds the yarns that the threads
are made of, with their pictures as PNG, and which colour of threads uses which (`textile/YarnFiles.h`).
`extensions["pile"]` holds the frames of a pile carpet (`production/PileStorage.h`).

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

Reading (`WifReader`) accepts what other programs write: any order and spelling of sections,
remarks, colours in any range, spacing in inches, centimetres or decipoints, rising and
falling sheds, several treadles for a pick. An end on several shafts is taken for the first of
them, which is said. The draft becomes a weave (its smallest repeat, up to 256 threads each
way) or a design with one pixel for every crossing.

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

## Pile carpets with frames

`textile/PileCarpet.h`. A frame has one pile thread for every tuft across the carpet, in a
sequence of colours that repeats. A tuft is made by the first frame whose thread at that place
has the yarn that the colour of the design asks for; the threads of all other frames lie dead
in the ground there. A colour can name another yarn, a certain frame, cut pile, loops or no
pile, and a height of its own. Tufts without a yarn are reported and shown in magenta, or made
with the most similar yarn if that is wanted.

- *Take Frames from the Design* gives the yarns with the most tufts frames of their own as long
  as the others still fit into the rest, and plants the rest column by column.
- Two carpets face to face: the lower one is the mirror image. All pile is cut, so loops are an
  error. Both together contain the dead yarn once, so each counts half of it.
- Dead length = dead tufts × spacing of the tufts along the carpet × (1 + crimp). The crimp has
  to be entered; nothing is calculated without it.
- Exports: which frame makes each tuft (PNG, index = number of the frame, 0 no pile, 255
  missing) and the list for the creel (CSV).

The ground weave of a pile carpet and the lifts of its pile threads are **not** calculated.
They differ from weave to weave (1/2 V, 2/3 W and others) and from machine to machine, and need
a source or somebody who knows them.

## Yarns

`textile/Yarns.h`. `scanYarn()` cuts a yarn out of a picture: the paper is found from the edges
of the area, the yarn by its difference from it, its middle line is followed and straightened,
and the strip is cut where its end looks most like its beginning. The diameter is the median of
the visible width; hairs are not part of it. The simulation uses diameter, twist and picture.

## Limits

- Nothing has been woven with LoomPixel yet. The rules above were tested against small cloths
  that were calculated by hand, not on a loom.
- Compound weaves have at most 8 × 8 systems. Figured double cloth is made by giving colours
  different compound weaves; the layers are not stitched automatically.
- A repair adds at most 200000 binding points. It binds each float by itself and does not look
  for a pattern.
- Yarns show in the simulation of cloths, not in that of pile carpets.
