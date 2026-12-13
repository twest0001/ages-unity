# Face rig: design (ages_facerig)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **facerig**. It **evaluates** a facial (or body-correction) rig: a few hundred control values go in; joint deltas, blend shape weights and material-map weights come out. It ports the evaluation code of UE 5.9's rig logic library. It does not create characters and ships no character data.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`**. Fetched `Engine/Plugins/Animation/RigLogic/Source/{RigLogicLib,RigLogicModule}` into the local UE 5.9.0 source tree (commit `3eff67728f3af055923319b71972e86b39cc77bd`, the same one `sky` pins). Every path in §3 is in that cache. `DNACalib` and `GeneSplicer` (`Engine/Plugins/Animation/`) were not read when this was written; their command list and public header were checked later and match §4.

> **Decision (2026-12-13, replaces the 2026-12-11 "no `.dna` importer" decision): `.dna` files are read.** The owner made face rigs from `.dna` files a priority. `dna_cook` reads binary files of versions 2.1 to 2.8 (`epic/dna_format.hpp`, `epic/dna_reader.cpp`); `dna_mesh_info` / `dna_mesh_read` read the geometry layer (`epic/dna_geometry.cpp`); `rig_blend` averages cooked rigs of one layout (`src/blob.cpp`). Unity has a `.dna` ScriptedImporter (rig as the main object, an optional skinned head as a sub-asset), a 52-expression mapping onto the raw expression controls, and runtime head blending. Still no `.dna` data ships beyond RigLogic's own small behaviour test file and synthetic files our test writer makes; full face files stay outside git (`~/ages-test-data/dna`).

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Names | System `facerig`, library `ages_facerig`, package `com.twest.ages.facerig`, C# `Ages.Facerig`, UI "AGES Face Rig". No Epic product names. "DNA" appears only as the file format being read (`.dna`). |
| Content | **Evaluation code only.** No MetaHuman data, no sample derived from it, no download link. Tests and samples use a small synthetic rig that our own code generates. |
| Ways in | `rig_cook`: build a rig from flat arrays (Unity-authored rigs, tests). `dna_cook`: a binary `.dna` file, 2.1 to 2.8; layers the build does not evaluate (networks, twist/swing, quaternion joint groups, unusable pose solvers) are left out and flagged `AGES_FACERIG_RIG_UNSUPPORTED_*`. |
| Asset | Cooked, versioned, pointer-free blob (`ages_asset_header`, magic `AFRG`), host-independent; registered under a host-chosen id. |
| Space | The blob keeps the source's axes and units. `asset_register` builds a change-of-basis from them to the host's `ages_space`; every output is converted. Authored rigs may declare "already in host space". |
| Outputs | Per joint: a **delta** from the rig's neutral (translation, quaternion, additive scale), or the composed local transform on request. Per blend shape channel and animated map: a float. |
| CPU only | Scalar C++ plus SSE2 for the block matrix multiply, fixed summation order, `-ffp-contract=off`. No AVX, NEON or half-float paths. Deterministic. No GPU work in the library. |
| Threads | `evaluate_range` is RANGE: one instance per index, writes only that instance's scratch and output slices. |
| State | Instances (asset id, LOD, control values) survive hot-swap. Outputs are recomputed. |

## 1. Scope and milestones

| Milestone | Contents |
|---|---|
| **M1** | Cooked asset, `rig_cook`, GUI→raw mapping, corrective expressions, joint groups (Euler in, quaternion out), blend shape channels, animated maps, LODs; space conversion; state; Unity component, jobs, validator. |
| **M2** | Pose-space interpolation (RBF solvers, including pose controllers) and twist/swing setups; Control Board and Debugger windows. |
| **M3** | The small neural networks that newer DNA files carry for joints (`mlbh`, `mlbe` layers): load and run on the CPU. This is inference of a rig's own data, not a content-generation tool. Rigs that need it are flagged until then. |
| Later | DNA editing operations (LOD strip, rename, remove joints/shapes, re-scale neutral) as editor tools; mesh and skin-weight import from the DNA geometry layer. |

A DNA file that contains a layer the build cannot evaluate still cooks. The rig info then sets `AGES_FACERIG_RIG_HAS_UNSUPPORTED_*`, and the importer shows it. It never fails silently.

## 2. Evaluation pipeline

Per instance, in this order (`RigLogicImpl::calculate`):

