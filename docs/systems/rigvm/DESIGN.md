# Rig graph VM: design (ages_rigvm)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), Port of system **rigvm**. It evaluates node graphs that drive a character rig: read the animated pose, run bytecode (maths, hierarchy access, aim, IK, springs, loops), write the pose back. It is modelled on the rig graph VM and rig units of UE 5.9.

This replaces ARCHITECTURE §8 "Procedural rigging graph: Out as its own system": the scope was widened later (SCOPE-ALL §1).

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**.

---

## 0. Decisions at a glance

1. **Port the execution semantics and the node behaviour, not the object system.** UE's VM sits on UObject, `FProperty` and property bags. AGES runs the same instruction set and loop, slice, branch and lazy-evaluation rules over a flat typed register file.
2. **Our own compiler.** UE's compiler is developer code (`RigVMDeveloper/RigVMCompiler`, about 600 kB, tied to its graph object model). We do not port it. `compile` (our code) turns a flat node-and-link description into a program blob.
3. **One native library, `ages_rigvm`.** The hierarchy, the node library, the compiler and the VM are in it. The host only authors graphs and moves poses.
4. **The node library describes itself through the ABI.** The editor builds its Graph Toolkit nodes from `node_type_info`, so a new native node needs no C# work.
5. **Frame pattern `frame_begin` → N × `evaluate` (RANGE) → `frame_end`.** No allocation, host callback or lock in RANGE. The library owns no threads.
6. **World queries are host data.** A trace node writes a request and reads last frame's answer; there is no callback into the engine.
7. **Names.** Id `rigvm`, UI name "Rig Graph". No "Control Rig" in any identifier or UI text.

## 1. Milestones

| M | Content |
|---|---|
| M1 | Hierarchy (bones, nulls, controls, curves); program blob and loader checks; interpreter; flow (sequence, branch, for loop, switch, select); bool/int/float/vector/quaternion/transform maths; get and set element transforms, controls, curves, variables; compiler; state save/load; Unity package with graph editor and post-animation component |
| M2 | Aim, two-bone IK, FABRIK, CCDIK, chain distribute/twist/slide; accumulate, spring, alpha interp, delta-from-previous, Verlet; lazy branches; graph functions (inlined); trace query nodes; debugger and Scene view control handles |
| M3 | Arrays of values and of elements, multi-parent spaces with weights, inverse-solve event, bake to `AnimationClip`, node search provider, more of the maths set |

**Out of scope, and why:**

| Left out | Why |
|---|---|
| Blueprint asset, UObject variables, user structs, enums and objects as pin types | UE object system. Pin types are a fixed list (§4) |
| `RigVMDeveloper` (AST, code generator, compiler), `RigVMEditor`, `ControlRigDeveloper`, `ControlRigEditor` | Editor code. Compiler is ours (§0.2), editor is Graph Toolkit |
| Nativization (graph → C++), traits, `InvokeCallable`, user workflows, upgrade/variant machinery | UE build and asset pipeline |
| Modular rigs (modules, connectors, sockets), dynamic hierarchy editing at run time, metadata, pose assets | Large, authoring-centred; revisit on request |
| Physics units, point simulation, world collision units | `phys` is a separate system; collision goes through trace queries (§5) |
| Debug drawing, print, string and console-variable nodes | The host draws and logs; strings never run on hot paths |
| Sequencer-style control keying and constraints | Row 37 `cine` |
| Importing UE rig assets | Needs UE's editor to export; not planned |
| Deprecated opcodes (`Execute_N_Operands`, `Array*`, `ChangeType`) | Deprecated in UE itself |

## 2. Port map

Paths relative to `Engine/Plugins/`. Sizes are file bytes from the repository tree. **PORT** = algorithm moved into `native/systems/rigvm/epic/` (renamed, engine types removed). **ADAPT** = ported but restructured. **OWN** = our code.

The full 5.9.0 source tree became available part way through; "Read" was updated for the files opened afterwards. "Read" says what was actually read. **Partly** means only the lines needed for this design. **No** means the row rests on file names and sizes: the port reads the file before porting and corrects this document.

