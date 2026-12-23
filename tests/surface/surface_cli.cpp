// `uzp-surface-tests.exe`: the surface verbs of UzPainter.exe alone (`src/surface/cli.h`), so their
// tests (`tests/surface/`) need neither the renderer nor the interpreter.

#include "surface/cli.h"

int main(int argc, char** argv) {
    return uzp::surface::RunSurfaceCommand({argv + 1, argv + argc}, stdout, stderr);
}