1. **Controls.** Either raw control values are given, or GUI control values are mapped to raw ones through a piecewise-linear table: each row `(gui, raw, from, to, slope, cut)`; rows whose range holds the input add `slope*x + cut`; outputs clamp to [0, 1]; consecutive rows with the same input/output pair stop after the first hit.
2. **Network controls** (M3): the rig's neural nets add values to the control buffer.
3. **Pose-space interpolation** (M2): RBF solvers read raw controls and write driven values.
4. **Correctives** (PSD): each output = clamp(weight × product of clamped inputs, ≤ 1).
5. The **input buffer** is now `raw | corrective | network | pose-driven` values. Every later stage reads it.
6. **Joints**: block-sparse matrix × input buffer per joint group, rows cut by LOD. Outputs are indexed `joint*9 + attribute` (translation, Euler rotation, scale); rotations are turned into quaternions with the DNA's rotation sequence and signs. Twist/swing (M2) runs after the matrices.
7. **Blend shape channels**: copy `input[control]` to `weight[channel]` for the channels active at this LOD.
8. **Animated maps**: a second conditional table over the input buffer.

The reverse mapping (raw → GUI) is ported too; the editor uses it to move GUI sliders when an animation drives raw controls.

## 3. Port map

All paths are under `Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/`. Ported files go in `native/systems/facerig/epic/` with the derived-file header (ARCHITECTURE §1a).

| UE source | AGES file | Milestone |
|---|---|---|
| `Private/riglogic/conditionaltable/`, `controls/` | `epic/eval_controls.cpp` | M1 |
| `Private/riglogic/psdnet/PSDNetImpl.cpp` | `epic/eval_psd.cpp` | M1 |
| `Private/riglogic/joints/` (`cpu/bpcm`, `cpu/CPUJoints*`, `quaternions`), `types/` | `epic/eval_joints.cpp` | M1 |
| `Private/riglogic/blendshapes/`, `animatedmaps/` | `epic/eval_outputs.cpp` | M1 |
| `Private/riglogic/riglogic/RigLogicImpl.cpp`, `RigInstanceImpl.cpp` (read for order and buffer sizes) | our own `src/frame.cpp` follows §2; nothing copied | M1 |
| `Private/dna/` (layer layout, readers), `Public/terse/` (big-endian archive rules) | `epic/dna_format.hpp`, `epic/dna_reader.cpp`, `epic/dna_geometry.cpp` (our own bounds-checked cursor; layout and conversions follow the source) | DNA |
| `Public/tdm/` (coordinate systems, rotation sequences and signs: the few functions used) | `epic/rig_math.cpp` | M1 |
| `Private/riglogic/rbf/` | `epic/eval_rbf.cpp` | M2 |
| `Private/riglogic/joints/cpu/twistswing/` | `epic/eval_twistswing.cpp` | M2 |
| `Private/riglogic/ml/`, `joints/cpu/ml/` | `epic/eval_ml.cpp` | M3 |
| `RigLogicModule/Private/AnimNode_RigLogic.cpp` (read for behaviour: apply order, composition) | our own Unity code; nothing copied | M1 |

Facts the port depends on, checked in the source:

- The `.dna` binary is **big-endian** (`terse` defaults to network byte order), starts with the bytes `DNA`, then a version and a section index, and ends with `AND`. Layer ids: `desc defn bhvr geom mlbh rbfb rbfe jbmd twsw mlbe dsce`.
- File versions 2.1 to 2.8 are accepted by the source reader. 2.1 uses a fixed section table instead of the index. The reader must handle both, and reject anything newer.
- Composition: `translation = neutral + delta`, `rotation = neutral * delta` (quaternion), `scale = neutral + delta`.
- Descriptor gives `translationUnit` (cm, m), `rotationUnit` (degrees, radians), the direction of each axis, and (from 2.7) rotation sequence and signs.

## 4. Left out, and why

| Left out | Why |
|---|---|
| DNA writers, JSON streams, `dump`/`restore` | We only read; our cooked blob replaces the dump. The tests have a small writer of their own (`tests/dna_writer.hpp`). |
| Geometry layer: vertex colours, normals per corner beyond the layouts, more than 4 skin influences | `dna_mesh_read` gives one vertex per (position, UV, normal) layout, the 4 strongest influences renormalized, and sparse blend shape deltas; that is what a Unity mesh takes. |
| `trimd` AVX/NEON/half-float, `pma`, `trio`, `status` | Replaced by SSE2/scalar code, the host allocator, in-memory buffers and `ages_result`. |
| UE module: `UDNAAsset`, skeletal-mesh DNA readers, the Control Rig unit, anim node glue | UObject layer. The Unity binding is our own. |
| `DNACalib` | Editor-side DNA editing. Later (see §1), if users need it. |
| `GeneSplicer` | Its region-wise splicing is not ported. AGES blends whole heads of one family instead (`rig_blend` for the rig, `AgesFaceHeadBlend` for meshes and skeleton): a weighted average of existing heads, no generation. |
| MetaHuman Creator, MetaHuman Animator, any capture or solve | Excluded by the AI-art / generative rule and by licence. |