| UE 5.9 source | Size | Decision | Read |
|---|---|---|---|
| `Runtime/RigVM/Source/RigVM/Private/RigVMCore/RigVM.cpp` (execute loop, slices, branches, lazy instruction sets) | 221 kB | **ADAPT** | Partly |
| `.../Public/RigVMCore/RigVMByteCode.h`, `Private/.../RigVMByteCode.cpp` (opcodes, operands, branch info, entries) | 139 kB | **ADAPT** | Partly (opcode list) |
| `.../RigVMMemoryCommon.h`, `RigVMMemoryStorageStruct.h` (memory classes, operands) | 22 kB | **OWN** layout, same memory classes | Partly |
| `.../RigVMExecuteContext.{h,cpp}` (time, delta time, loop slices, limits) | 42 kB | **ADAPT** | No |
| `.../RigVMStruct.{h,cpp}` (control-flow block names, ratio helper) | 15 kB | **PORT** (the parts loops use) | Partly (ratio) |
| `.../RigVMFunctions/Execution/{ForLoop,Sequence}`, `RigVMFunction_ControlFlow` | ~13 kB | **PORT** | Yes (for loop), partly (rest) |
| `.../RigVMFunctions/Math/Math{Bool,Float,Int,Vector,Quaternion,Transform}` + `RigVMMathLibrary` (17 + 49 + 25 + 49 + 29 + 18 functions) | ~210 kB | **PORT** | Partly (names) |
| `.../RigVMFunctions/Math/{Noise,Random,SpringMath}` (noise and random written; spring maths not) | ~18 kB | **PORT** | Yes (noise, random) |
| `.../RigVMFunctions/Simulation/{Accumulate,AlphaInterp,DeltaFromPrevious,Kalman,TimeOffset,Verlet,Timeline}`, `Animation/AnimEasing` | ~65 kB | **PORT** (accumulate, delta, Verlet, timeline, time loop and float alpha interp written; the rest not) | Yes for the written ones |
| `Animation/ControlRig/Source/ControlRig/.../Units/Highlevel/Hierarchy/RigUnit_{AimBone,TwoBoneIKSimple,FABRIK,CCDIK,SpringIK,DistributeRotation,TwistBones,SlideChain}` | ~120 kB | **ADAPT** (aim, two-bone, FABRIK and CCDIK written; spring, distribute, twist, slide not) | Yes (aim, two-bone, FABRIK, CCDIK) |
| `.../ControlRig/Public/Rigs/RigHierarchyDefines.h` (element types, control types) | 66 kB | **ADAPT** (the two lists) | Partly |
| `.../ControlRig/Public|Private/Rigs/RigHierarchy*` (hierarchy store, controller) | >500 kB | **OWN** (§4.1): same local/global semantics, our storage | No | A |
| `.../RigVM/Private/RigVMFunctions/RigVMDispatch_{If,Select,Switch,Array}` | ~91 kB | **OWN** (typed instructions instead of dispatch factories; the integer switch follows UE's dispatch, in `epic/`) | Partly (switch) |
| `.../RigVMRegistry.cpp`, `RigVMTemplate.cpp`, `RigVMHost.cpp`, `RigVMRuntimeAsset.cpp` | ~280 kB | **SKIP**: replaced by our node table, plugin and instances | No |
| `RigVMDeveloper/**`, `RigVMEditor/**` | — | **SKIP** (§0.2) | No |

`AlphaInterp` uses `FInputScaleBiasClamp` from the Engine module; the float node is ported, the vector one is not.

**Third-party code:** the folders listed showed no `.tps` file at the depth listed. This is checked for every folder ported from (SCOPE-ALL §2.2). No known patent issue is recorded for this row.

## 3. Folders

```
native/systems/rigvm/
  CMakeLists.txt                       A
  include/ages/ages_rigvm.h            ours  public ABI (ours, MIT)
  include/ages/ages_rigvm_blob.h       ours  program and hierarchy blob layouts (ours, MIT)
  internal/ages/rigvm/vm.hpp           ours  seam between src/ and epic/ (ours)
  src/                                 A     plugin, assets, hierarchy, instances, state, node table
  src/compile/                         B     graph description -> program (ours)
  epic/                                A     interpreter, flow, maths;  B: units (derived only)
  tests/                               C
native/hosts/cli/scenarios_rigvm.c     C
Packages/com.twest.ages.rigvm/         D
```

## 4. Data model

### 4.1 Hierarchy

Elements are **bones**, **nulls**, **controls** and **curves**, in one array. Transform elements are topologically ordered (`parent < index`). Names are 32-bit `ages_name_id`s; the cook rejects duplicates within a kind.

Each instance holds local and model transforms with dirty bits, resolved lazily. Writing a **local** transform moves the descendants. Writing a **model** transform recomputes the element's local and, by default, moves the descendants; with `propagate = 0` the children keep their model transform. (This is the behaviour UE's units expose; We check it against `RigHierarchy.cpp` once fetched.)

Controls have a value type (bool, float, int, vector2, position, scale, rotation, transform), an offset transform from the parent, an initial value and optional per-component limits. A control's transform is `offset × value`. Curves are named floats.

Bone order for the host is the order of the bone elements, so a pose is `ages_transform[bone_count]` as everywhere else in the animation libraries (`ages_anim_types.h`).

