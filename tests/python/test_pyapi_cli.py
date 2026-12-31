"""`UzPainter.exe run` and `UzPainter.exe capabilities` (task phase1.22_pyapi-cli-capabilities items
3.1-3.4; decisions 111 and 112), and the command line fixes of the practical end-to-end run
(parity/reports/phase2/practical-e2e.md B2, B3, B14 and B16).

`UzPainter.exe` comes from a fresh `zig build painter` install, so the shipped `capabilities.json`,
the embedded interpreter and `python/` are beside it. GPU creation stays lazy; export tests
cover selected hardware and the explicit Debug CPU fixture.
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import textwrap
import time
from pathlib import Path
from typing import Any

import pytest
from jsonschema import Draft202012Validator

from tests.python.conftest import JSON_PREFIX, PLANE, PROBE_IMAGES, REPO_ROOT
from tests.supervisor.conftest import BREAK, NEW_GROUP
from tools.capabilities.generate_capabilities import generate
from tools.program import EXE

BACKENDS = ["dx12", "vulkan"] if os.name == "nt" else ["vulkan"]
SCHEMA = REPO_ROOT / "tools" / "capabilities" / "capabilities.schema.json"
NON_ASCII = "ação ☃ 日本"  # outside every ANSI code page
# The verbs whose own usage text names their options; `--help` names every one of them.
VERB_USAGES = [
    REPO_ROOT / "src" / name
    for name in (
        "selftest/harness.cpp",
        "store/cli.cpp",
        "export/cli.cpp",
        "python/run.cpp",
        "python/capabilities.cpp",
        "preview/cli.cpp",
        "supervisor/worker.cpp",
        "render/disk_cache.cpp",
        "uv/cli.cpp",
    )
]
SUPERVISOR_MAIN = REPO_ROOT / "python" / "uzpainter_supervisor" / "main.py"


@pytest.fixture(scope="module")
def painter(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """`UzPainter.exe` of a fresh `zig build painter` install."""
    zig = shutil.which("zig")
    if zig is None:
        pytest.skip("zig is not on PATH; UzPainter.exe cannot be built")
    prefix = tmp_path_factory.mktemp("painter")
    build = subprocess.run(
        [zig, "build", "painter", "--prefix", str(prefix)],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=3600,
        check=False,
    )
    assert build.returncode == 0, build.stdout + build.stderr
    return prefix / "bin" / f"UzPainter{EXE}"


def cli(exe: Path, *args: str) -> tuple[int, list[Any], str]:
    """Exit status, the `UZP_JSON:` documents printed, and the standard error."""
    process = subprocess.run(
        [str(exe), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=600,
        check=False,
    )
    lines = process.stdout.splitlines()
    documents = [
        json.loads(line[len(JSON_PREFIX) :]) for line in lines if line.startswith(JSON_PREFIX)
    ]
    assert all(line.startswith(JSON_PREFIX) for line in lines), process.stdout
    return process.returncode, documents, process.stderr


def script(tmp_path: Path, body: str) -> str:
    path = tmp_path / "script.py"
    path.write_text(textwrap.dedent(body), encoding="utf-8")
    return str(path)


def test_run_returns_the_result_with_both_streams(painter: Path, tmp_path: Path) -> None:
    """3.1: `result` as JSON, stdout and stderr captured, the arguments passed, exit status 0."""
    path = script(
        tmp_path,
        """
        import sys
        print("to stdout")
        print("to stderr", file=sys.stderr)
        result = {"ok": 1, "argv": sys.argv[1:]}
        """,
    )
    status, documents, _ = cli(painter, "run", path, "a", "--", "--gpu-backend", "b")
    assert status == 0
    (report,) = documents
    assert report["status"] == "ok"
    assert report["result"] == {"ok": 1, "argv": ["a", "--gpu-backend", "b"]}
    assert report["stdout"] == "to stdout\n"
    assert report["stderr"] == "to stderr\n"
    assert report["gpu_backend"] == BACKENDS[0]
    assert "error" not in report


def test_a_script_opens_files_of_any_name(
    painter: Path, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    """File names outside ASCII work in the script's own calls, whatever the locale says."""
    monkeypatch.setenv("LC_ALL", "C")
    folder = tmp_path / NON_ASCII
    folder.mkdir()
    path = script(
        tmp_path,
        f"""
        import os
        folder = {folder.as_posix()!r}
        with open(os.path.join(folder, {NON_ASCII!r}), "w", encoding="utf-8") as file:
            file.write(folder)
        result = [os.listdir(folder), os.path.isdir(os.path.realpath(folder))]
        """,
    )
    status, (report,), stderr = cli(painter, "run", path)
    assert status == 0, stderr
    assert report["result"] == [[NON_ASCII], True]
    assert (folder / NON_ASCII).read_text(encoding="utf-8") == folder.as_posix()


def test_run_reports_a_raising_script_as_a_structured_failure(
    painter: Path, tmp_path: Path
) -> None:
    """3.2: a `ValueError` after one committed call: the traceback, the call kept and its revision,
    no result, a non-zero exit status."""
    path = script(
        tmp_path,
        f"""
        import uzpainter_native
        from uzpainter_native import layerstack as ls, project, textureset as ts
        project.create({str(PLANE.as_posix())!r})
        ls.insert_fill(ls.InsertPosition.from_textureset_stack(ts.get_active_stack()))
        print(project.revision())
        raise ValueError("bad stack")
        """,
    )
    status, documents, _ = cli(painter, "run", path)
    assert status == 1
    (report,) = documents
    assert report["status"] == "failed"
    assert report["result"] is None
    assert report["error"]["type"] == "ValueError"
    assert report["error"]["message"] == "bad stack"
    assert "ValueError: bad stack" in report["error"]["traceback"]
    revision = int(report["stdout"])
    assert report["last_committed_revision"] == revision
    assert [c["revision"] for c in report["committed"]][-1] == revision


