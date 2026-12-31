"""A creature's own paint script, byte-unchanged, over UzPainter (`MIGRATIONS.md` M15).

    python -m adapters.assets3d paint [--evaluator-profile ID] SCRIPT ARGS

A paint script (`Temp/paint/paint.py` of a creature) sends each step to the reference program by
starting `[<MCP python>, Pipeline/mcp/painter_mcp_client.py, "execute_python", args.json]` itself.
The script's bytes are compiled with their real path under a module name other than `__main__` and
its own `main()` runs with its own arguments; while it runs, every process that would start
`painter_mcp_client.py` starts this adapter's client (`client.py`) instead, with the same
arguments, folder and environment. Nothing else of the script, or of the pipeline modules it
imports, changes.

- New projects are created under `ID`, by default `uzp-production-1`: UzPainter paints what no
  recording certifies by its own rules and each export receipt lists it (`uncertified`, decision
  433). A project keeps the profile it was created with.
- The pipeline's route guard is kept: `painter_mcp_client.py` refuses a call that changes a
  new-layout character's project without the token of its open paint attempt. Its own code decides
  (`LAYER_EDIT`, `production_token_ok`), read from the client the script names, before the call
  reaches UzPainter; a refused call exits 1 as the MCP client does.
"""

from __future__ import annotations

import ast
import contextlib
import importlib.util
import json
import os
import subprocess
import sys
import types
from collections.abc import Iterator, Mapping
from pathlib import Path
from typing import Any

from adapters.assets3d import client

MODULE_NAME = "uzp_assets3d_paint_script"
MCP_CLIENT = "painter_mcp_client.py"
DEFAULT_PROFILE = "uzp-production-1"
PROFILE_FLAG = "--evaluator-profile"
USAGE = f"usage: python -m adapters.assets3d paint [{PROFILE_FLAG} ID] SCRIPT ARGS"
OPEN_PATHS = (
    "import uzpainter.project as p\n"
    "result = [p.file_path(), p.last_imported_mesh_path()] if p.is_open() else []"
)


@contextlib.contextmanager
def environment(values: Mapping[str, str]) -> Iterator[None]:
    """`os.environ` with `values` while the block runs."""
    previous = {name: os.environ.get(name) for name in values}
    os.environ.update(values)
    try:
        yield
    finally:
        for name, value in previous.items():
            if value is None:
                os.environ.pop(name, None)
            else:
                os.environ[name] = value


@contextlib.contextmanager
def without_mcp() -> Iterator[None]:
    """Names of the `mcp` package for a module that imports it only to talk to the reference
    program: they are never called, and the package itself lives in the bridge's own environment."""
    names = ("mcp", "mcp.client", "mcp.client.stdio")
    previous = {name: sys.modules.get(name) for name in names}
    package, inner, stdio = (types.ModuleType(name) for name in names)
    package.ClientSession = package.StdioServerParameters = object  # type: ignore[attr-defined]
    stdio.stdio_client = None  # type: ignore[attr-defined]
    package.client, inner.stdio = inner, stdio  # type: ignore[attr-defined]
    sys.modules.update(zip(names, (package, inner, stdio), strict=True))
    try:
        yield
    finally:
        for name, module in previous.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module


def is_exit(statement: ast.stmt) -> bool:
    """Whether a module's statement is `sys.exit(...)`, the way a program without a
    `__name__ == "__main__"` guard starts itself."""
    return isinstance(statement, ast.Expr) and ast.unparse(statement).startswith("sys.exit(")


def load_module(path: Path, name: str, *, start: bool = True) -> types.ModuleType:
    """`path` executed as module `name`, without writing byte code beside it; without `start`,
    all of it but its own module-level `sys.exit(...)`."""
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise client.HostError(f"{path} is not a Python module")
    module = importlib.util.module_from_spec(spec)
    program = ast.parse(path.read_bytes(), str(path))
    if not start:
        program.body = [statement for statement in program.body if not is_exit(statement)]
    exec(compile(program, str(path), "exec", dont_inherit=True), vars(module))
    return module


