# Plug-ins

A plug-in is a shared library that adds operations, tools and file formats for looms. An operation from a
plug-in is a full member of the program: it gets a menu entry under Tools, Plug-ins,
a dialog built from its parameters, live preview, undo, macros and batch processing.

`examples/plugins/scanlines` is a complete example.

## Safety

A plug-in is native code and can do whatever the program can do. LoomPixel cannot
prevent a malicious or crashing plug-in from doing harm. What it does:

- Nothing is loaded until the user has enabled it in Tools, Plug-ins, Manage.
- Identity and compatibility are read from the file without running its code.
- A plug-in cannot replace built-in commands: its ids must start with its own id.
- The result of an operation is checked before it becomes part of the design, and it
  is one undo step like every other. Exceptions end the operation, not the program.

## Compatibility

C++ classes cross the border between program and plug-in. Therefore the interface
version (`kPluginApiVersion`) and the build tag (`LOOM_PLUGIN_BUILD`: compiler, C++
runtime, debug or release) must be the same in both; otherwise the plug-in is listed
as incompatible and not loaded. The Qt version of the plug-in must not be newer than
that of the program. A new interface version means that plug-ins have to be rebuilt.

## Writing one

1. Copy the example into `examples/plugins`, add it to `examples/CMakeLists.txt` and
   build it with LoomPixel's own build. There is no separate development kit yet.
2. Derive from `QObject` and `loom::Plugin`, and implement `initialize()`: it receives
   a `PluginHost` with `addOperation()`, `addTool()` and `addJacquardExporter()`.
3. Fill in the JSON file: `id` (lower-case letters, digits, hyphens), `name`,
   `version`, `author`, `description`, `apiVersion` and `build`.
4. The rules for operations and tools in [EXTENDING.md](EXTENDING.md) apply: `run` is
   called on a worker thread and depends on its arguments only.

Adapters for looms implement `JacquardExporter`; [JACQUARD.md](JACQUARD.md) describes
it. Write one only from the manufacturer's documentation, and test the files on the
machine before offering the format to others.

To install a plug-in, use Tools, Plug-ins, Manage, Install, which copies the file to
the `plugins` folder in LoomPixel's data folder. It is active after a restart.
