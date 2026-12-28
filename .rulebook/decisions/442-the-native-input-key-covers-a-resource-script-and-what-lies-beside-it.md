# 442. The native input key covers a resource script and what lies beside it

**Status**: accepted
**Date**: 2026-12-27
**Related Tasks**: phase6_release-folder

## Context

The owner asked on 2026-12-27 for the mark of the studio as the icon of UzPainter. Windows takes the icon of a program from a resource script (`.rc`) linked into it. Decision 394 refused every `.rc` link object, because its inputs were not in the native input key: a changed icon would have left the old executable in the cache.

## Decision

`native_input_key.zig` accepts a resource script (`addWin32ResourceFile`) and treats it like a C source: its directory is a root, so the script and every file beside or below it, the icon included, are inputs of the artifact's digest. A resource script with flags or include paths is still refused, as those could name files the key does not see. The other refusals of decision 394 stay.

`src/UzPainter.rc` gives `UzPainter.exe` the icon `src/UzPainter.ico` with id 1, the id the window of the vendored render core loads.

## Consequences

- A changed icon relinks the program.
- A script that names a file above its own directory would not be keyed, the same residual risk as an include that leaves its package root.
- Evidence: `tests/vendoring/test_native_input_key.py` (`test_a_resource_script_keys_what_lies_beside_it` and the refusal case `resource_include_path`).
