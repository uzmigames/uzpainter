// `uzp-detail-tests.exe`: the `detail` verb of UzPainter.exe alone (`src/detail/cli.h`), so its tests
// (`tests/detail/`) need neither the renderer nor the interpreter.

#include "detail/cli.h"

int main(int argc, char** argv) {
    return uzp::detail::RunDetailCommand({argv + 1, argv + argc}, stdout, stderr);
}
