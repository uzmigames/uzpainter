"""The adapter's `paint` entry (`adapters/assets3d/paint_script.py`, MIGRATIONS.md M15): a paint
script's own MCP client calls reach this adapter's client, its route guard still decides."""

from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path
from typing import Any

import pytest

from adapters.assets3d import client, layer_stack, paint_script

# The shape of the pipeline's client that the adapter reads: its guard's two names, in a program
# that starts itself on import.
MCP_CLIENT = """
import asyncio, re, sys
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client
LAYER_EDIT = re.compile(r"insert_\\w+")
def production_token_ok(path):
    import os
    return "Creatures" not in path or os.environ.get("UZ_ROUTE_TOKEN") == "open"
async def main():
    raise RuntimeError("the adapter never starts the MCP client")
sys.exit(asyncio.run(main()) or 0)
"""
SCRIPT = """
import json, os, subprocess, sys
from pathlib import Path
HERE = Path(__file__).resolve().parent
def main():
    args = HERE / "args.json"
    args.write_text(json.dumps({"code": sys.argv[1]}), encoding="utf-8")
    client = str(HERE / "painter_mcp_client.py")
    done = subprocess.run(["C:/venv/python.exe", client, "execute_python", str(args)],
                          capture_output=True, text=True,
                          env=dict(os.environ, UZ_ROUTE_TOKEN=sys.argv[2]))
    seen = [done.returncode, done.stdout, done.stderr]
    (HERE / "seen.json").write_text(json.dumps(seen), encoding="utf-8")
if __name__ == "__main__":
    raise SystemExit("the adapter calls main() itself")
"""


@pytest.fixture
def script(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    (tmp_path / "painter_mcp_client.py").write_text(MCP_CLIENT, encoding="utf-8")
    path = tmp_path / "paint.py"
    path.write_text(SCRIPT, encoding="utf-8")
    # A client that reports how it was started, in place of UzPainter.
    stand_in = tmp_path / "client.py"
    stand_in.write_text(
        "import json, os, sys\n"
        "print(json.dumps([sys.argv[1:], os.environ.get('UZP_ASSETS3D_EVALUATOR_PROFILE'),"
        " os.environ.get('UZP_ASSETS3D_DIAGNOSTIC_IMPORT')]))\n",
        encoding="utf-8",
    )
    monkeypatch.setattr(client, "RUNNER", tmp_path / "runner.py")
    monkeypatch.setattr(client, "windowless_python", lambda: Path(sys.executable))
    return path


def seen(script: Path) -> Any:
    return json.loads((script.parent / "seen.json").read_text(encoding="utf-8"))


def test_the_script_s_own_client_call_reaches_the_adapter(script: Path) -> None:
    before = script.read_bytes()
    assert layer_stack.main(["paint", str(script), "result = 1", "closed"]) == client.OK
    status, stdout, stderr = seen(script)
    assert status == 0, stderr
    argv, profile, context = json.loads(stdout)
    assert argv == ["execute_python", str(script.parent / "args.json")]
    assert (profile, context) == ("uzp-production-1", "1")
    assert script.read_bytes() == before
    assert not (script.parent / "__pycache__").exists()
    assert client.PROFILE_ENV not in os.environ
    assert subprocess.Popen.__module__ == "subprocess"


@pytest.mark.parametrize(
    ("project", "token", "allowed"),
    [
        ("E:/A3D/Creatures/Tick/Project/a.spp", "open", True),
        ("E:/A3D/Creatures/Tick/Project/a.spp", "closed", False),
        ("E:/A3D/_tmp/a.spp", "closed", True),
    ],
)
def test_the_pipeline_s_route_guard_still_decides(
    script: Path, monkeypatch: pytest.MonkeyPatch, project: str, token: str, allowed: bool
) -> None:
    probed: list[str] = []

    def execute(code: str) -> tuple[dict[str, Any], int]:
        probed.append(code)
        return {"data": [project, "E:/A3D/_tmp/low.fbx"]}, client.OK

    monkeypatch.setattr(client, "execute_python", execute)
    layer_stack.main(["paint", str(script), "ls.insert_fill(at)", token])
    status, stdout, stderr = seen(script)
    assert probed == [paint_script.OPEN_PATHS]
    assert status == (0 if allowed else 1)
    assert ("ROUTE BLOCKED" in stdout) is not allowed, stderr
    assert (project in stdout) is not allowed  # which one the session holds open


def test_only_execute_python_is_served(script: Path) -> None:
    argv = ["python", str(script.parent / "painter_mcp_client.py"), "batch", "calls.json"]
    with pytest.raises(client.HostError, match="execute_python"):
        paint_script.redirected(argv, None)
    other = ["git", "status"]
    assert paint_script.redirected(other, None) is other


def test_a_production_round_takes_no_evaluator_profile(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv(client.PRODUCTION_ENV, "request.json")
    monkeypatch.setenv(client.IMPORT_DIAGNOSTIC_ENV, "")
    monkeypatch.delenv(client.DIAGNOSTIC_ENV, raising=False)
    monkeypatch.setenv(client.PROFILE_ENV, "uzp-production-1")
    with pytest.raises(client.HostError, match="takes no"):
        client.execution_policy()


def test_the_profile_opens_the_smart_gate_it_serves(monkeypatch: pytest.MonkeyPatch) -> None:
    mask = "substance_painter.layerstack.insert_smart_mask"
    search = "substance_painter.resource.search"
    statuses = {
        (mask, "any"): "release-gap",
        (search, "any"): "supported",
        (mask, "profile:uzp-production-1"): "pending-evidence",
    }
    monkeypatch.setattr(layer_stack, "capability_statuses", lambda: statuses)
    monkeypatch.delenv(client.PROFILE_ENV, raising=False)
    with pytest.raises(layer_stack.Refused, match="smart presets"):
        layer_stack.check_gate(["smart"])
    monkeypatch.setenv(client.PROFILE_ENV, "uzp-production-1")
    layer_stack.check_gate(["smart"])
