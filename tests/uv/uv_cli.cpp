// `uzp-uv-tests.exe`: the `uv` verb of UzPainter.exe alone (`src/uv/cli.h`), so its tests
// (`tests/uv/test_uv_cli.py`) need neither the renderer nor the interpreter.

#include "uv/cli.h"

int main(int argc, char** argv) {
    return uzp::uv::RunUvCommand({argv + 1, argv + argc}, stdout, stderr);
}
