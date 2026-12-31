---
type: changed
---
- **Breaking for scripts:** the Python module of the program is now `uzpainter` (before, it had the name of another program's module), its plugins are `uzpainter_plugins`, and the native module, which was `uzpainter`, is `uzpainter_native`. The classes and functions are the same. Projects (`.uzp`) are not touched.
- An export without a folder now writes to `Documents/UzPainter/export`. Files in the former folder stay where they are.
