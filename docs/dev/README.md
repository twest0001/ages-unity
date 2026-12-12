# Contributing and building

This page is for people who change AGES itself. If you only use the packages, the root [`README.md`](../../README.md) is enough.

## Layout

- `native/`: the C ABI headers (`native/include/ages/`), the loader (`native/loader/`), shared core (`native/core/`), an engine-free console host (`native/hosts/`), and one folder per system under `native/systems/<name>/` (public header in `include/ages/`, our code in `src/`, Unreal-derived code only in `epic/`).
- `Packages/`: the Unity packages. Prebuilt libraries ship in `Plugins/<OS>/x86_64/`.
- `Assets/`, `ProjectSettings/`: the Unity project that opens the packages, with sample scenes and demos.
- `docs/`: [`ARCHITECTURE.md`](../ARCHITECTURE.md) (ABI, hot swap, threading, licence rules), [`EDITOR-UX.md`](../EDITOR-UX.md) (editor house style), [`SOURCES.md`](../SOURCES.md) (provenance of ported and vendored code), `systems/<name>/DESIGN.md` (one per system, plus `EDITOR.md` where the system has editor tools).

In the design documents, "Track A to D" labels name the work packages a system was ported in (typically A native core, B second native area such as collision or shaders, C glue and tests, D the Unity binding). They are kept as module labels.

## Build the native libraries

```
scripts/build.sh [linux|windows|all] [debug|release] [--install]
```

Output goes to `native/out/<preset>/`. `--install` copies stripped release binaries into the packages' `Plugins/` folders and fails if a shipped binary contains a build machine path. The script re-runs itself inside a `distrobox` container named `ages-build` (Fedora with cmake, ninja, GCC, clang and MinGW-w64) when the tools are missing. Windows libraries are cross-built with MinGW and are not run.

Presets: `linux-debug` (clang, with ASan and UBSan, used by the native tests only), `linux-release`, `win-debug`, `win-release`.

## Test

- `scripts/test_native.sh`: builds, then runs every native check (ctest, `ages_host_cli` hot-swap tests, fuzz smoke) and prints one `AGES-PASS` or `AGES-FAIL` line per item. Logs go to `native/build/test_logs/`.
- `scripts/check_unloadable.sh`: fails if a library cannot be unloaded cleanly.
- `scripts/release_check.sh`: the release gate (disclosure text, licence files in every package, banned names, binaries free of build paths).
- Unity batch validators print `AGES-PASS` or `AGES-FAIL` per check. Each package's README or manual names its entry point (for example `Ages.Pcg.Tests.Validators.RunAllRuntime`); the whole-project run is `Ages.EditorTools.Validation.Run`. EditMode and PlayMode tests run through the Unity Test Runner.

## Generated bindings

The C# bindings in `Packages/*/Runtime/Generated/` are generated from the public headers:

```
python3 -I scripts/gen_bindings.py          # regenerate
python3 -I scripts/gen_bindings.py --check  # fail when stale
```

Any edit to a public header, even a comment, makes the generated file stale; run the generator before opening Unity, or the binding validator fails. A new system header needs its package to exist, otherwise the generator stops for every system.

## Rules that are easy to break

- Code derived from Unreal Engine lives only in `epic/` (native) and `EpicDerived/` (Unity) folders, each file with the header from [`ARCHITECTURE.md`](../ARCHITECTURE.md) §1a. Never put derived code in our own files, and never apply MIT to a derived file.
- Nothing under `native/` may include or assume a Unity type (`scripts/check_unloadable.sh` greps for it).
- Do not use Unreal product names as product, package or feature names. `scripts/release_check.sh` scans for them.
- Editor tools follow [`EDITOR-UX.md`](../EDITOR-UX.md): UI Toolkit, undo, no modal dialogs, a debugger window per system.
- Editing C# while a Unity batch run is going recompiles the project and can kill the run.

## Historical notes

- [`SCOPE-ALL.md`](SCOPE-ALL.md): the survey of Unreal Engine systems and the order they were taken in.
- `status/<system>/`: per-system build notes from when each system was brought up (what was built, what was tested, what was left). They are snapshots, not current status; [`../STATUS.md`](../STATUS.md) is the current status.
- `geom/`: the file lists used when porting geometry processing.
