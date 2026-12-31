// `uzp-eyes-tests.exe`: the `eye` verb of UzPainter.exe alone (`src/eyes/cli.h`), so its tests
// (`tests/eyes/`) need neither the renderer nor the interpreter.

#include "eyes/cli.h"

int main(int argc, char** argv) {
    return uzp::eyes::RunEyeCommand({argv + 1, argv + argc}, stdout, stderr);
}