@pytest.mark.parametrize(
    "args",
    [
        [],
        ["--gpu-backend", "metal", "x.py"],
        ["--gpu-backend"],
        ["x.py", "--gpu-backend", "dx12", "--gpu-backend", "dx12"],
        ["x.py", "--diagnostic-measure-export", "--diagnostic-measure-export"],
        ["x.py", "--test-gpu-unavailable", "--test-gpu-unavailable"],
        ["x.py", "--gpu-deadline-ms"],
        ["x.py", "--gpu-deadline-ms", "0"],
        ["x.py", "--gpu-deadline-ms", "86400001"],
        ["x.py", "--gpu-deadline-ms", "1.5"],
        ["x.py", "--gpu-deadline-ms", "-1"],
        ["x.py", "--gpu-deadline-ms", "10", "--gpu-deadline-ms", "10"],
    ],
)
def test_run_usage_errors(painter: Path, args: list[str]) -> None:
    """2.3: a usage error is exit status 2 with no JSON line."""
    status, documents, err = cli(painter, "run", *args)
    assert status == 2
    assert documents == []
    assert "usage: UzPainter.exe run" in err


# The sphere of the Tier 0 corpus, whose UV islands leave texels uncovered.
SPHERE = REPO_ROOT / "tests" / "fixtures" / "meshes" / "sphere.obj"
RECEIPT_SCHEMA = REPO_ROOT / "src" / "export" / "schema" / "receipt.schema.json"


def test_run_diagnostic_measure_export_is_explicit(painter: Path, tmp_path: Path) -> None:
    """Decision 286: the export of a Height and its `Normal_OpenGL` with `infinite` padding on the
    sphere's UV islands:
    - without `--diagnostic-measure-export`, and with it after `--` (it is then the script's
      argument), it is the production export: both files are written, conformant (no
      `non_conformant`), the report says nothing of a diagnostic, and the receipt (valid against
      its schema) relies on EXC-013 version 1 for both files' padding (decision 414) and on EXC-014
      version 1 for the Normal's island edge (decision 417); no Python call can turn the mode on;
    - with the Height holding no layer, production refuses the Normal before anything is written
      (decision 245 section 2, kept by decision 417);
    - with it, both files are written, and the job's result, the run's report and the
      generation's receipt say the export is NOT conformant, with nothing bypassed (decisions 414
      and 417 lifted both refusals), and its manifest export block names it in `open_items`;
    - decision 414: the Height alone is written by the production export, conformant (no
      `non_conformant`), its receipt relying on EXC-013 version 1 for its `infinite` padding."""
    channel = {"destChannel": "L", "srcChannel": "L", "srcMapType": "documentMap"}
    virtual = {"srcMapType": "virtualMap", "srcMapName": "Normal_OpenGL"}
    rgb = [{"destChannel": c, "srcChannel": c, **virtual} for c in "RGB"]
    parameters = {
        "fileFormat": "png",
        "bitDepth": "16",
        "dithering": False,
        "paddingAlgorithm": "infinite",
    }
    maps = [
        {"fileName": "$textureSet_height", "channels": [{**channel, "srcMapName": "height"}]},
        {"fileName": "$textureSet_normal", "channels": rgb},
    ]
    config = {
        "exportShaderParams": False,
        "defaultExportPreset": "p",
        "exportPresets": [{"name": "p", "maps": [{**m, "parameters": parameters} for m in maps]}],
        "exportList": [{"rootPath": "uzp_sphere"}],
    }
    path = script(
        tmp_path,
        f"""
        import json, os, sys
        import uzpainter_native
        from uzpainter_native import colormanagement as cm, export, layerstack as ls, project
        from uzpainter_native import textureset as ts
        work = sys.argv[1]
        project.create({str(SPHERE.as_posix())!r}, project.Settings(default_texture_resolution=256))
        if sys.argv[2:] != ["no-height"]:
            fill = ls.insert_fill(ls.InsertPosition.from_textureset_stack(ts.get_active_stack()))
            fill.active_channels = {{ts.ChannelType.Height}}
            fill.set_source(ts.ChannelType.Height, cm.Color(0.25, 0.25, 0.25, "Raw"))
        config = dict(json.loads({json.dumps(config)!r}), exportPath=work + "/export")
        if sys.argv[2:] == ["height-only"]:
            config["exportPresets"][0]["maps"] = config["exportPresets"][0]["maps"][:1]
        hidden = [n for n in dir(uzpainter_native.export) if "diagnostic" in n or "measure" in n]
        try:
            out = export.export_project_textures(config)
        except Exception as error:
            out = None
            refusal = type(error).__name__ + ": " + str(error)
        else:
            refusal = None
        receipt = None
        if out is not None:
            with open(out["receipt"], encoding="utf-8") as stream:
                receipt = json.load(stream)
        files = sorted(os.listdir(work + "/export")) if os.path.isdir(work + "/export") else []
        result = {{"argv": sys.argv[1:], "out": out, "refusal": refusal, "receipt": receipt,
                   "files": files, "hidden": hidden}}
        """,
    )
    flag = "--diagnostic-measure-export"
    validator = Draft202012Validator(json.loads(RECEIPT_SCHEMA.read_text(encoding="utf-8")))
    both = ["uzp_sphere_height.png", "uzp_sphere_normal.png"]
    for name, args in (
        ("plain", []),
        ("script-argument", ["--", str(tmp_path / "script-argument"), flag]),
    ):
        work = tmp_path / name
        work.mkdir()
        status, documents, stderr = cli(painter, "run", path, *(args or [str(work)]))
        assert status == 0, stderr
        (report,) = documents
        assert report["status"] == "ok", report
        assert "diagnostic" not in report
        result = report["result"]
        assert result["refusal"] is None and result["hidden"] == [], (name, result)
        out, receipt = result["out"], result["receipt"]
        assert "non_conformant" not in out and "non_conformant" not in receipt, (name, receipt)
        assert [f["relative_path"] for f in out["files"]] == both, (name, out)
        assert [e.message for e in validator.iter_errors(receipt)] == [], name
        assert receipt["exceptions_relied_on"] == [
            {"exception_id": "EXC-013", "version": 1, "decision": "414", "paths": both},
            {
                "exception_id": "EXC-014",
                "version": 1,
                "decision": "417",
                "paths": ["uzp_sphere_normal.png"],
            },
        ], receipt["exceptions_relied_on"]

    work = tmp_path / "no-height"
    work.mkdir()
    status, documents, stderr = cli(painter, "run", path, str(work), "no-height")
    assert status == 0, stderr
    (report,) = documents
    result = report["result"]
    assert result["out"] is None and result["refusal"].startswith("NotYetSupported: "), result
    assert "its stack's Height has no layer" in result["refusal"], result["refusal"]
    assert "decision 245" in result["refusal"], result["refusal"]
    assert [f for f in result["files"] if f not in ("publication.lock",)] == [], result

    work = tmp_path / "diagnostic"
    work.mkdir()
    status, documents, stderr = cli(painter, "run", path, str(work), flag)
    assert status == 0, stderr
    (report,) = documents
    assert report["status"] == "ok", report
    assert report["diagnostic"] == "diagnostic-measure"
    result = report["result"]
    assert result["refusal"] is None and result["argv"] == [str(work)], result
    out, receipt = result["out"], result["receipt"]
    assert out["non_conformant"] == "diagnostic-measure"
    assert [f["relative_path"] for f in out["files"]] == [
        "uzp_sphere_height.png",
        "uzp_sphere_normal.png",
    ]
    assert [e.message for e in validator.iter_errors(receipt)] == []
    marked = receipt["non_conformant"]
    assert marked["mode"] == "diagnostic-measure" and marked["decision"] == "286"
    assert marked["bypassed"] == [], marked["bypassed"]
    assert any(
        item.startswith("NON-CONFORMANT: diagnostic measure export (decision 286)")
        for item in receipt["manifest_export"]["open_items"]
    ), receipt["manifest_export"]["open_items"]

    work = tmp_path / "production-height"
    work.mkdir()
    status, documents, stderr = cli(painter, "run", path, str(work), "height-only")
    assert status == 0, stderr
    (report,) = documents
    assert report["status"] == "ok" and "diagnostic" not in report, report
    result = report["result"]
    assert result["refusal"] is None, result
    out, receipt = result["out"], result["receipt"]
    assert "non_conformant" not in out and "non_conformant" not in receipt, receipt
    assert [f["relative_path"] for f in out["files"]] == ["uzp_sphere_height.png"]
    assert [e.message for e in validator.iter_errors(receipt)] == []
    assert receipt["exceptions_relied_on"] == [
        {
            "exception_id": "EXC-013",
            "version": 1,
            "decision": "414",
            "paths": ["uzp_sphere_height.png"],
        }
    ], receipt["exceptions_relied_on"]
    assert any(
        item.startswith("RELIES ON EXC-013 v1 (decision 414)")
        for item in receipt["manifest_export"]["open_items"]
    ), receipt["manifest_export"]["open_items"]


