# Architecture: hot-swappable native system libraries

*How the native libraries, the C ABI, hot swap and the Unity bindings fit together, and how code derived from Unreal Engine source is kept apart from AGES's own code.*

**Names:** AGES (Awesome Game Engine Systems). C prefix `ages_`, internal C++ namespace `ages::`, C# namespace `Ages`, packages `com.twest.ages*`. Contracts committed with this doc: `native/include/ages/ages_abi.h`, `ages_plugin.h` and `ages_loader.h`.

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Code provenance | Systems may **port Unreal Engine 5.9+ source**. Ported code lives only in `epic/` folders, keeps Epic's notices, and is licensed only under the UE EULA. Our own code (ABI, loader, core, bindings, VG) stays separate (§1a). |
| Engine neutrality | Libraries know **no engine**. Axes, handedness, units, matrices, memory, logging, files and threads all cross the ABI as declared conventions or callbacks. Unity is the first binding: a thin, separate layer. |
| ABI | Plain C, 64-bit only. Handles are 64-bit ids, never pointers. POD structs with `size`/`version`. One exported symbol per library (`ages_plugin_get`) returning a descriptor plus a function table. |
| Hot-swap | A permanent **loader shim** opens a shadow copy of each system library. The swap is two-phase: the new image is loaded and initialised **while the old one keeps running**, then state moves across. Any failure leaves the old image untouched. |
| Threads | Libraries own no threads. They expose **job-safe range entry points** that the engine schedules (Unity: `IJobParallelFor` with Burst). |
| Bindings | A small **custom Python generator** turns our restricted C headers into C# (blittable structs, function tables, size checks). |
| Toolchain | CMake + Ninja. GCC on Linux, **MinGW-w64 GCC cross** for Windows: the same compiler family on both, static runtime, no CI. |
| Second host | `ages_host_cli`, a C console program that loads every system through the same loader. It proves the libraries run without any engine, and it's the hot-swap test bed. |
| VG | Stays a Unity package and AGES's own original code: it never takes ported code. Its CPU builder moves behind the ABI **later** (§7). |
| First system | Native core + loader (our own), proven on **smart objects + hierarchical state machines** ported from UE 5.9+. |

## 1. Repo and package layout

```
native/                          CMake root (one project, all libraries)
  CMakeLists.txt  CMakePresets.json
  cmake/toolchains/mingw-w64-x86_64.cmake
  include/ages/                    core ABI: ages_abi.h ages_plugin.h ages_loader.h
  core/                          ages_core: static lib linked into every system
    include/ages/core/             (C++ internal API: never crosses the ABI)
    src/                         containers on host memory, handle pool, blob writer/reader,
                                 CRC-32, tag table, PRNG, deterministic maths
  loader/                        ages_loader: the permanent shared library (shim)
  systems/<sys>/                 one shared library per system
    include/ages/ages_<sys>.h        public system API (C, follows the layout rule)
    src/  tests/  CMakeLists.txt
  hosts/cli/                     ages_host_cli: engine-free console host + swap test bed
  tests/                         loader tests and a toy "counter" plugin (v1/v2)
  systems/<sys>/epic/            code ported from UE 5.9+ for that system (EULA only, §1a)
  epic/                          ported code shared by several systems, e.g. tag queries (EULA only)
  third_party/<lib>/             vendored permissive code with its LICENSE file
  out/<platform>/                build output (git-ignored); the editor watches it
scripts/                         build.sh  test_native.sh  check_unloadable.sh  gen_bindings.py
Packages/
  com.twest.ages/            Unity binding core: loader P/Invoke, host services,
                                 hot-swap manager, generated core bindings, editor windows
  com.twest.ages.<sys>/      one per system: generated bindings, components,
                                 ScriptableObjects, editor tools, Plugins/<os>/ binaries
  com.twest.virtualgeometry/     unchanged (§7); AGES's own code, never takes ported code
LICENSE-UnrealEngine-EULA.md     the EULA that covers every epic/ folder
NOTICE.md                        which folders are under which licence; fork notice
```

- **Dependencies go one way:** system → `ages_core` (static) → `ages_abi.h`. Systems never link each other. If one system needs another, the **host** connects them through commands and events, or later through the loader's registry (`ages_loader_find`).
- **Embedded packages** in `Packages/` are picked up by Unity without editing `manifest.json`. Each `package.json` depends on `com.unity.burst`, `com.unity.collections` and `com.unity.mathematics`.
- **Engine-neutral rule (a hard rule):** nothing under `native/` may include, mirror or assume a Unity type or behaviour. That covers Y-up, left-handed axes, metres, row-major matrices, the managed heap, the job system and `NativeArray`. `scripts/check_unloadable.sh` also greps `native/` for `Unity`/`UnityEngine` and fails if it finds them.

## 1a. Code provenance and the Unreal Engine EULA

Systems may be **ported or adapted from Unreal Engine source**. Each user pays Epic's royalties on their own products if they meet the thresholds. VG is AGES's own original code and takes no ported code. The rules below restate our reading of the UE 5.9 EULA; the section numbers are the EULA's. **The verbatim text in `LICENSE-UnrealEngine-EULA.md` is the authority.**

**Where code comes from.**
- **5.9 or newer only:** ported code comes from the Unreal Engine 5.9 source (tag `5.9.0-release`), read from a local copy kept outside this repository.
  - Check `Engine/Build/Build.version` first (MajorVersion 5, MinorVersion ≥ 9). Code from earlier versions is under the old EULA and is **never used**.
