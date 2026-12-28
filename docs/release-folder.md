# The release folder and the installer

What users run, how it is built, and how a version reaches GitHub.

## 1. The folder

```powershell
zig build release -Doptimize=ReleaseFast
```

writes `zig-out/release`, emptied first:

| Path | Content |
|---|---|
| `bin/` | `UzPainter.exe` and its run-time files: libraries, embedded Python, assets, `capabilities.json` |
| `adapters/` | The pipeline adapters |
| `LICENSE`, `NOTICE`, `LICENSES/` | The licence, the attribution, and the licence files of each third-party package |
| `MICROSOFT-TERMS.txt` | The terms for the Microsoft files in `bin/`; the installer shows them with the licence (`python -m tools.installer.license_rtf` writes that text) |

It holds no debug files and no test programs, writes nothing beside itself when it runs, and needs only Windows. A Debug
build is refused: it is far too slow to paint with (`src/evaluator/PRODUCTION.md` §1).

`UzPainter.exe --version` prints the version, the last commit that changed the program, whether there were uncommitted
changes, the build mode and the production profile, as JSON.

## 2. The installer

```powershell
dotnet build tools/installer/UzPainter.wixproj -c Release
```

makes `zig-out/installer/UzPainter-<version>-windows-x64.msi` from that folder. It needs the .NET SDK; WiX 5 comes from
NuGet. The MSI installs for all users into `Program Files\UzmiGames\UzPainter`, adds its `bin` to `PATH`, and replaces an
older version. `msiexec /i <file> /qn` installs without a window. It is not signed.

The icon of the program, of its window and of the installer is `src/UzPainter.ico`, the mark of the studio.

## 3. A version

The version stands in `build.zig.zon`, `pyproject.toml` and `kAppVersion` (`src/python/session.h`);
`tests/toolchain/test_installer.py` keeps the three equal.

1. Raise it in the three files and collect the changelog: `rulebook changelog release <version>`.
2. Try it: run the `Release` workflow by hand on GitHub. The MSI and the zip are the artifact of the run.
3. Push the tag `v<version>`. The workflow refuses a tag that is not the version, builds the folder and the MSI, installs
   it, runs the installed program, removes it, and drafts the release with the MSI, the zip and `SHA256SUMS.txt`. The page
   is `.github/release-notes.md`.
4. Read the draft and publish it by hand. No release blocker of `docs/licensing-and-clean-room.md` may be open.
