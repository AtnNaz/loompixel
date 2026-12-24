# Coding standards

- C++20, no compiler extensions. The `ci` preset treats warnings as errors.
- `core`, `colors`, `raster`, `document`, `tools` and `rendering` must not use Qt.
  They do not link it, so the build enforces this.
- Text in engine code is UTF-8 in `std::string`. Convert to `QString` at the edge.
- Expected failures return `Result<T>` or `Status`. Exceptions are for programming
  errors and exhausted memory, and must not leave a worker thread.
- Own with values and `std::unique_ptr`. Raw pointers do not own, except for
  widgets that have a Qt parent.
- Types `CamelCase`, functions and variables `camelCase`, members `m_name`,
  constants `kName`. Comments explain why, or a rule the code cannot show.
- Every user-visible string goes through `tr()`.
- No menu entry, button or option without a working function behind it.
- Every document change is an undo step made through `Document`.
- Nothing that can take longer than a frame runs on the UI thread. File access
  goes through `FileTasks`; pixel work uses `parallelFor` within a time budget.
- New behaviour comes with a test. A bug fix comes with a test that failed before.
- Performance claims need numbers from `loom_benchmark`.