def test_run_passes_non_ascii_arguments(painter: Path, tmp_path: Path) -> None:
    """practical-e2e B3: an argument outside the ANSI code page reaches `sys.argv` as given. It
    used to abort the process (`UnicodeDecodeError`, exit status 0xC0000409, no report)."""
    path = script(tmp_path, "import sys\nresult = sys.argv[1:]\n")
    status, documents, stderr = cli(painter, "run", path, "ação ☃", NON_ASCII)
    assert status == 0, stderr
    (report,) = documents
    assert report["status"] == "ok"
    assert report["result"] == ["ação ☃", NON_ASCII]


def test_run_reports_a_host_failure_instead_of_crashing(painter: Path, tmp_path: Path) -> None:
    """practical-e2e B3: a failure of the host around the script, here output it cannot encode
    as UTF-8 (a lone surrogate), is the documented host failure: exit status 3 and one
    `host_error` report, never an uncaught exception that ends the process without one."""
    path = script(tmp_path, 'print("\\udc80")\nresult = 1\n')
    status, documents, _ = cli(painter, "run", path)
    assert status == 3
    (report,) = documents
    assert report["status"] == "host_error"
    assert report["error"]["type"] == "HostError" and report["error"]["message"]
    assert report["gpu_backend"] == BACKENDS[0]


def test_cli_verbs_take_non_ascii_paths(painter: Path, tmp_path: Path) -> None:
    """practical-e2e B2: `run`, `inspect`, `export-bundle` and `export` open paths outside the ANSI
    code page. The arguments used to arrive mangled (`ação ☃ 日本` became `a��o ? ??`), so the
    script and the project were not found."""
    folder = tmp_path / NON_ASCII
    folder.mkdir()
    source = folder / "script ☃.py"
    body = f"""
        import sys
        from uzpainter_native import project
        settings = project.Settings(default_texture_resolution=256)
        project.create({str(PLANE.as_posix())!r}, settings)
        project.save_as(sys.argv[1])
        result = project.file_path()
        """
    source.write_text(textwrap.dedent(body), encoding="utf-8")
    saved = folder / "projeto ☃.uzp"
    status, documents, stderr = cli(painter, "run", str(source), str(saved))
    assert status == 0, stderr
    (report,) = documents
    assert report["status"] == "ok", report
    reported = Path(report["result"])
    assert (reported.parent.name, reported.name) == (NON_ASCII, saved.name) and saved.is_file()

    def verb(*args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [str(painter), *args],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=600,
            check=False,
        )

    inspected = verb("inspect", str(saved))
    assert inspected.returncode == 0, inspected.stderr
    assert Path(json.loads(inspected.stdout)["file"]) == saved
    bundle = folder / "pacote ☃"
    bundled = verb("export-bundle", str(saved), str(bundle))
    assert bundled.returncode == 0, bundled.stderr
    assert json.loads(bundled.stdout)["target"] == str(bundle)
    assert bundle.is_dir() and any(bundle.iterdir())
    delivery = folder / "saída ☃"
    delivery.mkdir()
    recovered = verb("export", "--recover", str(delivery), "--fixed-names", str(folder))
    assert recovered.returncode == 0, recovered.stderr
    [fixed] = json.loads(recovered.stdout)["fixed_names"]
    assert Path(fixed["directory"]) == folder


def test_run_ctrl_break_interrupts_the_script(painter: Path, tmp_path: Path) -> None:
    """practical-e2e B14: Ctrl+Break during a script raises KeyboardInterrupt in it, a structured
    failure (exit status 1 and its report, not 0xC000013A). The host then closes the project the
    script left open, as after any run: its lock is gone."""
    ready = tmp_path / "ready"
    saved = tmp_path / "open.uzp"
    path = script(
        tmp_path,
        f"""
        import pathlib, time
        from uzpainter_native import project
        project.create({str(PLANE.as_posix())!r}, project.Settings(default_texture_resolution=256))
        project.save_as({str(saved.as_posix())!r})
        pathlib.Path({str(ready.as_posix())!r}).write_text("ready")
        while True:
            time.sleep(0.05)
        """,
    )
    process = subprocess.Popen(
        [str(painter), "run", path],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        **NEW_GROUP,
    )
    try:
        deadline = time.monotonic() + 300
        while not ready.exists():
            assert process.poll() is None and time.monotonic() < deadline
            time.sleep(0.05)
        assert Path(f"{saved}.lock").exists()
        os.kill(process.pid, BREAK)
        out, err = process.communicate(timeout=120)
    finally:
        if process.poll() is None:
            process.kill()
    assert process.returncode == 1, (hex(process.returncode & 0xFFFFFFFF), err)
    lines = out.decode("utf-8").splitlines()
    (report,) = [json.loads(line[len(JSON_PREFIX) :]) for line in lines]
    assert report["status"] == "failed"
    assert report["error"]["type"] == "KeyboardInterrupt"
    assert not Path(f"{saved}.lock").exists()