- **What a port means here.** Port the runtime algorithms, rules and data layouts. Don't port the UObject / reflection / replication / editor layer. Containers, memory and logging become `ages::` core on the host services. The result still obeys every ABI and engine-neutral rule in §2–§4.

**Licence rules** (restating the EULA, not adding to it):

| # | Rule | How we do it |
|---|---|---|
| 1 | **Keep derived code separate** (§3, §6) | Derived files live only in `native/systems/<sys>/epic/` or `native/epic/`. On the C# side, in the rare case C# is ported, in `Packages/<pkg>/Runtime/EpicDerived/`. Our own files never sit there, and those folders hold nothing else. Each derived file starts with the header below. Our own code stays separate (MIT). **No MIT or other licence is ever applied to a derived file.** |
| 2 | **Keep Epic's notices** (§9) | The original `Copyright Epic Games, Inc. All Rights Reserved.` line and any other notices are kept verbatim at the top of every ported file. |
| 3 | **Ship the EULA, add no restrictions** (§3) | `LICENSE-UnrealEngine-EULA.md` sits at the repo root and inside every package that contains or loads derived code. Anyone who receives the source is told that the derived code is licensed only under the EULA. We add no extra terms. |
| 4 | **No copyleft** (§6) | No GPL/LGPL (or any licence that would force terms onto Epic code) anywhere in a binary or package that contains derived code. |
| 5 | **Engine Product** (§7) | A distributed package that lets others build their own products (our Unity packages) is probably an "Engine Product". It then needs: a prominent **"independently maintained fork of Unreal Engine"** notice in its UI, readme, release notes, downloads and docs; Epic's **Release Form submitted before distribution**; and a notice that **requires users to accept the EULA, royalties included**, for products they export. |
| 6 | **Non-C++ bindings** (§4) | A binding of Licensed Technology for another language, which includes our C# P/Invoke layer over derived libraries, must be distributed **in source, free of charge, under a licence that lets licensees redistribute it free on all platforms**. So **the C# bindings can never be sold or closed-source.** The generated and hand-written C# binding code is published as source under MIT, and any C# that is itself Modified Code stays EULA-only in `EpicDerived/`. |
| 7 | **Credits** (§9a) | Any product with credits must include Epic's credit lines. Our packages tell users this, and our own games include them. |
| 8 | **Royalties** (§18) | Each user's game becomes a **Product under the EULA** and owes Epic **5% of gross revenue after the first $1M lifetime gross** of that product. The same applies to AGES's own games. Users are told this plainly. |
| 9 | **Epic gets a licence to our public changes** (§5) | Changes to Licensed Technology that we distribute publicly are licensed to Epic under the EULA. This applies to everything in `epic/`. |