### 4.2 Types, memory, operands

Value types: `BOOL, INT, FLOAT, VEC2, VEC3, QUAT, TRANSFORM, NAME, ITEM` (element index), `EXEC` (wires only). UE computes in doubles; AGES uses floats like the rest of the animation libraries. Tests compare against UE formulas with a stated tolerance.

Three memory classes, as in UE: **literal** (in the program blob, read-only), **work** (per instance, persists between frames), **external** (graph variables, per instance, host-writable). UE's fourth, debug watches, becomes an optional per-instance trace buffer. Registers are 4-byte-aligned offsets; a 32-bit operand is `class:2 | offset:30`. Types are resolved at compile time, so the VM has no property system.

### 4.3 Program

A program is an immutable blob (`ages_rigvm_blob.h`): header, entry table, instructions, operand pool, branch table, literals, work and external layouts with initial values, variable table, node map for debugging. The loader checks every offset, size, index, operand and jump target at register time, because blobs are untrusted; the interpreter then needs only the checks that depend on run-time values (branch labels, loop slice indices and nesting, the instruction and depth limits).

**Instructions** (UE's live set, renamed): `CALL` (a node function with operands), `ZERO`, `FALSE`, `TRUE`, `COPY`, `INC`, `DEC`, `EQ`, `NE`, `JUMP`, `JUMP_IF` (condition compared to an expected value), `JUMP_TO_BRANCH` (by name, falling back to the "completed" branch), `BEGIN_SLICE` (count, index), `END_SLICE`, `RUN_LAZY` (run a range once per slice and frame), `INVOKE_ENTRY`, `EXIT`. UE's forward/backward jump variants collapse into absolute targets in our compiler.

**Limits** (UE has equivalents): at most `AGES_RIGVM_MAX_SLICE` (1024) loop iterations, a per-evaluation instruction budget and a fixed entry recursion depth. Hitting one aborts that instance's evaluation, leaves its output pose equal to its input, and reports `AGES_ERR_RIGVM_LIMIT` in the item result.

**Loop slices.** In UE, memory is sliced inside a loop so a stateful node keeps separate state per iteration. Our compiler reserves `max_count` copies of each stateful node's state (a loop node option, default 16), so nothing allocates at run time. Iterations beyond `max_count` share the last copy and set a warning flag.

### 4.4 Events

Entry points are **setup** (once after create or reset), **solve** (every frame) and **inverse** (M3: pose → control values). A graph may define named entries that `INVOKE_ENTRY` calls.

## 5. C ABI

`native/systems/rigvm/include/ages/ages_rigvm.h`, system name `rigvm`, API 1.0, state schema 1.

| Group | Entries | Thread |
|---|---|---|
| Node library | `node_type_count`, `node_type_info`, `node_type_pins` | READ |
| Cook | `hierarchy_cook`, `compile` (with diagnostics per node and pin) | MAIN |
| Assets | `asset_register`, `asset_unregister`, `asset_info`, `program_info`, `hierarchy_info` | MAIN / READ |
| Instances | `instance_create`, `instance_destroy`, `instance_reset` | MAIN |
| Values | `set_variables`, `get_variables`, `set_controls`, `get_controls` (batched) | MAIN |
| Frame | `frame_begin`, `evaluate`, `frame_end` | MAIN, RANGE, MAIN |
| Read-back | `get_transforms`, `debug_snapshot` | READ |

`frame_begin` takes one `ages_rigvm_item` per instance (input and output local poses and curves, root transform, delta time), validates every handle and rejects an instance listed twice, so `evaluate(begin, end)` writes disjoint data. Assets are host-owned blobs under host-chosen ids, as in the other animation libraries.

**Trace queries (M2).** A trace node owns a query slot. `evaluate` writes the requested ray; `frame_end` returns the requests; the host runs them (Unity: `RaycastCommand`) and passes the hits in the next `frame_begin`. One frame of latency, stated in the node's tooltip.

**Conventions.** No axis is assumed. Directions come from `ages_space`; aim and IK axes are bone-local vectors chosen by the user; Euler nodes name the host's right, up and forward axes (pitch, yaw, roll). Maths uses `ages::` deterministic functions; `AGES_CAP_DETERMINISTIC` is set only after the cross-OS state comparison passes.

**Hot-swap.** The state blob holds each instance's id, asset ids and content hashes, work and external memory, control values, curves, element transforms and counters. A program whose hash changed re-runs setup, keeping variables that match by name and type.

## 6. Unity binding and editor (`com.twest.ages.rigvm`)

**Runtime**
- `RigGraphAsset`: the importer's main object (program blob, hierarchy blob, node map, variable list).
- `RigGraph` component (next to an `Animator`): hierarchy mapping to scene transforms, variable and control overrides, update mode.
- `RigGraphSystem`: one batch per frame. M1 reads and writes bones with `TransformAccessArray` jobs after animation; `evaluate` runs in an `IJobParallelFor` through a Burst function pointer. M2 adds an `IAnimationJob` path that calls `evaluate` for one item inside the animation stream.
- Trace requests run through `RaycastCommand`.

**Editor** (follows `docs/EDITOR-UX.md`, built on `Ages.EditorKit`)

| Piece | Where |
|---|---|
| Rig Graph editor (Graph Toolkit, `.agesrig`, `ScriptedImporter`, native diagnostics mapped to nodes) | `Assets/Create/AGES/Rig Graph/Rig Graph` |
| Rig Hierarchy window: bones from an avatar or skeleton; add, parent and shape nulls, controls, curves | `Window/AGES/Rig Graph/Rig Hierarchy` |
| Rig Debugger: target instance, executed nodes, pin values, per-instance time, library status | `Window/AGES/Rig Graph/Rig Debugger` |
| Scene view `EditorTool` with control gizmos and handles | `RigGraph` selected |
| Inspectors for `RigGraphAsset` and `RigGraph` (`AgesInspector`), icons, menus | — |

Validation with fixes: bone missing on the target (remap or drop), stale program (recompile), unconnected exec entry, loop without `max_count`, type mismatch (from the compiler).

`com.twest.ages.rigvm` depends on `com.twest.ages` and `com.twest.ages.editor`; the graph editor needs Unity's built-in Graph Toolkit.

## 7. Dependencies on systems already on main

| From main | Used for |
|---|---|
| `ages_abi.h`, `ages_plugin.h`, loader, `ages_core` | everything |
| `ages_anim_types.h` | `ages_asset_id`, asset header, `ages_asset_info`, skeleton order |
| `ages_animcore` (static, ours) | asset registry, transforms, `dmath`, space helpers |
| `native/epic/anim/{two_bone_ik,ccdik,fabrik}.hpp` (derived) | the IK nodes call these instead of a second port; where the rig unit's behaviour differs (pole target kinds, weighting, stretch), the difference lives in `epic/units_ik.cpp` |
| `com.twest.ages`, `com.twest.ages.editor` | Unity binding and editor kit |

Systems never link each other: `retarget`, `anim` and `motion` are connected by the host (they write the pose the rig graph reads).

## 8. Licence

Derived files sit only in `native/systems/rigvm/epic/` and carry the ARCHITECTURE §1a header and Epic's notices. `src/`, `include/`, `internal/`, the compiler and the Unity package are ours (MIT); they never include a derived header (the seam in `internal/ages/rigvm/vm.hpp` is declared by us and implemented in `epic/`). No C# is ported. The package ships `LICENSE-UnrealEngine-EULA.md`, the fork notice and the acceptance wording, because it loads a library with derived code.

## 9. Tests and validator

Native ctests `ages_rigvm_<name>`:

| Test | Checks |
|---|---|
| `contract_check` | header sizes and table shape from C |
| `blob_fuzz` | 10k mutated program and hierarchy blobs are refused or run safely (sanitizers with clang) |
| `hierarchy` | local/model reads and writes, propagation, controls, limits |
| `vm_flow` | branch, switch, for loop, nested slices, lazy ranges, limits |
| `math_nodes` | each maths node against reference values |
| `compile` | graph → program, diagnostics for cycles, type errors, missing exec |
| `state_roundtrip` | save mid-run, load into a fresh context, same output |
| `space_invariance` | same scenario under left- and right-handed, Y-up and Z-up spaces |
| `batch` | split ranges give the same bytes as one range |
| `ik` | CCDIK reaches a target in range and keeps bone lengths |

CLI: `ages_host_cli swaptest rigvm` and `run rigvm` with a golden hash.

Unity validator `Ages.Rigvm.EditorTools.Tests.RigVmValidator.Run` prints `AGES-PASS`/`AGES-FAIL` for: bindings layout, import and cook of the sample graph, play-mode pose change on the sample skeleton, hot-swap mid-play, `AgesEditorAudit` and `OpenEachWindow`.

## 10. Risks

- **Size.** SCOPE-ALL sizes the row XL (~455k UE lines). This design ports the semantics and a few hundred node functions, not the framework; the node count is where the time goes.
- **Authoring is the product.** A VM without a usable graph editor and control handles is worth little; It is as large as A.
- **Overlap** with Unity Animation Rigging and with the procedural nodes in `retarget`. The difference is arbitrary graphs, controls and per-instance state.
- **Unverified port detail** (rows marked "No" in §2).