def usage_flags(path: Path) -> set[str]:
    """The options a verb's own usage text names (the string literal from `usage: UzPainter.exe`
    to the end of its statement)."""
    text = path.read_text(encoding="utf-8")
    start = text.index('"usage: UzPainter.exe')
    return set(re.findall(r"--[a-z][a-z0-9-]*", text[start : text.index(";", start)]))


def test_help_prints_every_verb_and_option(painter: Path) -> None:
    """practical-e2e B16: `--help` prints the usage on stdout with exit status 0. It names every
    verb, every option a verb's own usage names and every option the supervisor parses
    (`--preview`, `--mcp-http`, `--token`, `--roots` and `--ledger` were missing). An unknown
    command stays a usage error: the usage on stderr, exit status 2."""
    shown = subprocess.run(
        [str(painter), "--help"], capture_output=True, text=True, timeout=60, check=False
    )
    assert shown.returncode == 0, shown.stderr
    usage = shown.stdout
    for verb in (
        "selftest",
        "inspect",
        "export-bundle",
        "store-census",
        "export",
        "run",
        "uv",
        "cache",
    ):
        assert f"UzPainter.exe {verb} " in usage, verb
    for verb in ("capabilities", "--preview", "--mcp", "--worker", "--help"):
        assert f"UzPainter.exe {verb}" in usage, verb
    supervisor = set(
        re.findall(r'add_argument\("(--[a-z-]+)"', SUPERVISOR_MAIN.read_text(encoding="utf-8"))
    )
    assert {"--preview", "--mcp-http", "--token", "--roots", "--ledger"} <= supervisor
    options = supervisor.union(*(usage_flags(path) for path in VERB_USAGES))
    assert sorted(option for option in options if option not in usage) == []
    unknown = subprocess.run(
        [str(painter), "--no-such-verb"], capture_output=True, text=True, timeout=60, check=False
    )
    assert unknown.returncode == 2
    assert unknown.stdout == "" and unknown.stderr == usage


@pytest.mark.parametrize("backend", BACKENDS)
def test_run_with_an_unavailable_backend(painter: Path, tmp_path: Path, backend: str) -> None:
    """3.3 (decision 111): explicit device failure on either backend leaves CPU operations
    working: the script and project create, save and reopen succeed. The first Python call that
    uses the GPU, a `painter_viewport` capture (phase2.2_preview-capture, decision 148), creates
    its device on that backend and raises `gpu_backend_unavailable` before anything is written,
    with the revision unchanged. It needs an OCIO project (the bundle of tests/preview/conftest.py):
    on a Legacy one the display configuration is refused first."""
    from tests.preview.conftest import ocio_bundle

    bundle = ocio_bundle(painter, tmp_path / "fixture")
    path = script(
        tmp_path,
        f"""
        import os, sys, uzpainter_native
        from uzpainter_native import project
        project.create({str(PLANE.as_posix())!r})
        project.save_as(sys.argv[1] + "/unavailable.uzp")
        project.close()
        project.open(sys.argv[1] + "/unavailable.uzp")
        reopened = project.file_path()
        project.close()
        project.open({str(bundle)!r})
        before = project.revision()
        try:
            uzpainter_native.render.capture(sys.argv[1] + "/vp.png", "painter_viewport", size=(8,
                8))
            refused = None
        except RuntimeError as error:
            refused = str(error)
        result = {{"refused": refused, "same": project.revision() == before,
                  "open": project.is_open(), "path": reopened,
                  "written": os.path.exists(sys.argv[1] + "/vp.png"), "argv": sys.argv[1:]}}
        """,
    )
    status, documents, _ = cli(
        painter, "run", path, str(tmp_path), "--gpu-backend", backend, "--test-gpu-unavailable"
    )
    assert status == 0
    (report,) = documents
    assert report["gpu_backend"] == backend
    result = report["result"]
    assert result["refused"] and result["refused"].startswith("gpu_backend_unavailable"), result
    assert backend in result["refused"]
    assert "device creation disabled by --test-gpu-unavailable" in result["refused"]
    assert result["same"] and result["open"] and not result["written"]
    assert Path(result["path"]).name == "unavailable.uzp"
    assert result["argv"] == [str(tmp_path)]


def test_run_passes_gpu_failure_flag_after_separator(painter: Path, tmp_path: Path) -> None:
    """After `--`, the device-failure flag belongs to the script."""
    path = script(tmp_path, "import sys\nresult = sys.argv[1:]\n")
    status, documents, stderr = cli(painter, "run", path, "--", "--test-gpu-unavailable")
    assert status == 0, stderr
    (report,) = documents
    assert report["status"] == "ok"
    assert report["result"] == ["--test-gpu-unavailable"]


def test_run_takes_a_gpu_deadline_before_the_separator(painter: Path, tmp_path: Path) -> None:
    """`--gpu-deadline-ms <ms>` before `--` is the host's (1 to 86400000, as the worker's); it never
    reaches the script, and after `--` it is the script's argument."""
    path = script(tmp_path, "import sys\nresult = sys.argv[1:]\n")
    for args, argv in (
        (["a", "--gpu-deadline-ms", "1"], ["a"]),
        (["--gpu-deadline-ms", "86400000", "a"], ["a"]),
        (["--", "--gpu-deadline-ms", "5"], ["--gpu-deadline-ms", "5"]),
    ):
        status, documents, stderr = cli(painter, "run", path, *args)
        assert status == 0, stderr
        (report,) = documents
        assert report["status"] == "ok" and report["result"] == argv, (args, report)