## 5. Data model

**Cooked rig blob** (`AGES_ASSET_FACERIG`, payload version 1). `ages_asset_header`, then a table of sections `(fourcc, offset, size, count)`, each 16-byte aligned, little-endian, no pointers: `META` (counts, units, axes, flags), `STRS` (names), `JNTS` (parents, neutrals), `CTRL` (GUI→raw rows), `PSDS`, `JGRP` (per group: LOD row counts, input indices, output indices, block-padded values), `BSHP`, `AMAP`, `LODS`, then the pose driver sections (`PSOL`, `PPOS`, `PLOD`, `PIDX`, `PSPS`, `POUT`, `PWGT`, `PFLT`) and `RDEF` (raw control starting values), empty when unused; `TWSW` and `MLNN` are still to come. `asset_register` validates every offset, count and index **once**, so evaluation needs no checks per element.

**Instance** (`ages_facerig_instance`): asset id, LOD, user data, GUI and raw control values, network mask values, and per-instance scratch (input buffer, joint output buffer) sized from the asset.

**Limits:** 65535 controls, joints, channels and maps (the DNA uses 16-bit indices), 32 LODs, 64 MiB per cooked blob, 4096 instances by default (`query("max_instances")`).

## 6. C ABI

Header: `native/systems/facerig/include/ages/ages_facerig.h` (our own, MIT). Internal layouts for the ported code: `native/systems/facerig/epic/internal/ages/epic/ages_facerig_epic.h` (derived, EULA only; not bound to C#).

| Group | Functions | Marking |
|---|---|---|
| Cook | `rig_cook`, `dna_cook` (stream the blob to an `ages_writer`) | ANY |
| Assets | `asset_register`, `asset_unregister` | MAIN |
| Queries | `rig_info`, `rig_names`, `rig_name`, `rig_joint_parents`, `rig_joint_neutral`, `rig_lod_indices` | READ |
| Instances | `instance_create`, `instance_destroy`, `instance_set_lod`, `instance_set_controls` | MAIN |
| Readback | `instance_get_values` (any stage of the input buffer, for the debugger), `raw_to_gui` | READ |
| Frame | `evaluate_range` | RANGE |

**Frame contract.** `ages_facerig_frame` names the instances and flat arrays with per-instance offsets: optional control input (GUI or raw; none = use the values stored on the instance), joint transforms, blend shape weights and map weights. Every output pointer is optional. Joints, channels and maps outside the instance's LOD are written as neutral (zero delta, zero weight), so the host never reads stale data. An invalid instance handle leaves its slices untouched and sets its entry in `results`.

**Names.** Controls, joints, channels and maps have UTF-8 names; hot paths match them by `ages_name_id`. This is what links `ages_anim` player curves to raw controls.

**Versioning:** API 1.0, state schema 1, blob payload version 1. `query`: `max_instances`, `max_assets`, `features` (bit per milestone stage).

## 7. Hot-swap state

Chunks: `FRIN` (required): for each live instance, its slot and generation, asset id, LOD, user data, GUI values, raw values, network mask values. `FRPL` (required): handle pool generations. Assets are not saved: the host re-registers them under the same ids before `state_load`. If an asset is missing or its counts changed, the instance is restored with neutral controls and a warning, not dropped.

## 8. Axes and units

Each DNA axis has a direction (left, right, up, down, front, back). `M` is the 3×3 matrix whose columns are the host's `ages_space` vectors for those directions, and `u = unit_in_metres / meters_per_unit`. Then:

- translation `t' = u · M t`
- quaternion `(v, w)' = (det(M) · M v, w)` (correct for mirrored bases too)
- scale delta and neutral scale: permuted by `|M|`

For Unity (right +X, up +Y, forward +Z) and a Y-up DNA whose X points left, `M = diag(-1, 1, 1)`, which is what Unity's FBX importer does to the mesh. The `space_invariance` test cooks one rig and registers it in two host spaces; outputs must be exact images of each other.

## 9. Unity binding (`com.twest.ages.facerig`)

Depends on `com.twest.ages`, `com.twest.ages.editor`, Burst, Collections, Mathematics. `com.twest.ages.anim` is optional (version define).

**Runtime**
- `FaceRigAsset` (ScriptableObject): cooked bytes, name lists, info; registered once per world under a stable id.
- `AgesFaceRig` (component): the asset, the `SkinnedMeshRenderer`s, the root bone, LOD, a joint/shape/map **binding table** matched by name, and the **apply mode**: `OnBindPose` (default: Unity bind pose ⊕ delta, robust against importer axis differences) or `Absolute` (rig neutral ⊕ delta).
- Controls come from script (`SetRaw`, `SetGui`), from animated serialized fields (AnimationClips), or from `ages_anim` curve output matched by name id.
- `FaceRigSystem`: after animation (`LateUpdate`), one `IJobParallelFor` over `evaluate_range`, then `IJobParallelForTransform` for joints; blend shape weights (×100) and material properties on the main thread.

**Editor** (rules in `docs/EDITOR-UX.md`)

| Tool | Where | What |
|---|---|---|
| `FaceRigAsset` inspector | Inspector | Counts, LODs, units and axes, unsupported-layer warnings, searchable name lists. |
| `AgesFaceRig` inspector | Inspector | Binding table with unmatched names flagged and an **Auto-bind** fix; bind-pose vs neutral mismatch check. |
| Face Control Board | `Window/AGES/Face Rig/Control Board` | Searchable sliders for GUI and raw controls with Scene preview in Edit Mode, undo, reset, save and load pose presets, record to AnimationClip. |
| Face Rig Debugger | `Window/AGES/Face Rig/Debugger` | Live values per stage, active joints and shapes per LOD, evaluate time, library status chip. |
| Rig authoring (M2) | `FaceRigDefinition` asset | Define controls and map them to blend shapes and bone poses captured from the scene; cooks through `rig_cook`. This makes the system useful without any `.dna` file. |


## 10. Tests and validator

Native (`native/systems/facerig/tests/`, ctest `ages_facerig_<name>`): `conditional_table`, `psd`, `joints_blocks` (SSE2 against a scalar reference, bit-equal), `lod`, `space_invariance`, `cook_roundtrip`, `fuzz_blobs` (truncation and bit flips of cooked blobs, junk bytes into `dna_cook`, also under the clang sanitizer preset), `state_roundtrip`, `rbf`, `twist_swing` (M2). CLI scenario `facerig` in `native/hosts/cli/scenarios_facerig.c` for the swap test. Header check `native/tests/headers/check_facerig_headers.sh`.

Native `dna_import`: RigLogic's behaviour test file; files the test writer makes in the 2.1, 2.5 and 2.8 layouts (cook, evaluate, geometry); rejected and damaged files (truncation, bit flips; also under the sanitizer preset); rig blending; and every `*.dna` in `$AGES_DNA_SAMPLES` (default `~/ages-test-data/dna`, plus `local-only/`) when present.

Unity EditMode (`Ages.Facerig.Tests.EditMode`, NUnit): cook, mesh read, head build and binding, evaluation through the expression mapping, importer round trip, rig and mesh blending, and the full face files above when present (skipped otherwise).

Unity: `Ages.Facerig.EditorTests.Validation.Run` logs `AGES-PASS`/`AGES-FAIL`: struct layouts against `layout_dump.c`; cook the synthetic rig; register; evaluate 100 instances in jobs; compare golden values; apply to a generated skinned mesh; hot-swap and compare; run the editor UX audit.

## 11. Dependencies on `main`

| Needs | State |
|---|---|
| Native core, loader, ABI (`ages_abi.h`, `ages_plugin.h`), `ages_add_system`, `gen_bindings.py` | on `main` |
| `ages_anim_types.h` (`ages_asset_id`, `ages_asset_header`, `ages_curve_value`) | on `main`; header only, no link to `ages_animcore` |
| `com.twest.ages`, `com.twest.ages.editor` | on `main` |
| `com.twest.ages.anim` (curve input) | on `main`; optional |

## 12. Licence and third party

- Derived files: only `native/systems/facerig/epic/`, with the header from ARCHITECTURE §1a above Epic's two notice lines. The library as a binary is under the Unreal Engine EULA. No C# is ported, so the package has no `EpicDerived/` folder.
- Our own files: MIT. The package ships `LICENSE-UnrealEngine-EULA.md`, `NOTICE.md` and the fork notice, like `com.twest.ages.sky`.
- Third party: the fetched RigLogic folders contain no `.tps` file, and the support libraries inside them (`terse`, `tdm`, `trimd`, `pma`, `trio`, `status`) carry Epic's own notice. Nothing goes in `third_party/`.
- `docs/SOURCES.md` lists every ported file.

## 13. Risks and open decisions

1. **Rig content.** `.dna` files are imported (decision at the top); none ship beyond test files.
2. **Test content.** Only rigs the tests and the sample build in code.
3. **Patents:** not searched. Pose-space deformation and the compressed joint matrix are worth adding to the PLAN §3 freedom-to-operate list.
4. **Joint-space mismatch** between a DNA and the same character's FBX import is the likeliest Unity bug; the default `OnBindPose` mode and the inspector check are there for it.
5. **Performance** is unmeasured. Target for M1: under 0.1 ms per face at LOD 0 on one worker; measure before optimising beyond SSE2.