**Derived-file header** (above Epic's own notice, which is kept unchanged):
```
// AGES: derived from Unreal Engine <5.9.x> source, release branch commit <sha>
// Original: Engine/Plugins/Runtime/StateTree/Source/StateTreeModule/Private/<File>.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
```

**How the Unity packages show it** (for every package that contains or loads derived code:
- **`package.json`:** the `description` starts with "Independently maintained fork of Unreal Engine systems. Use requires accepting the Unreal Engine EULA, including royalties." `license` names both licences, and `licensesUrl` points to the shipped EULA.
- **`README.md`** of each package and the repo: the fork notice, the royalty terms (rule 8), the credits rule (rule 7), and which folders are EULA-only versus MIT (also in `NOTICE.md`).
- **Editor About window** (`Window/AGES/About`): the fork notice, the EULA text, and "I accept the Unreal Engine EULA for products I build with these packages". The window opens on first import and stores acceptance per project. The packages work in the editor without acceptance; the build pipeline (`IPreprocessBuildWithReport`) refuses player builds until it is accepted. That is how "requires users to accept the EULA" is enforced.
- **Release notes and download pages** carry the same fork notice.

**What stays our own code:** the ABI headers, loader, `ages_core`, `ages_host_cli`, the binding generator and the C# binding framework, the build scripts and VG. None of them may include derived code. A system library that links a derived folder is, as a binary, subject to the EULA as a whole.

## 2. The C ABI

**Shape.**
- Each system library exports exactly one symbol, `ages_plugin_get(abi_major)`. It returns a `ages_plugin_desc` (`ages_plugin.h`): the name, `build_id`, ABI and API versions, the state schema range, capability bits, and the functions `init`, `shutdown`, `state_save`, `state_load` and `query`, plus a pointer to the system's **function table**.
- The table is a struct of function pointers starting with `uint32_t size, version`. Every function takes the `ages_plugin_ctx*` first, returns `ages_result`, and writes results through out-pointers.

**Rules** (the full layout rule is at the top of `ages_abi.h`).
- **Layout:** fixed-width scalars, pointers and fixed arrays only. No `bool`, `enum`, bitfields, `long` or `size_t`. 8-byte fields go on 8-byte offsets. There is never implicit padding (`_pad` fields instead). Every struct has a `AGES_ASSERT_SIZE`, and the generator emits the matching C# size checks. This mirrors VG's layout rule, adapted to CPU structs: VG's 16-byte float3 rule is for GPU buffers only.
- **Handles:** `AGES_DEFINE_HANDLE(ages_sobj_object)` gives a typed `{ uint64_t id; }`, made of index+1 and a generation, with 0 as null. Ids are part of the saved state, so **a handle stays valid across a hot-swap**. That's the main reason handles aren't pointers. A stale or destroyed id returns `AGES_ERR_INVALID_HANDLE`, never a crash.
- **No C++ across the boundary:** no classes, STL, exceptions or RTTI. Libraries are built with `-fno-exceptions -fno-rtti`. A third-party library that throws is wrapped in a catch-all at its call site inside the library.
- **Errors:** negative `ages_result` codes (`ages_abi.h`). `-100 .. -199` are system-specific codes, defined in each system header. Details go to the host log. There is no thread-local "last error", because thread-locals can stop a library from unloading.
- **Strings:** UTF-8, NUL-terminated, for setup calls only. Hot paths use 32-bit name ids (`ages_name_id`, FNV-1a), which every binding must reproduce bit for bit.
- **Ownership:**
  - The caller owns every pointer it passes in. Views (`ages_view`/`ages_cview`) are valid only during the call unless the function's comment says the library keeps them.
  - The library owns what it allocates, through `host->mem_alloc`. It never calls `malloc` or `new` directly.
  - Blobs from the host (assets, state, replays) are untrusted. They are bounds-checked and fuzzed.

**Conventions are declared, not assumed** (`ages_space` in `ages_host_api.space`).
- The host states `up`, `forward`, `right`, handedness and `meters_per_unit` once. Libraries do all maths in the host's own space and read `ages_space` only where a direction or handedness matters: gravity and ground, facing, the sign of yaw, the "right" of a retarget chain.
- So a Unity binding converts nothing. A Godot (right-handed, Y-up) or Z-up host just declares different vectors.
- Quaternions are xyzw, angles radians, time in seconds. The ABI has no matrices. If one is ever needed (a camera for VSM), it is `float[16]`, column-major with column vectors, and documented in that header.

**Host services** (`ages_host_api`): allocator (aligned, tagged), logging, file read/write, `parallel_for`, worker count, a monotonic clock, optional profiler zones, and `flags` (host API version 2). All of them must be thread-safe.

**`parallel_for`** is the one way a library uses more than the calling thread; the threads are the host's.
- Offline and editor work (cooks, bakes, calls whose caller opted into parallel execution) may always use it.
- Per frame, MAIN and OBJECT calls fan out only in a library with `AGES_CAP_HOST_PARALLEL`, and only while the host sets `AGES_HOST_FLAG_FRAME_PARALLEL` (a fan-out cheap enough for every frame). RANGE and READ calls never use it.
- The host may run it serially on the calling thread, and must when called from inside a job or from inside another `parallel_for` body. Results never depend on whether or how the work was split.
- The loader's default is serial. `ages_loader_set_parallel` replaces it after init (the Unity binding does so after every script reload, `HostParallel.cs`); `ages_host_cli` runs a thread pool (`--workers N`).

**Versioning and capability queries.**

| Level | Where | Compatible change | Incompatible change |
|---|---|---|---|
| ABI | `AGES_ABI_MAJOR/MINOR` (1.1) | append to descriptor or host API (minor; readers check `size`) | anything else (major): the loader refuses the library |
| System API | `desc.api_major/minor` and table `size` | append functions (minor); the binding checks `size` | major: the binding has to be regenerated and the engine scripts recompiled (no hot-swap) |
| Struct | leading `size, version` | append fields; readers trust only `size` bytes | new struct name |
| State | `desc.state_schema[_min]` plus per-chunk versions | migrate in `state_load` | raise `state_schema_min` (a swap across the gap is refused) |
| Assets | each system's asset header version | library migrates on load | re-cook in the editor |

- `capabilities` holds coarse bits (`AGES_CAP_STATE_SAVE`, `BATCH_JOBS`, `DETERMINISTIC`, `DEBUG_SNAPSHOT`, `HOST_PARALLEL`).
- `query(ctx, "key", &value)` answers named limits and features without changing the ABI.

## 3. Hot-swap

**Why a shim.** Unity never unloads a native plugin it has bound with `DllImport`, and on Windows it keeps the file locked. So the engine binds only `ages_loader`, which is tiny, stable and never reloaded. The loader then opens each system library with `dlopen`/`LoadLibrary` from a **uniquely named shadow copy**: `<staging>/<name>-<seq>-<hash8>.so`. On Linux this sidesteps the dlopen path cache, and on Windows the file lock.

**The loader also:**
- owns the default host services and wraps every plugin's allocator, so it can count live bytes per image;
- keeps a log ring that the host drains on its main thread;
- keeps a registry by system name, so a host that reloads its scripting domain (a Unity script recompile, a Godot editor reload) can **re-attach** with `ages_loader_find` without re-initialising the library.

**Swap sequence** (`ages_loader.h`, two-phase):

| # | Step | Who | On failure |
|---|---|---|---|
| 1 | Trigger: the editor sees a changed file under `native/out/<platform>/`, or the host calls the API | binding | nothing to undo |
| 2 | **Pause at a frame boundary**: run at the start of the frame, before scripts, after completing every `JobHandle` that touches the system. No call into the plugin may be in flight, except AUDIO calls into the old image, which may continue until the binding's audio fence closes between steps 4 and 5; a system with long-running calls outside tracked jobs (e.g. EXEC_PARALLEL operations in tasks: `SystemHandle.BeginWork`/`EndWork`) defers the swap instead of stalling | binding | wait for the next frame |
| 3 | `swap_begin`: copy, open, `ages_plugin_get`, **preflight** (ABI major, name, same API major, `new.state_schema_min ≤ old.state_schema`, `AGES_CAP_STATE_SAVE`), then `new.init()` | loader | new image discarded; old one runs on |
| 4 | **Re-register host-owned assets** into the new context, using the same host-chosen asset ids | binding | `swap_abort` |
| 5 | `swap_commit`: `old.state_save()` into a loader-owned buffer, then `new.state_load()` (migrating chunk by chunk) | loader | new context shut down and unloaded; **old context never touched**, keeps running |
| 6 | Commit: `generation++`, `old.shutdown()`, leak check (`old_leaked_bytes`), unload, then confirm the image is gone (`dlopen(RTLD_NOLOAD)` / `GetModuleHandle`) | loader | leaks or a failed unload are reported as warnings, not rolled back |
| 7 | Refresh cached tables (generation changed), mark every GPU mirror dirty, fire `OnSwapped`, and log the `ages_swap_report` | binding | n/a |
| 8 | Resume the frame | binding | n/a |

**Kept tables after a swap.** Step 6 gives the system a new context and unloads the old image, so a copy of the function table or context taken before the swap points into freed code and memory. The binding's rule:
- Take `Api` and `Context` from the `SystemHandle` at each call, as most components do.
- A field that keeps a copy across frames stores `SystemHandle.Epoch` beside it (the sky, vt, wind and volume backends carry `epoch` and `IsCurrent`) and checks it before every call, including teardown in `OnDisable`, which Unity runs when Play mode restores the scene without a domain reload. Epochs change on every open, swap and close and never repeat in a process; `SystemHandle.Rebound` fires when they change.
- Such a field is marked `[RefreshedOnSwap("how")]`. `Ages.Tests.HotSwapSafetyTests` fails on any unmarked field that keeps a table, and swaps every library before entering and leaving Play mode with domain reload off and on.

The old image stays fully alive until the new one has loaded its state, so **rollback is just "drop the new one"**. The cost is double memory for a moment, which is fine in the editor. A swap that changes the system **API major** is refused; it needs a regenerated binding and a script recompile, and the library is then reopened from scratch.

**State format** (`ages_plugin.h`): a header (magic, format, schema, system name, CRC-32), then versioned **chunks** (fourcc tag, version, flags, size, payload padded to 8).
- A reader skips unknown chunks unless they carry `AGES_CHUNK_REQUIRED`.
- Ids and handles are stored as they are, so host-cached handles survive.
- No pointers and no host data: assets are re-registered by the host (step 4), never serialised by the library.
- The same container serves save games, replays and debugging: `AGES_LOADER_DUMP_STATE` writes each swap's blob to disk, and those blobs double as a fuzz corpus.

**GPU resources are always engine-owned.**
- A library produces CPU data (page tables, instance lists, vertex deltas) into host views, or describes the buffers it needs. The binding creates, uploads and binds them.
- After a swap the binding treats every GPU mirror as dirty and re-uploads, so a library never holds a GPU handle and a swap never has to hand one over.

**Unload hygiene.** A library that can't unload isn't hot-swappable, so the build enforces these rules:
- no static constructors or destructors, no `atexit`, no `thread_local` with destructors, no threads;
- built with `-fno-gnu-unique -fvisibility=hidden`;
- **no libstdc++ link dependency in v1**: only header-only C++ plus `ages_core` containers. Check with `readelf -d`: the only `NEEDED` entries are libc and libm;
- `scripts/check_unloadable.sh` fails on GNU-unique symbols, `__cxa_atexit`, `__cxa_thread_atexit` or extra `NEEDED` entries;
- the loader test proves an image is really gone after every swap.

**Editor trigger (Unity).**
- An `EditorApplication.update` poll every 0.5 s on the `native/out/<platform>/` mtime and size, with a debounce of two equal polls. This is more reliable than `FileSystemWatcher` under Mono.
- There's also a menu item, `Tools/AGES/Swap Now`, and an API, `HotSwap.Request(name)`.
- Swaps work in Edit Mode and Play Mode. A Swap History window lists the reports, and offers "revert to previous image", which keeps the last good copy.

**Players (Mono or IL2CPP, Burst AOT).**
- Hot-swap is **compiled out**: `#if AGES_HOTSWAP`, defined only in the editor.
- The same loader still opens the system library, from the player's plugin folder with no shadow copy. This is plain dynamic loading, and it works for Mono and IL2CPP on desktop.
- Binaries ship in `Packages/<pkg>/Plugins/<os>/x86_64/` with the editor excluded and standalone included. In the editor, the loader copies from that same file, or from `native/out/` when the dev override is on.
- Platforms that can't load dynamically (consoles, iOS, WebGL) build with `AGES_STATIC_PLUGINS`: each system's entry becomes `ages_plugin_get_<sys>`, and the loader resolves names from a compiled-in table. That isn't needed for Linux or Windows; it's designed in so it stays possible.

## 4. Threading and data

- **Libraries own no threads.** Each system API marks every function:
  - **MAIN**: create/destroy, config, commit. Never concurrent with any other call into that system.
  - **RANGE**: job-safe over a disjoint index range. Read-only on shared data; writes only to its own range and to the caller's output view.
  - **READ**: concurrent with other READ and RANGE calls.
  - **OBJECT** (optional, for systems whose work is per object, e.g. `geom`): reads the objects it names as inputs and writes the objects it names as outputs. Concurrent with READ, RANGE and other OBJECT calls when no object written by one call is read or written by another; never concurrent with MAIN. The binding enforces the object rule (per-object job dependencies).
  - **AUDIO** (real-time systems, e.g. `audiograph`): a RANGE entry that runs on the engine's audio thread,
    concurrently with the control thread. No allocation, lock, system call or host callback. The system header
    lists which MAIN calls stay safe while AUDIO calls are in flight; the others are **MAIN-FENCED**: the binding
    first stops the audio thread from calling in (an audio fence, §3).
- **RANGE entry points take no struct larger than 8 bytes by value; pass larger structs by const pointer.** Burst rejects such arguments to external functions (BC1064).
- **Frame pattern:**
  1. `begin`/inputs (MAIN, batched arrays in).
  2. N × RANGE calls scheduled by the engine.
  3. `commit`/outputs (MAIN).

  RANGE calls never call back into the engine. They write **commands or events** into a caller-provided buffer sized by a documented per-item bound. The engine executes those after the job, so no managed callback ever runs on a worker thread.
- **Unity:**
  - A `[BurstCompile] IJobParallelFor` calls the RANGE entry through a function pointer held in a `SharedStatic` table, refreshed when the swap generation changes.
  - Per-worker scratch is indexed by `[NativeSetThreadIndex]` / `JobsUtility.ThreadIndexCount`.
  - Whether Burst compiles a call through `delegate* unmanaged[Cdecl]`, or needs `FunctionPointer<T>(IntPtr)`, is settled by the Burst job spike in the Unity binding. The fallback is a non-Burst job calling the same entry.
- **Zero-copy:** the binding passes `NativeArray.GetUnsafeReadOnlyPtr()`/`GetUnsafePtr()` as `ages_cview`/`ages_view`. Flat arrays: positions as `ages_vec3[]`, transforms as `ages_transform[]` (48 B: quat, pos, scale), and SoA float streams for skeletons. No per-object calls on hot paths; every hot entry point takes N items.
- **Determinism** (needed for ability prediction, replays and rollback; useful everywhere):
  - `-ffp-contract=off`, no fast-math, SSE2 baseline (no `-march=native`).
  - `ages_core` provides its own `sin`/`cos`/`atan2`/`sqrt` wrappers.
  - xoshiro128** PRNG with explicit seeds.
  - Iteration over handles is in id order, never hash order.
  - Since one compiler family (GCC) builds both OSes, cross-OS bit-identity is realistic. Libraries that guarantee it set `AGES_CAP_DETERMINISTIC`, and a test compares Linux and Windows state blobs (on Windows, or under Wine if it is installed).
  - Burst C# is **not** relied on for determinism: maths that must match across machines lives in the library.

## 5. Unity binding pattern (the first binding, kept thin)

- **Generated P/Invoke.** `scripts/gen_bindings.py` is about 400 lines, Python stdlib only.
  - It parses our restricted header grammar (one declaration per line group; typedef'd structs; `#define` constants; function-table structs) and writes `Runtime/Generated/*.g.cs`:
    - `[StructLayout(Sequential)]` blittable structs;
    - constants;
    - an `unsafe struct` per function table with `delegate* unmanaged[Cdecl]<…>` fields;
    - `SizeOf` checks;
    - a header hash stamp.
  - Derived headers (`native/systems/<sys>/epic/include/**.h`, §1a) are bound the same way, but their output goes to `Runtime/EpicDerived/Generated/` in that system's package and starts with the header's derived-file notice and Epic's copyright line instead of the MIT line, so the binding stays EULA-only. The generator refuses a derived header without that notice.
  - It also writes `native/out/gen/layout_dump.c`, which prints every `sizeof`/`offsetof`. An editor test compares that dump with `UnsafeUtility.SizeOf` and `Marshal.OffsetOf`.
  - Why not ClangSharp or c2cs: they need libclang, generate a lot of code, and we control the header style anyway.
- **Core package (`com.twest.ages`).**
  - The loader `DllImport` (the only `DllImport` in this package). The one other permitted `DllImport` is a system package's
    permanent Unity native audio plugin (`AudioPluginAgesGraph` in `com.twest.ages.audiograph`): Unity must load audio plugins
    itself, so it is never hot-swapped; it holds no system code and calls the system only through the table the binding hands it.
  - The host-services setup. v1 uses the loader defaults; a Burst-compiled `UnsafeUtility.Malloc` allocator is optional later.
  - Log drain to `Debug.Log` once per frame.
  - A `SystemHandle<TApi>` per system: binding generation, the `SharedStatic` table, and the job-dependency `JobHandle` used at swap time.
  - The `HotSwapManager` (§3), a PlayerLoop hook at the start of the frame, and domain-reload re-attach (`ages_loader_find`; no static managed state is assumed to survive). Ready for CoreCLR in Unity 7: no Mono-only APIs.
- **Per-system package.**
  - Authoring: `ScriptableObject` assets cooked into the library's asset blob at import or save time and stored as bytes. At runtime they are pinned into a `NativeArray` and registered with a host-chosen id.
  - `MonoBehaviour` components: a world or registry, plus per-entity components that batch their data into the system's arrays.
  - Editor: UI Toolkit inspectors, gizmos, a live debugger window fed by the debug snapshot entry, and Graph Toolkit (6.6+) graph editors where a system has graphs.
- **URP hooks** only where a system renders: VSM, debug draw. A `ScriptableRendererFeature` with RenderGraph, as VG does.
- **Portable shaders** (GPU-heavy systems: VG, VSM):
  - Kernels live in **engine-neutral HLSL include files**: no Unity macros, own struct layouts, explicit bindings passed as macros.
  - Each engine gets a small **pass adapter**: the Unity side is `#pragma` lines, a RenderGraph pass, and buffer setup.
  - Godot or other Vulkan engines compile the same HLSL to SPIR-V with DXC.
  - The native library holds only the CPU part: page allocation, invalidation and streaming plans.

## 6. Build and toolchain

- **CMake ≥ 3.28 + Ninja**, with presets `linux-debug`, `linux-release`, `win-debug` and `win-release`. Windows uses `cmake/toolchains/mingw-w64-x86_64.cmake`.
  - **MinGW-w64 GCC** (Fedora `mingw64-gcc-c++`) builds from Linux, so no Windows machine is needed to produce binaries. It's the same compiler family as Linux, which helps determinism.
  - Linked `-static` (libgcc, winpthreads), so the DLL imports only system DLLs.
  - Trade-off: no PDBs, so a crash inside our DLL can't be debugged in Visual Studio on Windows. Debug on Linux. If Windows debugging is ever needed, add a clang-cl + MSVC-SDK preset next to it.
- **Flags:**
  - C11 / C++17, `-Wall -Wextra -Werror`, `-fvisibility=hidden -fno-gnu-unique -fno-exceptions -fno-rtti -ffp-contract=off`.
  - Debug presets add ASan and UBSan (for tests run by `ages_host_cli` only; never loaded into Unity).
- **Scripts** (local, no CI):
  - `scripts/build.sh [linux|windows|all] [debug|release] [--install]`: `--install` copies the release binaries into each package's `Plugins/<os>/x86_64/`.
  - `scripts/test_native.sh`: ctest, `ages_host_cli` swap tests, fuzz smoke.
  - `scripts/check_unloadable.sh`.
  - `scripts/gen_bindings.py`.
- **Where builds run:** inside the distrobox container **`ages-build`** (Fedora 43: cmake 3.31, ninja 1.13, GCC and clang 21 for Linux, `x86_64-w64-mingw32-g++` 15.2 for Windows, python3). Run every build or test as `distrobox enter ages-build -- <command>`. The home folder is shared, so repo paths are the same inside and out. `scripts/build.sh` re-runs itself through distrobox when cmake isn't on the host's PATH.
- **Windows DLLs are built but not run** (no Wine). They need a manual check on a Windows machine (§10).
- **glibc:** binaries built in the Fedora 43 container need that glibc or newer. That's fine for the dev machine; public Linux releases need an older-glibc build container (§10).

## 7. How VG fits

**VG stays a Unity package.** Its value is HLSL and URP passes, and its kernels already follow the "neutral HLSL + engine adapter" split above (`Runtime/ShaderLibrary` vs `Runtime/Feature`).

**Decision: later, not now.**
- The meshoptimizer plugin is editor-only offline tooling with no live state. Hot-swap buys nothing there.
- **Step 1 (after the VG merge, small):** move the `vgmeshopt` build into `native/` as a plain CMake target. This unifies the build, not the ABI.
- **Step 2 (done for the library, 2026-12):** the page pool is `native/epic/pagepool` (`ages_pagepool`), a static shared library linked into the systems that use it, with a domain per user (virtual textures, VG streaming, VSM), per-domain minimum and cap, and a frame planner. `vt` uses it today. VG streaming and VSM bind to it when they start.
- **Original step 2 (when VG streaming or VSM starts):** the CPU page planner (residency, requests, LRU, invalidation) becomes a real `ages_` system, `pagepool`, shared by VG streaming, VSM and world streaming. That's the first VG code that benefits from the ABI, and the first that a second engine would need.

## 8. System list and design rationale

> **Status:** see [`docs/STATUS.md`](STATUS.md) for what is built, tested and still missing.

The systems below are the first set; later systems are in the root `README.md` and `docs/STATUS.md`. Effort for one strong developer: S < 2 weeks, M 2–8 weeks, L 2–6 months, XL > 6 months. Value 1–5 to a Unity developer. Porting from UE 5.9+ (§1a) usually lowers the algorithm risk and is more faithful, but **editor tooling is still about half the work of every non-rendering row**, and none of it can be ported (UE's editors are UObject/Slate code).

| # | System | Value | Effort | Risk | Depends on | Port or own |
|---|---|---|---|---|---|---|
| 1 | **Smart objects + hierarchical state machines** (+ native core, loader, CLI host, Unity core binding) | 4 | M | Low | none | **Port** runtime logic; infrastructure is our own |
| 2 | **Any-skeleton retargeting + full-body IK**, with procedural nodes | 5 | L | Low–Med | 1 | **Port** retarget and IK solvers; own thin anim core |
| 3 | **Motion matching, inertialization, motion warping** | 5 | L | Med | 2 | **Port** |
| 4 | **Ability system** (prediction keys as milestone 2) | 5 | M → L | Med | 1 (tags, events, HSM) | **Port** rules; own netcode adapter |
| 5 | **Procedural generation graph** | 5 | L | Med | 1 | **Port** data model and nodes; own executor |
| 6 | **World streaming** (cells, streaming sources, layer sets, HLOD) | 4 | L | Med | 1; `pagepool` (§7) | **Own** design (UE's is actor/level-bound) |
| 7 | **Virtual shadow maps** | 4 | L | High | VG complete; `pagepool` | **Port** shaders and page logic, in a package separate from VG |
| 8 | **Replay / flight recorder** for Unity Netcode | 4 | M–L | Med | 1; **feasibility spike first** (S) | **Own** (UE's replay rides on UE replication) |
| 9 | **ML deformer** | 2 | L | High | **patent review first**; 2 | **Port** runtime after review |

**Resolving the two ⚠️ rows.**
- **State trees: In, bundled with #1** as `hsm`, a hierarchical state machine with behaviour-tree-style child selection.
  - Unity Behavior is a behaviour tree. It lacks data-oriented hierarchical state instances evaluated in batch, which smart objects ("go use this slot") and abilities both need.
  - Runtime and a live debugger come first; a Graph Toolkit editor is milestone 2.
  - The runtime is ported from UE's state tree module. Our name stays `hsm` because "StateTree" is Epic's product term.
- **Procedural rigging graph: Out as its own system.**
  - The authoring editor is XL and can't be ported. Blender and Maya cover rig authoring, and Unity Animation Rigging covers basic constraints.
  - The runtime value (look-at, foot placement, springs, procedural stepping, aim chains) ships as **procedural nodes inside #2**, ported where UE has matching rig units.
  - Revisit once #2 and #3 have a pose-graph VM.

**Per system: what to read or port, own blocks (licence), library vs engine, first milestone.** UE paths are relative to the 5.9+ source root. Read the runtime modules only; skip `*Editor*`, `*Tests*` and Mass/UObject integration modules. Every ported file follows §1a, and each track lists its ported files (UE path, version, commit) in `docs/SOURCES.md`.

1. **Smart objects + HSM.**
   - *Port from:* `Engine/Plugins/Runtime/SmartObjects` (runtime module: slots, claims, queries, the subsystem's rules) and `Engine/Plugins/Runtime/StateTree` (runtime module: execution context, selection, transitions, conditions, the compiled tree layout). Tag-query semantics, if needed, from `Engine/Source/Runtime/GameplayTags`.
   - *Own:* xoshiro128** (public domain), the `ages::` core, the ABI, the state blobs. UObject property binding becomes our flat parameter block; tasks become host commands.
   - *Library:* registry, spatial hash, tag queries, claim/use/release, HSM evaluation, state blobs. *Engine:* components, `SmartObjectTemplate` assets, slot gizmos, C# task execution, debugger window.
2. **Retargeting + full-body IK.**
   - *Port from:* `Engine/Plugins/Animation/IKRig` (the retargeter's chain ops and pelvis handling, the full-body solver and its PBIK source folder). Procedural rig nodes come from the matching `Engine/Plugins/Animation/ControlRig` rig units, as plain functions only.
   - *Own:* a thin anim core on ozz-animation (MIT): skeleton, SoA pose, local-to-model. UE's own anim runtime is too UObject-bound to port whole.
   - *Library:* chain mapping and auto-detect, retarget-pose alignment, chain transfer, IK solvers, procedural nodes. *Engine:* chain-mapping window, retarget-pose editor, preview, bake to `AnimationClip`, runtime `IAnimationJob`, ground probes through `RaycastCommand`.
   - *First milestone:* the anim-job spike, then an offline bake between two different generic skeletons with a foot-contact fix.
3. **Locomotion.**
   - *Port from:* `Engine/Plugins/Animation/PoseSearch` (feature channels, database build, search structures), inertialization from `Engine/Source/Runtime/AnimGraphRuntime`, `Engine/Plugins/Animation/MotionWarping`, and stride/orientation warping from `Engine/Plugins/Animation/AnimationWarping`.
   - *Own:* ACL (MIT) for clip compression; the database builder UI. The orangeduck projects' CC BY-NC-ND **data is never used**.
   - *First milestone:* **inertialized transitions as an `IAnimationJob` for existing Animator users**, then motion matching.
   - Commercially usable mocap is a dependency you must source yourself.
4. **Ability system.**
   - *Port from:* `Engine/Plugins/Runtime/GameplayAbilities` (attribute aggregation, effect duration, period and stacking, activation rules, cost and cooldown, prediction keys), plus `Engine/Source/Runtime/GameplayTags`. The replication and UObject layers are **not** ported; prediction keys get our own Unity Netcode adapter.
   - *Library:* SoA attributes, effects, tags, activation, cue events out, prediction-key journal. *Engine:* `ScriptableObject` authoring, cue handlers, debugging, Netcode adapter.
   - *First milestone:* attributes plus instant, duration and periodic effects with stacking and tag gating over 10k actors; a single-player demo with a hot-swap mid-fight.
5. **Procedural generation graph.**
   - *Port from:* `Engine/Plugins/PCG` (point and attribute data model, the samplers, density and attribute filters, self-pruning, spline sampling, deterministic seeding). The executor and graph cache are **our own**, because UE's are bound to UObject and the task graph.
   - *Own:* FastNoise2 (MIT); Graph Toolkit editor; batched `RaycastCommand` adapter; spawning into prefabs or the GPU Resident Drawer.
   - *First milestone:* a code-built graph (surface grid sample → noise density → self-prune → spawn) that is deterministic and regenerates one cell incrementally.
6. **World streaming.**
   - *Own design*, in the `pagepool` family: cell grid, streaming sources, priority with hysteresis, load budgets, layer sets, HLOD selection. UE's runtime grid and streaming policy may be **read** and small policy pieces ported; the rest is actor/level/editor code with nothing to port.
   - *Engine:* scene-to-cells splitter, async loading through `SceneManager`/Addressables, HLOD baking, editor cell view.
   - *First milestone:* stream cell scenes of a large test scene around the camera within a frame budget.
7. **Virtual shadow maps.**
   - *Port from:* `Engine/Shaders/Private/VirtualShadowMaps/` (page marking, page table, clipmaps, filtering) and the renderer's virtual-shadow-map CPU code under `Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/`.
   - Ported HLSL goes in its own package, `com.twest.ages.shadows`, under `Shaders/EpicDerived/` with §1a headers, plus a URP adapter. It uses VG **only through VG's public contracts**, so VG stays AGES's own code.
   - *First milestone:* a directional-light clipmap with VG casters only, output as a screen-space shadow texture.
8. **Replay / flight recorder.**
   - *Own design.* zstd (BSD-3). File format = the §3 container, with a seek index and client/server diff. Replay files are **untrusted** and get fuzzed.
   - *First milestone:* the **spike**. Can Netcode for GameObjects' public API capture and re-apply per-tick state?
9. **ML deformer.**
   - *Port from:* `Engine/Plugins/Animation/MLDeformer` (runtime model formats and inference), **after** legal clears DreamWorks US 10,565,792. The EULA licenses Epic's code, not third-party patents.
   - *Own:* ONNX Runtime (MIT) or a small MLP; PyTorch (BSD-3) offline.

## 9. A second engine: Godot sketch (ABI fit check)

A Godot 4 binding is a **GDExtension** (C ABI, so a natural fit):

| Need | Godot side | ABI change? |
|---|---|---|
| Load the loader | The GDExtension library links `ages_loader` (or embeds the loader sources) and calls `ages_loader_init`/`open`. Godot can reload extensions, but the loader stays resident | none |
| Conventions | `ages_space`: up (0,1,0), forward (0,0,-1), right (1,0,0), `AGES_HANDED_RIGHT`, metres | none: this is why `ages_space` exists |
| Memory and logs | `mem_alloc` → `memalloc`-style Godot allocator or the loader default; log → `print_line`/`push_warning` from the drained ring | none |
| Jobs | RANGE entries scheduled with `WorkerThreadPool.add_group_task`; MAIN calls on the main thread in `_process` | none |
| Zero-copy | `PackedVector3Array` / `PackedFloat32Array` pointers passed as `ages_cview` (Godot's `Vector3` is 3 floats, matching `ages_vec3`) | none |
| Transforms | `Transform3D` is basis + origin: the binding converts to quaternion+pos+scale once per batch | none (cost is binding-side) |
| Authoring | `Resource` subclasses cooked to the same asset blobs; nodes as components; editor plugins for inspectors and graphs | none |
| Hot-swap | Same two-phase loader API, triggered by an `EditorPlugin` file poll | none |
| GPU systems | The same neutral HLSL compiled to SPIR-V with DXC, driven through `RenderingDevice` compute lists | adapter work only |

Gaps found: none in the ABI. Possible later additions: optional double-precision positions (`ages_dvec3`), because Godot and others offer large-world doubles, and a `ages_loader_open_memory` for platforms that ship libraries inside packs. Both can be added in a minor version.

**`ages_host_cli`** is the standing proof:
- it loads every system through the loader with a right-handed Z-up `ages_space`, deliberately not Unity's conventions;
- it runs each system's scripted scenario;
- it hot-swaps under load, every N frames, between two builds;
- it compares the state blobs with an uninterrupted run.

## 10. Risks and open questions

**Licence points that are still open:**
1. **Distributing derived source.** The EULA's rules on distributing Licensed Technology in source form decide whether the `epic/` and `EpicDerived/` folders can be shared publicly. This repository ships them under the EULA with the fork notice (§1a).
2. **Engine Product route** (§7 of the EULA): Epic's Release Form is a separate step from publishing the source.
3. **Build gate versus notice only.** Refusing player builds until the EULA is accepted is how the packages "require acceptance"; the alternative is a notice plus a one-time acceptance dialog with no gate (`AgesLicenseGate.blockBuildsUntilAccepted`).
4. **Licence of AGES's own code.** MIT, which is also what the EULA requires of the C# bindings (§4: source, free, freely redistributable).

**Other open items:**
- **Windows:** MinGW means no PDB debugging on Windows, and the Windows libraries have had only the one check described in `docs/STATUS.md`.
- **Mocap source** for animation (commercial use allowed), and a **patent review** before the ML deformer (not built) and before the animation inertialization path ships (application US 2007/0013699).

**Risks:**
- **Port drift:** Epic changes these modules every release. Pin each port to a 5.9.x commit (recorded in the file headers). Re-porting from newer versions is a deliberate, per-system task.
- **Licence leakage:** a derived line in our own code (loader, core, bindings, VG) would put that code under the EULA. Keep the folder split strict; core, loader and binding files never include `epic/` headers.
- **Burst and function pointers:** if Burst can't call native function-table pointers, RANGE calls run in non-Burst jobs. The Burst job spike settled it.
- **Unload hygiene:** a dependency with GNU-unique symbols or TLS destructors silently stops unloading. `check_unloadable.sh` plus the RTLD_NOLOAD test catch it. Fallback: `AGES_LOADER_KEEP_OLD_IMAGES`.
- **Domain reloads:** a C# recompile and a native swap can land in the same frame. Re-attach must come before any swap; the hot-swap tests cover this.
- **Unity moves:** the new animation system, Unity 7/CoreCLR, Netcode repackaging. Re-check overlap before each system starts.
- **Hot-swap only covers same-API-major changes;** API-shape changes need a script recompile.
- **glibc floor** for public Linux binaries.
- **Editor tooling** is half of each system and can't be ported or shared across engines.