def test_capabilities_prints_the_shipped_manifest(painter: Path, tmp_path: Path) -> None:
    """3.4: `capabilities` prints the manifest, which validates against the schema and is the
    generator's; `uzpainter_native.capabilities` reads the same file and names the profile."""
    status, documents, _ = cli(painter, "capabilities")
    assert status == 0
    (manifest,) = documents
    validator = Draft202012Validator(json.loads(SCHEMA.read_text(encoding="utf-8")))
    assert [e.message for e in validator.iter_errors(manifest)] == []
    assert manifest == generate()
    path = script(
        tmp_path,
        """
        from uzpainter_native import capabilities
        manifest = capabilities.manifest()
        result = {"profile": capabilities.profile(), "compat": manifest["compat_profile"],
                  "entries": len(manifest["entries"]),
                  "entry": capabilities.entry("uzpainter_native.capabilities.profile"),
                  "none": capabilities.entry("uzpainter_native.no_such_symbol")}
        """,
    )
    status, documents, _ = cli(painter, "run", path)
    assert status == 0
    result = documents[0]["result"]
    assert result["profile"] == result["compat"] == "painter-12.1-api-0.3.7"
    assert result["entries"] == len(manifest["entries"])
    assert result["entry"]["symbol"] == "uzpainter_native.capabilities.profile"
    assert result["none"] is None
    assert cli(painter, "capabilities", "extra")[0] == 2


def test_inspect_prints_the_recipe_dump_of_a_project_open_elsewhere(
    painter: Path, tmp_path: Path
) -> None:
    """phase2.1_recipe-dump-manifest-blocks 2.3, 3.3: while a script holds the project open (its
    lock taken), `UzPainter.exe inspect <file> --recipe` prints exactly what
    `uzpainter_native.project.dump_recipe()` returns for that revision, and the report's digest is
    the dump's; the script's lock is untouched and it commits afterwards. No GPU is used."""
    path = script(
        tmp_path,
        f"""
        import json, subprocess, sys
        import uzpainter_native
        from uzpainter_native import project, layerstack as ls, textureset as ts
        from uzpainter_native import colormanagement as cm
        exe, work = sys.argv[1], sys.argv[2]
        project.create({str(PLANE.as_posix())!r}, project.Settings(default_texture_resolution=256))
        fill = ls.insert_fill(ls.InsertPosition.from_textureset_stack(ts.get_active_stack()))
        fill.set_source(ts.ChannelType.Height, cm.Color(0.25, 0.25, 0.25, "Raw"))
        project.save_as(work + "/open.uzp")
        dump = project.dump_recipe()
        def inspect(*flags):
            done = subprocess.run([exe, "inspect", work + "/open.uzp", *flags],
                                  capture_output=True, text=True, encoding="utf-8")
            return done.returncode, done.stdout, done.stderr
        recipe = inspect("--recipe")
        report = inspect()
        fill.set_opacity(0.5, ts.ChannelType.Height)
        printed = json.loads(recipe[1]) if recipe[0] == 0 else recipe[2]
        result = {{"dump": dump, "recipe": [recipe[0], printed],
                   "report": json.loads(report[1])["recipe_digest"], "after": project.revision()}}
        """,
    )
    status, documents, stderr = cli(painter, "run", path, "--", str(painter), str(tmp_path))
    assert status == 0, stderr
    [report] = documents
    result = report["result"]
    assert result["recipe"][0] == 0, result["recipe"][1]
    assert result["recipe"][1] == result["dump"]
    assert result["report"] == {"available": True, "digest": result["dump"]["digest"]}
    assert result["after"] == result["dump"]["revision"] + 1


# ── Persistent caches (decision 253) ────────────────────────────────────────────────────────────

# A saved project with a bitmap and two uniform fills on BaseColor and Height.
CACHE_PROJECT = """
import sys
from uzpainter_native import colormanagement as cm, layerstack as ls, project, resource
from uzpainter_native import textureset as ts
work, plane, images = sys.argv[1], sys.argv[2], sys.argv[3]
CT = ts.ChannelType
project.create(plane, project.Settings(default_texture_resolution=512))
top = lambda: ls.InsertPosition.from_textureset_stack(ts.get_active_stack())
checker = resource.import_project_resource(images + "/checker-16.png", resource.Usage.TEXTURE)
base = ls.insert_fill(top())
base.active_channels = {CT.BaseColor, CT.Height}
base.set_source(CT.BaseColor, checker.identifier())
base.set_source(CT.Height, cm.Color(0.25, 0.25, 0.25, "Raw"))
for value in (0.3, 0.7):
    fill = ls.insert_fill(top())
    fill.active_channels = {CT.BaseColor, CT.Height}
    fill.set_source(CT.BaseColor, cm.Color(value, 1 - value, 0.4))
    fill.set_source(CT.Height, cm.Color(value, value, value, "Raw"))
    fill.set_opacity(0.5, CT.BaseColor)
    fill.set_opacity(0.5, CT.Height)
project.save_as(work + "/cached.uzp")
result = project.revision()
"""
# An export of the saved project's BaseColor and Height into the folder its second argument
# names: the files' hashes.
CACHE_EXPORT = """
import sys
from uzpainter_native import export, project
work, folder = sys.argv[1], sys.argv[2]
project.open(work + "/cached.uzp")
def channels(name, layout):
    return [{"destChannel": c, "srcChannel": c, "srcMapType": "documentMap", "srcMapName": name}
            for c in (["R", "G", "B"] if layout == "RGB" else ["L"])]
maps = [{"fileName": "$textureSet_" + n, "channels": channels(n, layout)}
        for n, layout in (("baseColor", "RGB"), ("height", "L"))]
out = export.export_project_textures({
    "exportShaderParams": False, "exportPath": work + "/" + folder, "defaultExportPreset": "p",
    "exportPresets": [{"name": "p", "maps": maps}], "exportList": [{"rootPath": "uzp_plane"}],
    "exportParameters": [{"parameters": {"fileFormat": "png", "bitDepth": "16", "dithering": False,
                                         "paddingAlgorithm": "passthrough"}}]})
result = {f["relative_path"]: f["sha256"] for f in out["files"]}
"""


