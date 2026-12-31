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

## 4. Renewing a copy

```powershell
python -m tools.renew_copy <folder of the copy>                  # shows what would happen
python -m tools.renew_copy <folder of the copy> --yes            # does it
python -m tools.renew_copy <folder of the copy> --back [--yes]   # puts the kept version back
```

Before it, `python -m pytest tools/consumers/same_results.py -s -p no:cacheprovider` does real work of Assets3D with both programs
and compares the files (about 1.5 minutes).

`--release <folder>` takes another release folder than `zig-out/release`. A copy holds the program in `zig-out/bin` or
in `bin`; `adapters`, the licences and the notices lie at its top.

- It refuses while any executable inside the copy runs, and names it. It never stops a process.
- It refuses a release folder built with uncommitted changes or without optimization, as `--version` says.
- Without `--yes` it only lists: files that change, new ones, ones no longer in the release, and everything that is not
  the program's, which is left alone.
- The version replaced is kept whole in `UzPainter-<first 8 of the old executable's sha256>.zip` in the copy. Older
  zips of that name are listed, and deleted with `--yes`. `--back` keeps the zip.
- Files are replaced one by one, the executable last, and every sha256 is compared at the end. After a break, run it
  again with the same release to finish, or with `--back --yes` to return.
- `uzpainter-copy.json` lists the program's files. Only a file listed there is removed when a release no longer has it:
  in a copy made by hand, the first renewal leaves such a file and lists it as not the program's.
  `uzpainter-renewing.json` exists only while a replacement is unfinished.

The command does not replace the other steps before an update: warning the sessions that use the copy, and comparing
results (`AGENTS.override.md`).
