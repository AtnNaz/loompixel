# Adding a feature

A feature has an engine part (a module in `src/<module>`, no user interface) and a
user-interface part (one file in `src/ui/features`). Read this together with
[ARCHITECTURE.md](ARCHITECTURE.md) and [CODING_STANDARDS.md](CODING_STANDARDS.md).

## Engine module

`src/<module>/CMakeLists.txt`:

```cmake
loom_add_module(selection
    SOURCES selection/Mask.cpp selection/Mask.h
    DEPENDS loom::document loom::operations)
```

Paths are relative to `src`. The directory must be in `LOOM_FEATURE_MODULES` in
`src/CMakeLists.txt`, after the modules it depends on; all planned ones already are.
Leave out `QT` unless the module really needs Qt. The build adds the module to the
user interface and to the test programs by itself.

## Operations: commands without interaction

Everything a menu does to a design is an `Operation` (`operations/Operation.h`): a
function from one `DocumentState` to the next with described parameters. That alone
gives it a dialog, a live preview, background execution, cancelling, one undo step,
macro recording and batch processing. Put the functions into the engine module as
`void register...Operations(OperationRegistry&)`.

- `run` is called on a worker thread and must depend on its arguments only.
- `DocumentState` is a value whose pixel tiles are shared between copies. Take the
  copy that is passed in, change it, return it. Never keep pointers into it.
- For filters use `filterActiveLayer()`: it handles selection, soft edges and
  locked or hidden layers. Split work with `parallelFor`, report progress and check
  `context.isCancelled()` in anything that can take longer than half a second.
- Ids are stable and stored in macros: `module.verb`, for example `image.invert`.

## Tools: work with the pointer

A tool is a `ToolDescriptor` plus a `ToolInteraction` (`tools/Tool.h`). Its `options`
become a form in the Tool Properties panel. Rules:

- Draw through `beginLayerEdit()` and `PixelEdit`. It applies the selection and
  drawing across the repeat, and makes the whole edit one undo step.
- Do not hold a `PixelEdit` between clicks. Show progress with `overlay()`, or with
  `Document::setPreview()` when real pixels are needed, and edit in `finish()`.
- A tool that goes on for several drags hears of changed options in `optionsChanged()`
  and of zooming and scrolling in `viewChanged()`. Compute previews only for the
  visible part, and no finer than the screen shows it.
- `finish()` can come at any time (tool change, save, closing). It must keep the work.
- Register with `void register...Tools(ToolRegistry&)` in the engine module.

`group` orders the tool bar: 0 pencil and eraser, 10 brushes, 20 fill, 30 shapes and
curves, 50 selection, 60 transform, 70 motifs, 90 picker, 99 hand.

## User interface

`src/ui/features/<Name>Feature.cpp` implements `install<Name>Feature(FeatureHost&)`,
which already exists as an empty function. Use only `FeatureHost`: it gives access to
the current document, adds menu entries, operations, tools and panels, and reports
errors. Do not include `MainWindow.h`, and do not touch other features' files.

- Menu entries for operations: `host.addOperationAction(MenuId::Image, "image.invert")`.
- `ParamForm` builds a form from parameter descriptions; use it for own dialogs.
- Wrap texts in `tr()` or `QCoreApplication::translate("<Name>", ...)`. Texts from the
  engine go through `engineText()`. British spelling: colour, centre.
- Follow the current document with `onSessionChanged()` and `onDocumentChanged()`; do
  expensive work outside the UI thread and drop results that are out of date.
- Icons are `assets/icons/<name>.svg`: 24 x 24, strokes in `currentColor`, width 1.6.

## Data kept with a design

Settings a module needs in the project file go into `DocumentState::extensions` as
JSON under the module's name. Give the JSON a `version`, keep reading old versions,
and treat its content as untrusted input. Data shared by all projects goes into
SQLite through `database/Database.h`, in `libraryDirectory()`.

## Tests

- `tests/unit/*.cpp`: GoogleTest for modules without Qt.
- `tests/integration/*.cpp`: GoogleTest for modules with Qt, files and databases.
- `tests/ui/<Name>Test.cpp`: Qt Test against the real main window; derive from `UiTest`.

New files there are picked up without editing CMake.