def route_refusal(mcp_client: Path, code: str) -> str | None:
    """Why the pipeline's own guard refuses `code` on the open project, or None."""
    with without_mcp():
        guard = load_module(mcp_client, "uzp_assets3d_mcp_client", start=False)
    if not guard.LAYER_EDIT.search(code):
        return None
    reply, status = client.execute_python(OPEN_PATHS)
    if status != client.OK:
        return f"ROUTE BLOCKED: could not read the open project to check its character: {reply}"
    if all(guard.production_token_ok(path) for path in reply["data"] if path):
        return None
    # A step looks at the project an earlier one left open: another piece's, when a script reused
    # the session, so the reason names it.
    return (
        "ROUTE BLOCKED: this project belongs to a new-layout character: changes go only through "
        "the open paint attempt of Pipeline/production/run.py. Open in the session "
        f"{client.session_file()}: {', '.join(path for path in reply['data'] if path)}"
    )


def redirected(argv: Any, env: Mapping[str, str] | None) -> Any:
    """`argv`, or this adapter's client in place of the MCP client it would start."""
    if isinstance(argv, (str, bytes, os.PathLike)):
        if MCP_CLIENT in os.fsdecode(argv):
            raise client.HostError(f"start {MCP_CLIENT} with an argument list, not a command line")
        return argv
    words = [os.fsdecode(word) for word in argv]
    at = next((i for i, word in enumerate(words) if Path(word).name == MCP_CLIENT), None)
    if at is None:
        return argv
    rest = words[at + 1 :]
    if len(rest) != 2 or rest[0] != client.TOOL:
        raise client.HostError(f"the adapter serves `{client.TOOL} ARGS.json` only, not {rest}")
    code = json.loads(Path(rest[1]).read_text(encoding="utf-8"))["code"]
    with environment({} if env is None else dict(env)):
        refusal = route_refusal(Path(words[at]), code)
    if refusal is not None:
        # What the MCP client does: the reason on stdout, exit 1.
        return [sys.executable, "-c", "import sys; print(sys.argv[1]); sys.exit(1)", refusal]
    return [str(client.windowless_python()), str(client.RUNNER.with_name("client.py")), *rest]


@contextlib.contextmanager
def transport() -> Iterator[None]:
    """While the block runs, a process started for the MCP client is this adapter's client."""
    original = subprocess.Popen

    class Popen(original):  # type: ignore[misc, valid-type]
        def __init__(self, args: Any, *rest: Any, **options: Any) -> None:
            super().__init__(redirected(args, options.get("env")), *rest, **options)

    subprocess.Popen = Popen  # type: ignore[misc]
    try:
        yield
    finally:
        subprocess.Popen = original  # type: ignore[misc]


def run(argv: list[str]) -> int:
    """`paint [--evaluator-profile ID] SCRIPT ARGS`: the script's own `main()`."""
    profile, rest = DEFAULT_PROFILE, list(argv)
    if rest[:1] == [PROFILE_FLAG]:
        if len(rest) < 2:
            raise SystemExit(USAGE)
        profile, rest = rest[1], rest[2:]
    if not rest:
        raise SystemExit(USAGE)
    script = Path(rest[0]).resolve()
    context = {
        client.IMPORT_DIAGNOSTIC_ENV: "1",
        client.PRODUCTION_ENV: "",
        client.PROFILE_ENV: profile,
    }
    saved = sys.argv
    with environment(context), transport():
        sys.argv = [str(script), *rest[1:]]
        try:
            module = load_module(script, MODULE_NAME)
            if not callable(getattr(module, "main", None)):
                raise client.HostError(f"{script} defines no `main()`")
            module.main()
        finally:
            sys.argv = saved
    return client.OK