def cache_cli(exe: Path, env: dict[str, str], *args: str) -> tuple[int, list[Any], str, str]:
    """Exit status, the `UZP_JSON:` documents, the other standard output and the standard error
    of `UzPainter.exe <args>` under `env`."""
    process = subprocess.run(
        [str(exe), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=600,
        check=False,
        env=env,
    )
    lines = process.stdout.splitlines()
    documents = [
        json.loads(line[len(JSON_PREFIX) :]) for line in lines if line.startswith(JSON_PREFIX)
    ]
    other = "\n".join(line for line in lines if not line.startswith(JSON_PREFIX))
    return process.returncode, documents, other, process.stderr


def cache_env(root: Path) -> dict[str, str]:
    """The test's environment with the caches on under `root` (tests/conftest.py turns them off
    for every other test)."""
    env = {key: value for key, value in os.environ.items() if key != "UZP_NO_CACHE"}
    env["UZP_CACHE_DIR"] = str(root)
    return env


def entries(area: Path) -> dict[str, tuple[int, bytes]]:
    """Each entry of a cache area by name: its last-write time and its bytes."""
    if not area.is_dir():
        return {}
    return {
        path.name: (path.stat().st_mtime_ns, path.read_bytes())
        for path in sorted(area.iterdir())
        if len(path.name) == 64
    }


def test_cache_command_reports_and_clears(painter: Path, tmp_path: Path) -> None:
    """decision 253: `UzPainter.exe cache info` prints the root and each area's entries and bytes,
    and whether this process has the caches on: not under `--no-cache` or `UZP_NO_CACHE=1`.
    `cache clear` removes every entry and temporary file of the areas and nothing else; another
    subcommand is a usage error. `--help` names the verb and `--no-cache`."""
    root = tmp_path / "cache"
    env = cache_env(root)
    status, _, printed, err = cache_cli(painter, env, "cache", "info")
    assert status == 0, err
    empty = {"entries": 0, "bytes": 0}
    assert json.loads(printed) == {
        "root": str(root),
        "enabled": True,
        "areas": {"eval": empty, "lighting": empty},
    }
    for args, extra in (
        (("--no-cache", "cache", "info"), {}),
        (("cache", "info"), {"UZP_NO_CACHE": "1"}),
    ):
        status, _, printed, err = cache_cli(painter, {**env, **extra}, *args)
        assert status == 0, err
        assert json.loads(printed)["enabled"] is False, args
    (root / "eval").mkdir(parents=True)
    (root / "eval" / ("a" * 64)).write_bytes(b"x" * 100)
    (root / "eval" / ("b" * 64 + ".tmp-1-2-3")).write_bytes(b"y" * 10)
    (root / "eval" / "keep.txt").write_bytes(b"not an entry")
    (root / "lighting").mkdir()
    (root / "lighting" / ("c" * 64)).write_bytes(b"z" * 7)
    status, _, printed, err = cache_cli(painter, env, "cache", "info")
    assert status == 0, err
    assert json.loads(printed)["areas"] == {
        "eval": {"entries": 2, "bytes": 110},
        "lighting": {"entries": 1, "bytes": 7},
    }
    status, _, printed, err = cache_cli(painter, env, "cache", "clear")
    assert status == 0, err
    assert json.loads(printed) == {
        "root": str(root),
        "areas": {
            "eval": {"removed": 2, "bytes": 110, "skipped": 0},
            "lighting": {"removed": 1, "bytes": 7, "skipped": 0},
        },
    }
    assert sorted(p.name for p in (root / "eval").iterdir()) == ["keep.txt"]
    assert list((root / "lighting").iterdir()) == []
    status, _, _, err = cache_cli(painter, env, "cache", "drop")
    assert status == 2 and err == "usage: UzPainter.exe cache info | clear\n"
    usage = subprocess.run(
        [str(painter), "--help"], capture_output=True, text=True, timeout=60, check=False
    ).stdout
    assert "UzPainter.exe cache info | clear" in usage and "--no-cache" in usage


# The export of CACHE_EXPORT, then the share the process was given and the threads it holds.
THREADS_AND_PRIORITY = (
    """
import os
threads = len(os.listdir("/proc/self/task"))
priority = os.getpriority(os.PRIO_PROCESS, 0)
"""
    if os.name != "nt"
    else """
import ctypes, os
from ctypes import wintypes
class Entry(ctypes.Structure):
    _fields_ = [(name, wintypes.DWORD) for name in
                ("size", "usage", "thread", "owner", "priority", "delta", "flags")]
kernel = ctypes.WinDLL("kernel32")
kernel.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
snapshot = wintypes.HANDLE(kernel.CreateToolhelp32Snapshot(4, 0))
entry, threads = Entry(size=ctypes.sizeof(Entry)), 0
found = kernel.Thread32First(snapshot, ctypes.byref(entry))
while found:
    threads += entry.owner == os.getpid()
    found = kernel.Thread32Next(snapshot, ctypes.byref(entry))
kernel.CloseHandle(snapshot)
kernel.GetCurrentProcess.restype = ctypes.c_void_p
kernel.GetPriorityClass.argtypes = [ctypes.c_void_p]
priority = kernel.GetPriorityClass(kernel.GetCurrentProcess())
"""
)
SHARE_EXPORT = (
    CACHE_EXPORT
    + THREADS_AND_PRIORITY
    + """
result = {"files": result, "threads": threads, "priority": priority,
          "share": [os.environ.get("UZP_THREADS"), os.environ.get("UZP_MEMORY_GB")]}
"""
)


def test_a_process_takes_the_share_of_the_machine_it_is_given(
    painter: Path, tmp_path: Path
) -> None:
    """`--threads` and `--memory-gb` before the command, or `UZP_THREADS` and `UZP_MEMORY_GB`,
    bound the threads and the memory of the process and reach its children through the
    environment; without them it takes half of the machine's threads. It runs below normal priority.
    The files keep their bytes. A value that is no share is a usage error."""
    make = script(tmp_path, CACHE_PROJECT)
    export = tmp_path / "export.py"
    export.write_text(SHARE_EXPORT, encoding="utf-8")
    base = {k: v for k, v in os.environ.items() if k not in ("UZP_THREADS", "UZP_MEMORY_GB")}
    status, documents, _, err = cache_cli(
        painter, base, "run", make, str(tmp_path), str(PLANE), str(PROBE_IMAGES)
    )
    assert status == 0 and documents[0]["status"] == "ok", (err, documents)

    def shared(folder: str, env: dict[str, str], *flags: str) -> dict[str, Any]:
        command = (*flags, "run", str(export), "--test-gpu-unavailable", str(tmp_path), folder)
        status, documents, _, err = cache_cli(painter, base | env, *command)
        assert status == 0 and documents[0]["status"] == "ok", (err, documents)
        result: dict[str, Any] = documents[0]["result"]
        return result

    alone = shared("alone", {}, "--threads", "1", "--memory-gb", "1")
    nine = shared("nine", {"UZP_THREADS": "9", "UZP_MEMORY_GB": "2"}, "--headless")
    assert alone["share"] == ["1", "1"] and nine["share"] == ["9", "2"]
    assert nine["threads"] - alone["threads"] == 8
    whole = shared("whole", {})
    assert whole["files"] == alone["files"] == nine["files"]
    assert whole["threads"] - alone["threads"] == (os.cpu_count() or 2) // 2 - 1
    below_normal = 0x4000 if os.name == "nt" else 10  # the priority class; the nice value
    assert alone["priority"] == nine["priority"] == whole["priority"] == below_normal

    for args, env, option in (
        (("--threads", "0", "cache", "info"), {}, "--threads"),
        (("--memory-gb", "4.5", "cache", "info"), {}, "--memory-gb"),
        (("--threads",), {}, "--threads"),
        (("cache", "info"), {"UZP_THREADS": "many"}, "UZP_THREADS"),
    ):
        status, _, printed, err = cache_cli(painter, base | env, *args)
        assert (status, printed) == (2, "") and err.startswith(option), (args, err)
        assert "a whole number from 1 to 1024" in err


def test_persistent_results_serve_a_later_process_byte_for_byte(
    painter: Path, tmp_path: Path
) -> None:
    """decision 253: the export of a saved project stores the read-outs it evaluated; a later
    process exporting the same revision is served them (the entries are marked used, none is
    added) and writes the same bytes, as does a process under `--no-cache`, which neither reads
    nor writes the cache. Damaged entries are recomputed and written again bit for bit; an
    export after `cache clear` stores them anew."""
    root = tmp_path / "cache"
    env = cache_env(root)
    area = root / "eval"
    make = script(tmp_path, CACHE_PROJECT)
    export = tmp_path / "export.py"
    export.write_text(CACHE_EXPORT, encoding="utf-8")

    def run_export(folder: str, *flags: str) -> dict[str, str]:
        status, documents, _, err = cache_cli(
            painter,
            env,
            *flags,
            "run",
            str(export),
            "--test-gpu-unavailable",
            str(tmp_path),
            folder,
        )
        assert status == 0, err
        [report] = documents
        assert report["status"] == "ok", report
        files: dict[str, str] = report["result"]
        return files

    status, documents, _, err = cache_cli(
        painter, env, "--no-cache", "run", make, str(tmp_path), str(PLANE), str(PROBE_IMAGES)
    )
    assert status == 0 and documents[0]["status"] == "ok", (err, documents)
    assert entries(area) == {}

    cold = run_export("cold")
    stored = entries(area)
    assert sorted(cold) == ["uzp_plane_baseColor.png", "uzp_plane_height.png"]
    assert len(stored) == 2  # one read-out per channel

    warm = run_export("warm")
    served = entries(area)
    assert warm == cold
    assert served.keys() == stored.keys()
    assert all(served[name][1] == stored[name][1] for name in stored)
    assert all(served[name][0] > stored[name][0] for name in stored), "every entry was served"

    uncached = run_export("uncached", "--no-cache")
    assert uncached == cold
    assert entries(area) == served, "--no-cache neither reads nor writes the cache"

    for name in stored:
        damaged = bytearray(stored[name][1])
        damaged[-1] ^= 0xFF
        (area / name).write_bytes(bytes(damaged))
    recomputed = run_export("recomputed")
    assert recomputed == cold
    assert {name: data for name, (_, data) in entries(area).items()} == {
        name: data for name, (_, data) in stored.items()
    }

    status, _, printed, err = cache_cli(painter, env, "cache", "clear")
    assert status == 0, err
    assert json.loads(printed)["areas"]["eval"]["removed"] == 2
    assert entries(area) == {}
    assert run_export("after-clear") == cold
    assert entries(area).keys() == stored.keys()


CLI_EXPORT = """
import ctypes, json, os, sys
from uzpainter_native import project, export, layerstack as ls, textureset as ts
from uzpainter_native import colormanagement as cm, resource, application
store, destination, plane, mask_path, mode = sys.argv[1:]
if os.path.exists(store):
    project.open(store)
else:
    project.create(plane, project.Settings(default_texture_resolution=256))
    layer = ls.insert_fill(ls.InsertPosition.from_textureset_stack(ts.get_active_stack()))
    layer.active_channels = {ts.ChannelType.Height}
    layer.set_source(ts.ChannelType.Height, cm.Color(0.25, 0.25, 0.25, "Raw"))
    layer.add_mask(ls.MaskBackground.Black)
    mask = resource.import_project_resource(mask_path, resource.Usage.TEXTURE)
    fill = ls.insert_fill(ls.InsertPosition.inside_node(layer, ls.NodeStack.Mask))
    fill.set_source(None, mask.identifier())
    project.save_as(store)
config = {
    "exportPath": destination, "exportShaderParams": False, "defaultExportPreset": "height",
    "exportPresets": [{"name": "height", "maps": [{"fileName": "$textureSet_height",
        "channels": [{"destChannel": "L", "srcChannel": "L",
                      "srcMapType": "documentMap", "srcMapName": "height"}],
        "parameters": {"fileFormat": "png", "bitDepth": "16",
                       "dithering": False, "paddingAlgorithm": "infinite"}}]}],
    "exportList": [{"rootPath": "uzp_plane"}]
}
def loaded():
    names = ("D3D12Core.dll", "vulkan-1.dll")
    if os.name != "nt":
        with open("/proc/self/maps") as maps:
            text = maps.read()
        return {name: name == "vulkan-1.dll" and "/libvulkan.so" in text for name in names}
    kernel32 = ctypes.WinDLL("kernel32")
    kernel32.GetModuleHandleW.argtypes = [ctypes.c_wchar_p]
    kernel32.GetModuleHandleW.restype = ctypes.c_void_p
    return {name: bool(kernel32.GetModuleHandleW(name)) for name in names}
if mode == "refused":
    before = loaded()
    config["defaultExportPreset"] = "missing-preset"
    try:
        export.start(config).wait()
        raise AssertionError("invalid preset succeeded")
    except ValueError:
        result = {"before": before, "after": loaded(), "exists": os.path.exists(destination)}
elif mode == "paused":
    application.enable_engine_computations(False)
    job = export.start(config)
    result = {"job": job.id, "status": job.status, "loaded": loaded()}
else:
    print("before export")
    job = export.start(config)
    result = {"job": job.id} if mode == "async" else job.wait()
    print("script returned", file=sys.stderr)
"""


def run_cli_export(
    painter: Path, tmp_path: Path, backend: str, mode: str, *, unavailable: bool = False
) -> tuple[dict[str, Any], Path]:
    path = script(tmp_path, CLI_EXPORT)
    destination = tmp_path / (mode + ("-cpu" if unavailable else "-" + backend))
    flags = ("--test-gpu-unavailable",) if unavailable else ()
    status, reports, err = cli(
        painter,
        "run",
        path,
        "--gpu-backend",
        backend,
        *flags,
        str(tmp_path / "project.uzp"),
        str(destination),
        str(PLANE),
        str(PROBE_IMAGES / "mask-left-half.png"),
        mode,
    )
    assert status == 0, (reports, err)
    [report] = reports
    assert report["status"] == "ok", report
    assert "project left open was not closed" not in err
    assert report["gpu_backend"] == backend
    if mode in {"sync", "async"}:
        assert report["stdout"] == "before export\n"
        assert report["stderr"] == "script returned\n"
    return report, destination


@pytest.mark.parametrize("backend", BACKENDS)
def test_cli_export_refusal_and_paused_job_create_no_device(
    painter: Path, tmp_path: Path, backend: str
) -> None:
    refused, destination = run_cli_export(painter, tmp_path, backend, "refused")
    assert refused["result"] == {
        "before": {"D3D12Core.dll": False, "vulkan-1.dll": False},
        "after": {"D3D12Core.dll": False, "vulkan-1.dll": False},
        "exists": False,
    }
    assert not destination.exists()
    paused, destination = run_cli_export(painter, tmp_path, backend, "paused")
    assert paused["result"]["status"] == "queued"
    assert not any(paused["result"]["loaded"].values())
    assert not destination.exists()


@pytest.mark.parametrize("mode", ["sync", "async"])
def test_cli_export_unavailable_fixture_keeps_cpu_and_joins_jobs(
    painter: Path, tmp_path: Path, mode: str
) -> None:
    _, destination = run_cli_export(painter, tmp_path, "vulkan", mode, unavailable=True)
    receipt = json.loads((destination / "generations/000001/receipt.json").read_text())
    assert receipt["backend"] == "cpu"
    assert receipt["adapter"] is None and receipt["driver"] is None
    assert (destination / "current.json").is_file()


@pytest.mark.skipif(os.environ.get("UZP_NO_GPU") == "1", reason="CLI export hardware lane")
@pytest.mark.parametrize("backend", BACKENDS)
@pytest.mark.parametrize("mode", ["sync", "async"])
def test_cli_export_uses_selected_gpu_and_equals_cpu(
    painter: Path, tmp_path: Path, backend: str, mode: str
) -> None:
    _, cpu = run_cli_export(painter, tmp_path, backend, "sync", unavailable=True)
    _, gpu = run_cli_export(painter, tmp_path, backend, mode)
    receipt = json.loads((gpu / "generations/000001/receipt.json").read_text())
    assert receipt["backend"] == backend
    assert receipt["adapter"] and receipt["adapter"] != "unknown"
    assert receipt["driver"] and receipt["driver"] != "unknown"

    def maps(folder: Path) -> dict[str, bytes]:
        return {p.name: p.read_bytes() for p in (folder / "generations/000001/files").glob("*.png")}

    assert maps(gpu) and maps(gpu) == maps(cpu)


CLI_PAUSE_RACE = """
import threading, time
from ctypes import wintypes
kernel32 = ctypes.WinDLL("kernel32")
class Entry(ctypes.Structure):
    _fields_ = [("size", wintypes.DWORD), ("usage", wintypes.DWORD),
                ("id", wintypes.DWORD), ("owner", wintypes.DWORD),
                ("base", wintypes.LONG), ("delta", wintypes.LONG), ("flags", wintypes.DWORD)]
kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
kernel32.Thread32First.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
kernel32.Thread32Next.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
kernel32.OpenThread.restype = wintypes.HANDLE
kernel32.OpenThread.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.SuspendThread.argtypes = [wintypes.HANDLE]
kernel32.ResumeThread.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]

def threads():
    snapshot = kernel32.CreateToolhelp32Snapshot(4, 0)
    try:
        entry = Entry()
        entry.size = ctypes.sizeof(entry)
        found = set()
        more = kernel32.Thread32First(snapshot, ctypes.byref(entry))
        while more:
            if entry.owner == os.getpid():
                found.add(entry.id)
            more = kernel32.Thread32Next(snapshot, ctypes.byref(entry))
        return found
    finally:
        kernel32.CloseHandle(snapshot)

application.enable_engine_computations(False)
before = threads()
job = export.start(config)
time.sleep(0.1)
created = threads() - before
assert len(created) == 1, created
handle = kernel32.OpenThread(2, False, created.pop())
assert handle
assert kernel32.SuspendThread(handle) != 0xffffffff
# Hold only this child process's new job worker until the host has entered its wait.
def pause_later():
    try:
        time.sleep(0.25)
        application.enable_engine_computations(False)
    finally:
        kernel32.ResumeThread(handle)
        kernel32.CloseHandle(handle)
    with open(destination + ".paused", "w") as marker:
        marker.write(job.status)
try:
    application.enable_engine_computations(True)
    threading.Thread(target=pause_later).start()
except BaseException:
    kernel32.ResumeThread(handle)
    kernel32.CloseHandle(handle)
    raise
result = {"job": job.id}
"""


@pytest.mark.skipif(os.name != "nt", reason="suspends one thread of the program through kernel32")
def test_cli_export_pause_during_host_wait_does_not_hang(painter: Path, tmp_path: Path) -> None:
    source = CLI_EXPORT.split('if mode == "refused":')[0] + CLI_PAUSE_RACE
    path = script(tmp_path, source)
    destination = tmp_path / "export"
    process = subprocess.run(
        [
            str(painter),
            "run",
            path,
            "--test-gpu-unavailable",
            str(tmp_path / "project.uzp"),
            str(destination),
            str(PLANE),
            str(PROBE_IMAGES / "mask-left-half.png"),
            "race",
        ],
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=20,
        check=False,
    )
    assert process.returncode == 0, (process.stdout, process.stderr)
    [line] = process.stdout.splitlines()
    assert line.startswith(JSON_PREFIX), line
    report = json.loads(line[len(JSON_PREFIX) :])
    assert report["status"] == "ok", report
    assert report["stdout"] == report["stderr"] == ""
    assert "project left open was not closed" not in process.stderr
    assert (tmp_path / "export.paused").read_text() in {"queued", "cancelled"}
    assert not destination.exists()
