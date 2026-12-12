# Animation: design (ages_anim, ages_retarget, ages_motion)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), build-list items #2 and #3 (`docs/ARCHITECTURE.md` §8). The contracts are committed and compile-checked:

| Header | Library | What it is |
|---|---|---|
| `native/include/ages/ages_anim_types.h` | shared | Asset ids and blob header, skeleton and clip cook input, clip events, warp-window encoding, axes, easing, trajectory samples |
| `native/systems/anim/include/ages/ages_anim.h` | `ages_anim` (system `anim`) | Thin core: cook, sample, pose maths, layered players |
| `native/systems/retarget/include/ages/ages_retarget.h` | `ages_retarget` (system `retarget`) | Rigs, retargeters, every 5.9 IK solver and retarget op, IK and retarget instances, tools, offline bake |
| `native/systems/motion/include/ages/ages_motion.h` | `ages_motion` (system `motion`) | Inertialization and dead blending, motion matching, root-motion warping, pose warping, trajectory prediction |
| `native/systems/retarget/epic/include/ages/epic/ages_retarget_defs.h` | `ages_retarget` (derived, EULA only) | The 5.9 IK solver and retarget op settings, field for field |
| `native/systems/motion/epic/include/ages/epic/ages_motion_defs.h` | `ages_motion` (derived, EULA only) | The 5.9 inertializer, motion-matching, orientation and stride warping settings, and the schema and database cook inputs |

The two `_defs.h` headers copy 5.9 layouts and names, so they are derived files under `epic/include`, like move's `ages_move_defs.h` (ARCHITECTURE §1a). The own headers pass their structs as `const void* settings` (null = the 5.9 defaults) and offer `settings_default(ctx, kind, out)`, which fills the prefix of `out` that its `size` field asks for. Hosts that may not include `epic/` headers (the CLI host) pass them as bytes.

Check: `distrobox enter ages-build -- bash native/tests/headers/check_anim_headers.sh` (gcc, clang, MinGW; C11 and C++17; `-Wpadded -Werror`). `scripts/gen_bindings.py` parses all six into `com.twest.ages`, `com.twest.ages.anim`, `.retarget` and `.motion`, and its layout dump compiles and runs.

Source: Unreal Engine **5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`**. Files read: §12.

---

## 0. Decisions at a glance

1. **Three libraries plus a shared static core.** `anim`, `retarget` and `motion` are separate hot-swappable DLLs. They never link each other. Each links `ages_animcore` (our own static library: skeleton/clip blob readers, ACL decode, SoA pose maths, asset registry), so each can read the same skeleton and clip blobs on its own.
2. **Our own thin anim core; no ozz at runtime.** ARCHITECTURE §8 says "on ozz-animation". This design changes that: ozz containers are `std::vector`, which pulls `std::__throw_length_error` from libstdc++ and breaks the no-libstdc++ rule. The core we need (skeleton, SoA pose, local-to-model, blend, sample) is about 1.5k lines. ozz may still be used **offline** as a reference in tests, not linked.
3. **Port the 5.9 runtime algorithms; replace the UObject layer with blobs and instances.** UE assets (`UIKRigDefinition`, `UIKRetargeter`, `UPoseSearchSchema`, `UPoseSearchDatabase`) become cooked, pointer-free blobs. Anim nodes (`FAnimNode_*`) become per-character instances evaluated in RANGE batches.
4. **Axis- and unit-neutral.** UE is Z-up, X-forward, left-handed, centimetres. Every axis use in ported code is rewritten to `ages_space` `up/forward/right`. Every cm constant is scaled by `0.01 / meters_per_unit`. Rotators become quaternions in the ABI. A grep gate and a space-invariance test enforce this (§8).
5. **ACL 2.1.0 (MIT) for clip compression** (with its dependency RTM, MIT), vendored from upstream. The copy inside UE is not used.
6. **Motion matching search structures are partly our own.** UE's KD-tree wraps nanoflann (BSD-2, `std::vector`, may throw) and PCA uses Eigen (MPL-2). We write a flat KD-tree and a Jacobi eigen-solver ourselves. We port the 5.9 `VPTree.h` and brute-force search, and keep UE's index layout, costs and biases.
7. **First milestone: inertialization for existing Mecanim users** (ARCHITECTURE §8), then retarget bake, then FBIK at runtime, then motion matching.
8. **Unity runs two modes.** Mode A post-processes Mecanim (inertialization, IK, runtime retarget). Mode B is native-driven batch playback (players, MM) over N characters. Spike 0 measures the managed-to-native hop per character before Mode A is committed (§9.1).

---

## 1. Scope and milestones

| M | Content | Libraries |
|---|---|---|
| M0 | Spike 0: Burst `IAnimationJob` → native call cost, 100+ characters; TransformAccess batch alternative | anim (stub) |
| M1 | animcore + `ages_anim`: skeleton/clip cook (raw + ACL), sampling, pose maths, players, events, root motion, state save | anim |
| M2 | **Inertialization + dead blending** on Mecanim (Mode A) | motion (inertializer only) |
| M3 | Rig + retargeter cook, IK chains/FK chains/pelvis ops, full-body IK, limb/pole solvers; offline bake to clip | retarget |
| M4 | Remaining retarget ops (speed planting, stride warping, floor constraint, …), runtime retarget instances, auto-characterize, auto-map, auto-align | retarget |
| M5 | Motion matching: schema/database cook, brute force + VP-tree + PCA/KD-tree, characters with blend stack, debugger | motion |
| M6 | Root-motion warping (skew, scale), orientation and stride warping, trajectory predictor | motion |
| later | Slope warping, root offset, steering, foot placement (2k lines), adjustment-blend warp, procedural rig nodes (look-at, springs, aim; ported from the matching UE rig units as plain functions), mesh-to-mesh auto-align, mirroring tables UI, interaction (multi-character) search | all |

Out of scope: UE's anim graph, blueprints, montages, sync groups across graphs, Mass/UObject integration, replication, the editors themselves (we port only their pure-maths tools, §2.4).

---

## 2. Port map (UE 5.9 → AGES)

Legend: **PORT**: algorithm and data layout ported into `epic/`, renamed to our style, UObject/reflection removed. **ADAPT**: ported but restructured (no virtuals, arrays not `TSharedPtr`, settings via blobs). **OWN**: our own code replaces it. **ENGINE**: stays in the engine binding (Unity C#). **SKIP**: not used.

Paths are relative to `Engine/`. Line counts are of the `.cpp`.

### 2.1 Retargeting and IK (`ages_retarget`, `native/systems/retarget/epic/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Plugins/Experimental/FullBodyIK/Source/PBIK/Private/Core/PBIKSolver.cpp`, `PBIKBody.cpp`, `PBIKConstraint.cpp` (+ `Public/Core/*.h`, `PBIK_Shared.h`) | 1101+166+356 | **ADAPT** | Position-based rigid-body solver. `FConstraint` virtual hierarchy → two typed arrays (pin, joint) iterated in the original order (pure virtuals would need `__cxa_pure_virtual` from libstdc++). `TSharedPtr` → indices. Mass uses `GLOBAL_UNITS = 100` (cm) and `MIN_MASS 0.5` → scaled by units. Pre-pull per-axis alphas map to `AGES_AXIS_*`. Preferred angles and limits stay bone-local (UE Euler order Pitch=Y, Yaw=Z, Roll=X reproduced by a helper on bone axes). |
| `RigUnit_PBIK.cpp` | 206 | **SKIP** | Control-rig wrapper. |
| `Plugins/Animation/IKRig/Source/IKRig/Private/Rig/IKRigProcessor.cpp`, `IKRigSkeleton.cpp` | 606+576 | **ADAPT** | Goal resolution (additive/component/world spaces, alphas, lerp/slerp from the input pose), solver stack order, excluded bones, local/global pose bookkeeping. `UIKRigDefinition` → rig blob. |
| `…/Rig/Solvers/IKRigFullBodyIK.cpp` | 491 | **ADAPT** | Adapter from rig goals and bone settings to the PBIK solver. |
| `…/Rig/Solvers/LimbSolver.cpp`, `IKRigLimbSolver.cpp` | 631+262 | **PORT** | Two-bone/FABRIK hybrid with hinge axis, limits and twist correction. |
| `…/Rig/Solvers/IKRigPoleSolver.cpp`, `IKRigBodyMoverSolver.cpp`, `IKRigSetTransform.cpp`, `IKRigStretchLimb.cpp` | 310+287+~150+720 | **PORT** | Body mover's per-axis ± alphas → `AGES_AXIS_*`. Stretch limb squash direction stays bone-local. |
| `…/Retargeter/IKRetargetProcessor.cpp` | 2400 | **ADAPT** | Initialization (resolved chains, bone params by normalized length, `GetTransformAtChainParam`), base poses from the target retarget pose, op stack phases (RunBeforeChildren / Run / RunAfterParent), LOD gating, source-scale pre-pass, "no scale in input poses" rule. Profiles and property overrides (`IKRetargetProfile.cpp`, `IKRetargetOverrides*.cpp`) become `retarget_set_param`. |
| `…/Retargeter/RetargetOps/*.cpp`: FKChains (1241), FloorConstraint (790), RunIKRig (740), IKChains (576), PinBone (524), StrideWarping (523), PelvisMotion (519), AlignPoleVector (463), SpeedPlanting (461), RootMotionGenerator (446), StretchChain (359), BlendToSource (313), CopyBasePose (308), CurveRemap (237), ScaleGoals (228), OffsetGoals (222), ScaleSource, AdditivePose, FilterBone, RetargetPose | ~9.5k | **ADAPT** | One C++ class per op without virtuals: a `switch` on kind in the op runner, settings from the blob, per-instance runtime state in a flat struct (springs, filters, plant points) that the state chunk saves. All 20 ops are in the 1.0 contract. **Hard-coded Z-up sites** (§8): FloorConstraint 17, PelvisMotion 10, StrideWarping 9, SpeedPlanting, RootMotionGenerator, ScaleGoals. |
| `…/RetargetOps/WeaponGoalsOp.cpp`, `RetargetCurvesOp` | 298 | **SKIP** (1.0) | WeaponGoals assumes one studio's rig bone names. RetargetCurves reads curves from an anim instance; CURVE_REMAP covers the useful part. |
| `…/Retargeter/IKRetargetChainMapping.cpp` | 291 | **PORT** | Exact and fuzzy (Levenshtein on normalized names) auto-map. |
| `…/Source/IKRigEditor/Private/RigEditor/IKRigAutoCharacterizer.cpp` (+ `.h` templates) | 1943 | **ADAPT** (editor read) | Pure data + maths: 23 skeleton templates (names, parents, chains, FBIK setup), scoring (threshold 0.1), `AdaptTemplateToHierarchy`. Templates with Epic product names get neutral ids (§11.3). |
| `…/IKRigEditor/Private/RigEditor/IKRigAutoFBIK.cpp` | 164 | **PORT** | Default FBIK settings per template. |
| `…/IKRigEditor/Private/RetargetEditor/IKRetargeterPoseGenerator.cpp` | 745 | **PORT** | Auto-align: chain-to-chain, local axes, global axes, snap to ground. Mesh-to-mesh needs skin weights → API 1.1. |
| `…/AnimNodes/AnimNode_RetargetPoseFromMesh.cpp`, `AnimNode_IKRig.cpp` | 664+472 | **ENGINE** | Their role (copy a source pose each frame, set goals) is the Unity component's job. |
| `Source/Runtime/AnimationCore/Private/TwoBoneIK.cpp`, `FABRIK.cpp`, `CCDIK.cpp` | 187+84+140 | **PORT** into `native/epic/anim/` | Used by retarget (limb, pole) now and by motion's foot placement later. 5.9 orientation and stride warping only move IK-foot bones; they do not call these. |
| `…/IKRig/Source/IKRigDeveloper`, `IKRigEditor` UI, `ControlRig` integration | — | **SKIP** | Editor UI is Unity-side (§9.4). |

### 2.2 Motion (`ages_motion`, `native/systems/motion/epic/`)

| UE 5.9 source | Lines | Decision | Notes |
|---|---|---|---|
| `Source/Runtime/Engine/Private/Animation/AnimNode_Inertialization.cpp` (+ `Classes/Animation/AnimNode_Inertialization.h`, `AnimInertializationRequest.h`) | 1522 | **ADAPT** | Pose snapshots (prev and prev-prev), per-bone diff (translation/rotation/scale magnitude + speed, curves), `CalcInertialFloat` quintic (t1 clamped by −5·x0/v0, a0 = max(0, (−8 t1 v0 − 20 x0)/t1²)), request queue (shortest wins), blend profiles, spaces Default/World/WorldRotation, filtered bones/curves. **Path correction:** ARCHITECTURE §8 says AnimGraphRuntime; in 5.9 it is in `Engine` runtime. |
| `Source/Runtime/Engine/Private/Animation/AnimNode_DeadBlending.cpp` | 1141 | **ADAPT** | Extrapolation with exponential velocity decay, half-life from diff/velocity clamped to [min, max], crossfade with easing. Velocity clamps 500 cm/s and 360°/s → host units and radians. |
| `Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchIndex.cpp`, `PoseSearchSchema.cpp`, `PoseSearchFeatureChannel*.cpp` (Position, Velocity, Heading, Trajectory, Pose, Curve, Phase, Distance, Padding, FilterCrashingLegs, Group) | ~5k | **ADAPT** | Index layout (values, weights-sqrt, mean, PCA values/projection, pose metadata with fp16 cost addend, per-asset ranges), channel indexing and query building, component stripping (StripXY/StripZ → strip horizontal/vertical about `up`), continuing-pose reuse. |
| `…/PoseSearchDatabase.cpp` (search parts), `PoseSearchLibrary.cpp` (`UpdateMotionMatchingState`), `PoseSearchContext.cpp`, `PoseSearchHistory.cpp`, `PoseSearchResult.cpp`, `PoseSearchFilter.cpp`, `PoseSearchCost.h` | ~8k | **ADAPT** | Cost = weighted squared distance + pose addend + continuing-pose bias; biases (continuing −0.01, looping −0.005, base 0); non-selectable poses (pose-jump window, disable-reselection, reselect history); search throttle; play-rate range; pose history ring for velocity channels. |
| `…/PoseSearchDerivedData.cpp`, `PoseSearchAssetIndexer.cpp`, `PoseSearchAssetSampler.cpp` | 3278+794+797 | **ADAPT** | Offline build: sample every clip at the schema rate, index channels, normalize (Normalize preprocessor), PCA, trees. DDC/async-task plumbing is dropped (cook runs on host `parallel_for`). |
| `…/Public/PoseSearch/VPTree.h` | 491 | **PORT** | Self-contained. |
| `…/Private/KDTree.cpp`, `Public/PoseSearch/KDTree.h` | 820+344 | **OWN** | Wraps nanoflann. We write a flat KD-tree with the same query contract (max leaf 16, 200 neighbours). |
| PCA via Eigen `SelfAdjointEigenSolver` (in DerivedData) | — | **OWN** | Jacobi eigen-solver on the covariance matrix (dims ≤ a few hundred, offline). |
| `…/AnimNode_MotionMatching.cpp` | 553 | **ADAPT** | Node settings (blend time 0.2, pose-jump threshold, reselect history 0.3, throttle, play-rate range, inertial blend flag) → `ages_mm_character_desc`. |
| `Plugins/Animation/BlendStack/Source/…/AnimNode_BlendStack.cpp` | 1677 | **ADAPT** | Blend stack of up to `max_active_blends` sampled clips with crossfade weights; feeds the MM character output. |
| `…/PoseSearchInteraction*.cpp`, `Chooser/*`, `PoseSearchTrajectoryLibrary.cpp` ground prediction | ~7k | **SKIP** (1.0) | Multi-character interaction and chooser integration are later. Trajectory prediction is our own spring predictor (`trajectory_predict`); hosts with their own prediction pass samples directly. |
| `Plugins/Animation/MotionWarping/Source/MotionWarping/Private/RootMotionModifier.cpp`, `RootMotionModifier_SkewWarp.cpp` | 934+488 | **ADAPT** | Window state machine (waiting/active/marked for removal), warp target at window start or followed, SkewWarp `WarpTranslation` (sync space from the actor's forward/up, shear + scale toward the target), rotation warp (default/facing; slerp/clamped/constant rate), subtract remaining. 20 + 16 Z-up sites. |
| `…/RootMotionModifier_AdjustmentBlendWarp.cpp`, `RootMotionModifier_PrecomputedWarp.cpp` | 486+455 | later | |
| `…/MotionWarpingComponent.cpp`, `AnimNotifyState_MotionWarping.cpp`, adapters | ~1.4k | **ENGINE** | Becomes the Unity component and clip-event authoring. |
| `Plugins/Animation/AnimationWarping/Source/Runtime/Private/BoneControllers/AnimNode_OrientationWarping.cpp` | 810 | **ADAPT** | Manual/graph modes, root-motion vs locomotion direction about `up`, counter-compensation, interp speeds, spine distribution, IK-foot counter-rotation. |
| `…/AnimNode_StrideWarping.cpp` | 483 | **ADAPT** | Stride scale along the locomotion direction, floor normal, pelvis adjustment, thigh compensation, FK clamp. |
| `…/AnimNode_SlopeWarping.cpp`, `AnimNode_OffsetRootBone.cpp`, `AnimNode_Steering.cpp`, `AnimNode_FootPlacement.cpp` | 732+634+175+2015 | later | Reserved feature bits in `ages_pose_warper_desc`. |
| `Plugins/Animation/AnimationLocomotionLibrary/…/AnimDistanceMatchingLibrary.cpp` | 286 | **PORT** (helper in animcore-side tools) | Distance-curve stepping at 1/30 s; used by the DISTANCE channel and a future distance-matching player param. |
| `Plugins/Experimental/Animation/MotionTrajectory` | ~480 | **SKIP** | Character-movement-bound. |

### 2.3 Core (`ages_anim` + `ages_animcore`)

| UE 5.9 source | Decision | Notes |
|---|---|---|
| `FReferenceSkeleton`, `FCompactPose`, `FAnimationRuntime` (`BonePose.h`, `AnimationRuntime.h`) | **OWN** (read for semantics) | Our skeleton/pose types, local↔model, blend, additive; same maths, no UObject. |
| Engine's anim sequence sampling, `UAnimSequence` codecs | **OWN** | Raw + ACL codecs. |
| ACL plugin inside UE | **SKIP** | Upstream ACL 2.1.0 is vendored instead (identical algorithm, cleaner licence trail). |
| Sync markers / sync groups | **OWN** | Leader/follower by markers or normalized time inside one player only. |

### 2.4 Editor-module reads (these files only)

`IKRigAutoCharacterizer`, `IKRigAutoFBIK` and `IKRetargeterPoseGenerator` (in `IKRigEditor`) and `PoseSearchDerivedData`/`PoseSearchAssetIndexer` (runtime module, editor-only code paths). Everything else under `*Editor*` stays unread.

---

## 3. Libraries and folders

```
native/include/ages/ages_anim_types.h            shared types (our code)
native/systems/anim/
  include/ages/ages_anim.h                       API (our code)
  animcore/                                      ages_animcore STATIC (our code, -fPIC)
    include/ages/animcore/*.hpp                  skeleton.hpp clip.hpp pose.hpp soa.hpp space.hpp
    src/*.cpp                                    registry.cpp (assets: id→blob, hash→blob, refcounts)
                                                 skeleton_blob.cpp clip_blob.cpp codec_raw.cpp codec_acl.cpp
                                                 pose.cpp (local/model, blend, additive) events.cpp
                                                 scratch.cpp (per-worker arenas)
  src/                                           anim.cpp (plugin desc, API table), players.cpp, state.cpp
  tests/                                         ctest sources
  CMakeLists.txt                                 add_library(ages_animcore STATIC …) + ages_add_system(anim …)
native/systems/retarget/
  include/ages/ages_retarget.h
  epic/include/ages/epic/ages_retarget_defs.h    derived solver and op settings
  src/                                           plugin glue, blob cook/validate, instances, state, tools glue
  epic/                                          PBIK, rig processor + solvers, retarget processor + ops,
                                                 chain mapping, auto-characterizer data + algorithm, pose generator
  tests/
native/systems/motion/
  include/ages/ages_motion.h
  epic/include/ages/epic/ages_motion_defs.h      derived settings and cook inputs
  src/                                           plugin glue, cook, instances, state, kdtree.cpp, pca.cpp, trajectory.cpp
  epic/                                          inertialization, dead blending, schema/channels/index/search,
                                                 VP-tree, blend stack, root-motion modifiers, orientation/stride warping
  tests/
native/epic/anim/                                two-bone IK, FABRIK, CCD (retarget now, motion later)
native/third_party/acl/  native/third_party/rtm/ upstream ACL v2.1.0 and its RTM release, with LICENSE files
```

- `ages_add_system` already compiles each system's `epic/` and links `native/epic/` (`ages_epic`). `retarget` and `motion` add `target_link_libraries(ages_<sys>_obj PUBLIC ages_animcore)` and `target_include_directories(… PRIVATE ${AGES_NATIVE_DIR}/systems/anim/animcore/include)`. Systems are added in alphabetical order (`anim` first), and target references resolve at generate time anyway.
- `ages_animcore` contains **no** Epic-derived code, so `anim` is EULA-free. `retarget` and `motion` link `epic/` and are EULA-covered binaries (ARCHITECTURE §1a, last paragraph).
- Internal C++ namespace: `ages::anim`, `ages::retarget`, `ages::motion`. Ported classes are renamed (`FPBIKSolver` → `ages::retarget::pbik::Solver`, etc.); no `F`/`U`/`A` prefixes.
- Maths: our own `ages::anim::Transform` (quat, vec3, vec3 scale) keeps **UE `FTransform` multiplication semantics**: `A * B` applies A then B (child-to-parent: `model = local * parent_model`). Ported code keeps its operand order unchanged. Trig comes from `ages::core::dmath` (deterministic). SoA 4-wide pose kernels in animcore use SSE2 intrinsics only.

---

## 4. Data model

### 4.1 Assets, ids and blobs

- **Blob** = `ages_asset_header` (magic = kind, per-kind version, size, FNV-1a-64 content hash) + payload. Little-endian, 16-byte-aligned sections, offsets instead of pointers. Untrusted: `asset_register` validates every offset, count, index and hash (fuzzed, §10.2).
- **Ids** are host-chosen (`ages_asset_id`, nonzero). The Unity binding derives them from the asset GUID (FNV-1a-64 of the GUID string) and checks for collisions per library. The same id is reused when assets are re-registered after a swap.
- **References between blobs are content hashes**, resolved at register time against blobs already registered **in the same library**. Registration order: skeleton → clips, masks → rigs → retargeters; skeleton → clips → schema → database. A missing reference fails with `AGES_ERR_NOT_FOUND`.
- **Each library registers what it needs** from the same host bytes (zero-copy with `AGES_ASSET_REG_RETAIN`). `anim`: skeleton, clip, mask. `retarget`: skeleton, clip (bake), rig, retargeter. `motion`: skeleton, clip, schema, database.

| Kind | Payload (version 1) |
|---|---|
| Skeleton `ASKL` | bone count; parents (int16); name ids; name string table (tools only); ref pose LOCAL (SoA qvv); derived: ref MODEL pose, bone lengths, depths, child ranges |
| Clip `ACLP` | skeleton hash; rate; frame count; flags; codec id; ACL compressed transform tracks or raw SoA frames; float curves (ACL scalar tracks or raw) with name ids; root-motion track (raw per frame, root bone space, ground-projected per §4.3); events sorted by start; sync markers |
| Mask `AMSK` | skeleton hash; per-bone weights |
| Rig `ARIG` | skeleton hash; goals (name id, bone); chains (name id, start, end, goal); solver records (kind, enabled, settings payload with names resolved to indices); excluded bones; retarget root; name string table |
| Retargeter `ARTG` | source/target rig hashes; retarget poses per side (LOCAL rotation offsets, root offset); current pose per side; chain map (indices); op records (kind, enabled, parent, settings payload, LOD threshold) |
| MM schema `AMSC` | skeleton hash; sample rate; flattened channel tree with dimension offsets; preprocessor; mirror bone table and axis |
| MM database `AMDB` | schema hash; clip hashes per entry; per-entry ranges, mirror, flags, tag; pose metadata (value offset, entry index, block-transition flag, fp16 cost addend); values (float32, normalized); weights-sqrt; mean; PCA projection and PCA values; KD-tree nodes; VP-tree nodes; search mode and biases |

### 4.2 Poses, spaces and curves

- Poses cross the ABI as arrays of `ages_transform` (48 B), one per bone in skeleton order. **LOCAL** = parent-relative; **MODEL** = relative to the skeleton root's parent, i.e. the character's own transform. Libraries never see world space except through `world_from_model` inputs (warping, world-space inertialization, world-space IK goals, MM trajectory).
- Skeletons are topologically ordered (`parents[i] < i`), which makes local→model a single forward pass.
- Retarget source poses are **MODEL without scale** (the 5.9 processor's rule); the scale-source op applies scale.
- Curves: players, inertializers and MM characters fix a curve layout at create time (`curve_name_ids`). Clip curves are matched by name id. Retargeting passes `(name_id, value)` lists because the curve set differs per side.

### 4.3 Root motion

- Clip cook with `AGES_ROOT_MOTION_EXTRACT` stores the root bone's motion as a separate track (relative to frame 0) and leaves the root bone's ground-projected frame-0 transform in the pose. "Ground-projected" means the component along `space.up` is kept and yaw about `up` is kept. This matches UE's "root motion from the root bone" with "force root lock".
- Players and MM characters output the per-frame delta in the root's space at the start of the frame. The host applies it to the character (Unity: `CharacterController.Move` / `Rigidbody.MovePosition`, or `Animator.OnAnimatorMove` in Mode A). Warping takes the delta in and returns a warped delta.

---

## 5. The C ABI

All three follow ARCHITECTURE §2–§4 and the existing pattern: one exported `ages_plugin_get`, an `ages_<sys>_api` table starting with `size, version`, handles from `AGES_DEFINE_HANDLE`, MAIN/READ/RANGE markings, and append-only structs with `size, version` (hot-path arrays without headers, versioned by API minor). RANGE entries take only the context, a **const pointer** to a frame packet and three `uint32_t` (no by-value struct larger than 8 bytes, BC1064).

### 5.1 `ages_anim` (24 functions)

- **Assets** (MAIN register/unregister; READ info): `asset_register`, `asset_unregister` (fails while a player uses it), `asset_info`.
- **Cook** (ANY): `skeleton_cook`, `clip_cook` (ACL; uses host `parallel_for`), `mask_cook`.
- **Queries** (READ): skeleton info, parents and ref pose, bone by name id, bone name, clip info, clip events, clip root motion between two times.
- **Stateless pose maths**: `sample_range` (RANGE over sample jobs), `local_to_model`, `model_to_local`, `blend_poses`, `apply_additive`.
- **Players**: `player_create` (skeleton, ≤8 layers, curve layout), `player_set_layer` (override/additive, weight, mask), `apply_commands` (batched play and param commands), `player_get_slots` (readback), `evaluate_range` (RANGE frame packet: concatenated output poses with per-player offsets, root motion, curves, capped per-player events with overflow signalled as `max + 1`).
- Layer slots: up to 4 clips per layer, crossfading (linear/smooth/cut) or blended by host-set weights (1D/2D blend spaces are host logic setting slot weights). Sync groups follow the highest-weight slot by markers, else by normalized time.

### 5.2 `ages_retarget` (21 functions)

- **Assets**: skeleton, clip, rig, retargeter.
- **Cook**: `rig_cook(skeleton, ages_rig_desc)`: goals, chains, ordered solver stack (FULL_BODY, LIMB, POLE, BODY_MOVER, SET_TRANSFORM, STRETCH_LIMB), retarget root, excluded bones. `retargeter_cook(ages_retargeter_desc)`: rig ids, retarget poses per side, chain map, op stack (20 kinds, each with a settings struct mirroring 5.9 field for field in `ages_retarget_defs.h`; null settings take the defaults).
- **Settings** (ANY): `settings_default(kind, out)`: the 5.9 defaults of a solver (`AGES_RETARGET_SETTINGS_SOLVER | AGES_IK_SOLVER_*`) or op (`AGES_RETARGET_SETTINGS_OP | AGES_RETARGET_OP_*`) settings struct, in host units. API 1.1.
- **Queries**: `rig_find`, `rig_name`, `rig_counts`.
- **Tools** (MAIN, editor): `rig_auto_create` (template characterization → a rig blob), `chain_auto_map` (exact/fuzzy), `pose_auto_align` (chain-to-chain, local axes, global axes; snap to ground), `bake_clip` (whole clip offline → a clip blob for the target skeleton).
- **IK instances**: `ik_create(rig)`, `ik_set_solver` (runtime settings swap), `ik_solve_range` (poses in/out, goals per instance with space and alphas, optional `world_from_model`).
- **Retarget instances**: `retarget_create(retargeter, lod)`, `retarget_set_param` (op enable/alpha, LOD, source scale), `retarget_run_range` (source MODEL poses + curves, optional target base poses, target poses + curves out; `RESET` flag clears op history).

### 5.3 `ages_motion` (23 functions, API major 2)

- **Assets**: skeleton, clip, schema, database. **Cook**: `schema_cook(skeleton, desc)`, `database_cook(desc)` (parallel; both descs are `ages_motion_defs.h` structs passed as `const void*`), `database_info`. **Settings**: `settings_default(kind, out)` for the six `AGES_MOTION_SETTINGS_*` structs.
- The instance descs below keep handles, bones and layouts; their 5.9 settings are separate structs in `ages_motion_defs.h` behind `settings` pointers (`ages_inertializer_settings`, `ages_mm_character_settings`, `ages_orientation_warp_settings`, `ages_stride_warp_settings`), null = defaults. API major 2; major 1 had these fields inline. **Helper**: `trajectory_predict` (critically damped springs; our own).
- **Inertializers**: create (method inertialize/dead-blend, defaults, blend profile, filtered bones, curve layout, dead-blend tuning), `inertialize_request` (MAIN batch; shortest duration wins per frame), `inertialize_range` (new target pose in, inertialized pose out; the library keeps the previous two output poses).
- **MM characters**: create (skeleton, databases, blend time, max active blends, pose-jump window, reselect history, throttle, play-rate range, inertial-blend flag, curve layout), `mm_set_databases`, `mm_debug_candidates` (READ: last search's best candidates with per-channel costs), `mm_update_range` (inputs: `world_from_model`, world trajectory, flags force/interrupt/no-search/reset, play-rate multiplier, tag filter; outputs: pose, root motion, curves, result, events).
- **Warpers**: create, `warp_range` (input: unwarped root-motion delta, the clip and its time window this frame, targets by name; output: warped delta). Windows and per-window settings come from the clip's `AGES_CLIP_EVENT_WARP` events.
- **Pose warpers**: create (orientation: spine bones, IK feet, interp speeds, limits; stride: legs, pelvis, clamp), `pose_warp_range` (locomotion velocity, root-motion velocity, manual angle/scale, floor normal, weight).

### 5.4 Frame pattern

Per frame, per library: MAIN batch inputs (`apply_commands`, `inertialize_request`, …) → N × RANGE over characters (host jobs) → host reads outputs. **Within one frame across libraries** the host chains jobs. Unity Mode B: `anim.evaluate_range` → `retarget.retarget_run_range` → `retarget.ik_solve_range` → `motion.pose_warp_range` → `motion.inertialize_range` → write transforms. Poses stay in one set of `NativeArray`s throughout.

---

## 6. Threading

- Libraries own no threads (ARCHITECTURE §4). RANGE entries are job-safe over disjoint `[begin, end)`, read shared assets only, and write only item i's slices of the caller's arrays.
- **No allocation on RANGE paths.** At `init`, each library allocates per-worker scratch arenas (`worker_count()` × size). The size grows on MAIN when a larger skeleton, rig or database is registered. RANGE uses `scratch[worker_index]`. `mem_alloc(AGES_MEM_TEMP)` is allowed by the contract but avoided.
- Offline cook/bake uses host `parallel_for` when present (clips per entry, database poses per block, bake frames per block), else runs serially.
- Determinism: dmath trig, fixed iteration order (instances by handle id, assets by id), no fast-math, `-ffp-contract=off`. ACL decode and the SSE2 SoA kernels are deterministic under the same compiler. `AGES_CAP_DETERMINISTIC` is set per library **only after** the Linux/Windows state-blob comparison test passes (§10.2).

---

## 7. Hot-swap and state

Swap sequence (ARCHITECTURE §3): new image init → host re-registers every asset blob under the same ids (step 4) → `state_load` of the old library's `state_save` blob → handles stay valid.

| Library | Chunk | Saved per instance |
|---|---|---|
| anim | `APLR` (required) | handle id, desc copy (skeleton id, layers, curve layout, user data), per-layer mode/weight/mask, per-slot clip id, time, rate, weight, target weight, blend timers, sync group, previous root-motion sample time |
| retarget | `RIKI` (required) | handle id, rig id, solver setting overrides |
| retarget | `RRTI` (required) | handle id, retargeter id, LOD, param overrides, op runtime state: speed-planting springs and plant points, floor-constraint filters, one-euro filter states, root-motion generator offsets, previous source pose (for velocities) |
| motion | `MINR` (required) | handle id, desc copy, previous two output poses + dt, active blend: per-bone diffs/speeds, durations, elapsed, method state (dead-blend extrapolation velocities and half-lives), queued requests |
| motion | `MMMC` (required) | handle id, desc copy, database ids, blend-stack entries (clip id, time, rate, weight, blend elapsed, mirrored), pose/trajectory history ring, reselect history, throttle timer, current database/pose index |
| motion | `MWRP`, `MPWP` (required) | warp windows (state, start transform, cached target, accumulated rotation), pose-warper interpolation states |

- **Caches are never saved.** Resolved chains, PBIK bodies, KD-tree query scratch and the like are rebuilt on load from the re-registered assets.
- **Blob versions across a swap.** A library build lists the blob versions it accepts. If the new build no longer accepts a registered blob, `asset_register` fails with `AGES_ERR_VERSION` and the loader rolls the swap back. The Unity editor then re-cooks the affected assets in the background and retries.
- **Schema migration** is per chunk (`state_schema_min`). Version 1 has no history to migrate.
- Round-trip tests: save → load into a fresh context → save again must be byte-identical, and the next frame's output must equal the unswapped run bit for bit (§10.2).

---

## 8. Axis and unit rules for ported code (enforced)

UE assumes Z-up, X-forward, Y-right, left-handed, centimetres. Unity is Y-up, Z-forward, X-right, left-handed, metres. Godot is Y-up, −Z-forward, right-handed, metres. The libraries must be correct for all three.

1. **Every axis use goes through `ages::anim::Space`** (built from `host->space` at init): `up()`, `forward()`, `right()`, `vertical(v) = dot(v, up)`, `horizontal(v) = v − up·dot(v, up)`, `yaw_about_up(q)`, `make_frame(forward, up)`. UE's `FVector::UpVector`, `.Z` as height, `FVector(h, h, 1)` scale tricks, `StripXY`/`StripZ`, `EAxis::Z` rotation axes and `FRotator` yaw all map onto these.
2. **Bone-local axes stay as data.** Joint limits, hinge axes, twist axes and preferred angles refer to the bone's own frame, which comes from the skeleton, not from UE. The only Euler convention kept is UE's (Pitch about Y, Yaw about Z, Roll about X) on bone-local axes, in one helper.
3. **Units:** each cm literal becomes `units.cm(x)` = `x · 0.01 / meters_per_unit` (computed once per context). Angles are radians in the ABI. Degree literals in ported code become `deg(x)`.
4. **Handedness:** quaternion and cross-product maths is handedness-agnostic. Code that derives a third axis uses `space.right()`, never `cross(up, forward)`.
5. **Grep gate:** `scripts/check_anim_axes.sh` (We own it; it runs in `test_native.sh`) fails on any line in `native/systems/{retarget,motion}/epic/**` or `native/epic/anim/**` that reads `.x`/`.y`/`.z` components or uses a literal axis vector, unless the line carries `// AGES-AXIS-OK: <reason>`. Component access belongs in animcore maths helpers (our code, outside `epic/`).
6. **Space-invariance test** (a ctest per system, `tests/space_invariance.cpp`, linking the system's objects directly): the same retarget, IK, inertialization, MM and warp cases run in three host spaces (UE-like Z-up LH cm; Unity-like Y-up LH m; Godot-like Y-up RH m). Inputs are mapped by the basis change and scale, and outputs mapped back must agree within 1e-4 relative. This catches any assumption the grep misses.

Measured Z-up density in the 5.9 files to port (assumption sites per file): RootMotionModifier 20, FloorConstraintOp 17, SkewWarp 16, OrientationWarping 16, FootPlacement 16 (later), PelvisMotionOp 10, StrideWarpingOp 9, PoseSearchTrajectoryLibrary 9 (skipped), plus scattered sites in SpeedPlanting, ScaleGoals, RootMotionGenerator and the pose-search channels.

---

## 9. Unity binding

Packages: `com.twest.ages.anim`, `com.twest.ages.retarget` and `com.twest.ages.motion`, with namespaces `Ages.Anim`, `Ages.Retarget` and `Ages.Motion`. Each depends on `com.twest.ages`; retarget and motion also depend on anim (for the shared authoring assets and importer). Generated code goes in `Runtime/Generated/*.g.cs`. Menus live under `Tools/AGES/Animation Core/…`. Retarget and motion load EULA-covered binaries, so they carry the §1a package notices and `LICENSE-UnrealEngine-EULA.md`. The C# binding code is ours and is published as source (EULA §4). No C# is ported, so there are no `EpicDerived/` folders.

### 9.1 Spike 0 (first task )

Measure, for 100, 300 and 1000 characters × 65 bones in a player build (IL2CPP, Linux):
- (a) Mode A per-character: an `AnimationScriptPlayable` whose Burst `IAnimationJob.ProcessAnimation` reads the stream into a scratch `ages_transform[]`, calls `motion.inertialize_range(i, i+1)` through a `SharedStatic` function pointer, and writes the result back.
- (b) Mode A batched: the Animator writes transforms, then one `IJobParallelForTransform` gathers LOCAL poses, a batch `IJobParallelFor` calls the RANGE entry, and a second transform job writes back (LateUpdate, before rendering).
- (c) Mode B: native players → transforms.

Report ms per frame (main + workers) and pick (a) or (b) per feature: inertialization needs to run inside the graph only if user IK must run after it. **Decision rule:** if (a) costs < 2 µs per character over (b), use (a); otherwise (b).

### 9.2 Authoring assets (ScriptableObjects; cooked bytes stored in the asset)

| Asset | Holds | Cooked by |
|---|---|---|
| `AgesSkeleton` | bone names, parents, ref pose; source (prefab + root, or Avatar) | `skeleton_cook` |
| `AgesClip` | source `AnimationClip`, skeleton, sample rate, compression, max error, root-motion mode/bone, events (from `AnimationEvent`s + our window markup: sync, warp, MM block/exclude/cost, contact) | `clip_cook` |
| `AgesBoneMask` | from an `AvatarMask` or per-bone weights | `mask_cook` |
| `AgesRig` | goals, chains, solver stack (`[SerializeReference]` settings classes per solver kind) | `rig_cook` |
| `AgesRetargeter` | source/target rigs, retarget poses, chain map, op stack (`[SerializeReference]` per op kind) | `retargeter_cook` |
| `AgesMotionSchema`, `AgesMotionDatabase` | channels; entries (clips, ranges, mirror, flags, tags), search settings, biases | `schema_cook`, `database_cook` |

Cooking runs on save/import through a small native editor host (the same loaded libraries). A cook failure shows the logged reason in the inspector. Assets are registered lazily by the runtime world (id from GUID) and pinned in persistent `NativeArray`s (`AGES_ASSET_REG_RETAIN`).

### 9.3 Components

- `AgesAnimationWorld` (one per scene): owns the system handles, the asset registry and per-frame batching. It schedules the job chain of §5.4 in a PlayerLoop phase after `PreLateUpdate.DirectorUpdateAnimationEnd` (Mode A b) or in its own phase before it (Mode B), and drains events to C# after the jobs complete.
- `AgesAnimator` (Mode B): skeleton + clips; C# API `Play(clip, layer, blendTime, …)`, `SetSlotWeight`, `SetLayer`; root motion to `CharacterController`/`Rigidbody`/transform.
- `AgesInertialization` (Mode A, **M2**): sits on a Mecanim `Animator`. API `Request(duration, space)`. Includes a `StateMachineBehaviour` (`AgesInertializeOnEnter`) so a zero-duration Animator transition plus a request replaces crossfades without code.
- `AgesRetargetRuntime`: copies a source `Animator`'s pose each frame onto a different skeleton through a retargeter (5.9's "retarget pose from mesh" role).
- `AgesIK`: rig + goals bound to `Transform`s or code. Optional ground probes through `RaycastCommand` for foot goals.
- `AgesMotionMatcher`: databases, trajectory from `trajectory_predict` fed by the character's input velocity and facing (or user-supplied), MM output to transforms, root motion to the controller, debugger hooks.
- `AgesMotionWarping`: `SetTarget(name, Transform|pose)`; consumes root motion from `AgesAnimator`/`AgesMotionMatcher`, or from `OnAnimatorMove` in Mode A.
- `AgesPoseWarping`: orientation + stride warping inputs from the controller velocity.

### 9.4 Editor tools

- Skeleton/clip import (§9.5); batch "Cook all" and "Validate all".
- **Rig editor**: UI Toolkit inspector with chain/goal tables, solver stack list, SceneView gizmos (chains coloured, goals as handles), "Auto-create from template", "Create from Humanoid Avatar".
- **Retarget window**: side-by-side preview (`PreviewRenderUtility`), chain-map table with auto-map, retarget-pose editing (bone rotate handles, auto-align, snap to ground), op stack with per-op settings, scrubbing a source clip, **bake to `AnimationClip`** (writes curves via `AnimationUtility.SetEditorCurve`) or to `AgesClip`, batch bake.
- **Motion database window**: entries, build progress, stats (`database_info`), pose browser.
- **MM debugger**: live candidate table (`mm_debug_candidates`) with per-channel costs, trajectory and query gizmos, selected clip and time, history.
- **Inertialization debugger** (optional): per-bone diff decay plots.

### 9.5 Import pipeline (Unity Avatars and AnimationClips)

1. **Skeleton**: from a model prefab. Take the `SkinnedMeshRenderer.rootBone` (or the Avatar root) hierarchy, collect the Transforms in pre-order (so `parents[i] < i`), and read names and the reference pose. For Humanoid Avatars, read `avatar.humanDescription.skeleton` (the T-pose `SkeletonBone` TRS); for Generic, read the prefab's bind pose. MODEL space is the Animator's GameObject. `ages_space` for Unity is up (0,1,0), forward (0,0,1), right (1,0,0), left-handed, 1 m per unit.
2. **Clips**: bake by evaluation, so Generic and Humanoid (muscle) clips go through one path. In the editor, instantiate the model hidden, build a `PlayableGraph` with an `AnimationClipPlayable` on its `Animator`, and step `graph.Evaluate(dt)` at the chosen rate (default: the clip's frame rate). Read LOCAL TRS per skeleton bone into `frames`.
   - Root motion: with `applyRootMotion`, accumulate `Animator.deltaPosition/deltaRotation` per step into a synthetic root-bone track and set `AGES_ROOT_MOTION_EXTRACT`. This uses Unity's own root definition for Humanoid (body-centre projection) and the chosen root node for Generic.
   - Curves: Generic float curves bound to the Animator (`AnimationUtility.GetCurveBindings`), sampled per step.
   - Events: `AnimationEvent` → `AGES_CLIP_EVENT_MARKER` (name id of `functionName`), plus our window markup stored on the `AgesClip`.
3. **Avatar → chain mapping seed**: for Humanoid Avatars, `HumanBodyBones` gives exact bones for the standard chain set (Root, Pelvis, Spine, Neck, Head, Left/Right Clavicle, Arm, Hand, Leg, Foot, the fingers). "Create rig from Humanoid Avatar" fills chains and goals without heuristics. Non-humanoid or unknown skeletons use `rig_auto_create`.
4. **Bake back**: retarget bake writes an `AnimationClip` on the target hierarchy (`SetEditorCurve` on `localPosition`/`localRotation`), so the result works with plain Mecanim and no runtime cost.

### 9.6 Test sample (`Assets/AgesSamples/Animation`, with the validator in its `Editor/` folder)

The content is **our own procedural data**, so nothing third-party ships:
- "Rig A": 34 bones, Y-up, T-pose, short legs.
- "Rig B": 52 bones, A-pose, twist bones, different names, 1.3× taller.
- Both rigs are built in code as prefabs with simple capsule meshes. Synthetic locomotion clips (idle; four speeds; start; stop; speed changes between walk, jog and run; 45°/90°/180° turns at walk and jog; 180° pivots) come from a parametric gait generator in the sample's editor script.
- Users can drop in any Humanoid character of their own.

Scenes:
1. **Inertialization**: Mecanim with zero-time transitions + `AgesInertialization` vs. crossfade, side by side.
2. **Retarget**: live and baked A→B, with FBIK foot plant on uneven ground.
3. **Motion matching**: joystick-driven Rig A with the MM debugger.
4. **Warping**: vault/step-up warp to a target, plus orientation warping while strafing.
5. **Crowd**: 300 Mode B characters, with the profiler marker panel.

The batch-mode validator (`<Unity> -batchmode -projectPath . -executeMethod Ages.Anim.EditorTests.AnimValidation.Run`, no `-quit`) logs one `AGES-PASS`/`AGES-FAIL` line per check, including the editor audit. With `AGES_ANIM_VIDEOS=1` it then renders the review videos' frames (`AGES_VIDEO_SCENES` picks scenes) into `native/build/video_frames/`.

---

## 10. Tests

### 10.1 Native (ctest, per system; plus `ages_host_cli` scenarios)

- anim: raw round trip exact; ACL error ≤ `max_error` at shell distance; local↔model identity; blend/additive vs reference maths; root-motion extraction over loops; event crossing (forward, backward, loop wrap, jumps); players' crossfade weights sum to 1; sync by markers.
- retarget: identity retarget (same rig both sides → same pose within 1e-5); uniform-scale retarget; PBIK reaches reachable goals within 1 mm (20 iterations); limb solver reach and hinge plane; chain auto-map golden pairs; auto-characterize scores for each template's own hierarchy ≥ 0.9.
- motion: `CalcInertialFloat` and dead-blend decay against values computed from the 5.9 formulas; inertialization converges to the target by `duration`; KD-tree and VP-tree return the brute-force best pose on 1k random queries; PCA reconstruction error bound; search is deterministic; skew warp lands on the target at window end within 1e-3 units.
- All: state save → load → save byte-identical; continue-after-swap bit-identical to no swap (`ages_host_cli swaptest <sys>` through `native/hosts/cli/scenarios_<sys>.c`, which `scripts/test_native.sh` runs automatically; the CLI host's space is right-handed Z-up on purpose); `space_invariance` ctest (§8); blob fuzz smoke (truncate, bit flips, huge counts) never crashes and returns `AGES_ERR_CORRUPT_DATA`; `readelf -d` NEEDED is libc/libm only; `scripts/check_anim_axes.sh`.

### 10.2 Cross-OS

When Windows is available, run the same scenarios on the MinGW build and compare state blobs (needed before setting `AGES_CAP_DETERMINISTIC`).

---

## 11. Licence, names and records

### 11.1 Folders

Derived code lives only in `native/systems/retarget/epic/` (including `epic/include/ages/epic/ages_retarget_defs.h`), `native/systems/motion/epic/` (including `ages_motion_defs.h`) and `native/epic/anim/`. Each file starts with the §1a header (5.9.0, commit `3eff67728f3af055923319b71972e86b39cc77bd`, original path(s)) above Epic's untouched notice. animcore, `src/`, the ABI headers, the C# and the tools are ours. No MIT or other licence goes on derived files. No GPL/LGPL anywhere.

### 11.2 SOURCES.md

Each track appends its ported files (UE path, version, tag and commit, what changed) and its third-party code (ACL 2.1.0, RTM; MIT).

### 11.3 Names

- No Epic product names in package, namespace, class, file or UI names. "IK Rig", "IK Retargeter", "Control Rig", "MetaHuman", "Pose Search" and "Unreal" become: rig, retargeter, motion matching. Also avoid other vendors' brands (Final IK, PuppetMaster) and RigLogic, Mutable, Mass, Mover. Op and solver names are generic terms (FK chains, IK chains, pelvis motion, full-body IK, limb solver, speed planting, stride warping, motion warping).
- **Characterizer templates** get neutral ids: UE5 mannequin → `humanoid_a`, UE4 mannequin → `humanoid_a_legacy`, the game-specific "FN*" rigs → `humanoid_b_*`. 5.9 has no face-ready template, so there is no `humanoid_a_face`. Third-party conventions (Mixamo, CC4, Daz3D, Rokoko, Rigify, …) keep descriptive labels ("Mixamo-style naming"), which is plain compatibility wording.

---

## 13. Third-party

| Lib | Licence | Use | Check |
|---|---|---|---|
| ACL v2.1.0 (nfrechette/acl) | MIT | clip compression/decompression, in animcore | header-only; verify no libstdc++ symbols after link (`nm -u`), `-fno-exceptions` clean; vendored with LICENSE |
| RTM (the release ACL 2.1.0 pins) | MIT | ACL's maths | same |
| nanoflann, Eigen, ozz | — | **not used** at runtime | (Eigen/ozz allowed only in an offline test oracle, never linked into a library) |

---

## 14. Risks and open questions

1. **Z-up/cm rewrite volume** (over 110 counted sites in the ported set, plus scattered ones). Mitigations: the grep gate, the space-invariance test, and porting each op with its own test. This is the biggest correctness risk.
2. **PBIK unit assumptions** (mass from cm bone lengths, `GLOBAL_UNITS` 100). These must be scaled consistently, or convergence changes with units. The space-invariance test covers it.
3. **Managed↔native hop per character in Mode A** (spike 0). The fallback is the batched TransformAccess path, at the cost of running after Mecanim's own IK pass.
4. **ACL and libstdc++.** ACL's headers may reference `std::` functions that need libstdc++ at link time. If so, add small shims or patch the vendored copy (MIT allows it), and record the change in SOURCES.
5. **Motion data.** No commercially usable mocap ships. The sample uses procedural clips; real projects must source their own data. orangeduck's CC BY-NC-ND data is never used.
6. **Patents.** Earlier research lists application US 2007/0013699 A1, "Smooth transitions between animations", whose claims must be checked before shipping inertialization and dead blending. It also asks for a USPTO search for Microsoft (inertialization) and Ubisoft (motion matching, learned motion matching) filings. The DreamWorks patents it lists concern ML deformers, not this work. A web search is not clearance; a legal review is still needed.
7. **Unity's announced new animation system** (no version committed). Mode A targets Playables/Mecanim. The native core is engine-neutral, so a new binding is a C# job only.
8. **Epic template names** in characterizer data: renamed per §11.3; the neutral ids still need confirming.
9. **Header location.** The binding generator maps `native/include/ages/` to the core package, so the three system APIs live in `native/systems/<sys>/include/ages/` (the ARCHITECTURE §1 layout, as `sobj`/`hsm` do). Only the shared `ages_anim_types.h` stays in `native/include/ages/`, and it binds into `com.twest.ages` (namespace `Ages`).
10. **ARCHITECTURE §8 corrections** for the architect: the inertialization path (Engine runtime, not AnimGraphRuntime) and "own thin anim core" instead of "on ozz".
11. **Dependency on the first system.** The work needs `ages_core`, CMake and `ages_host_cli`  and the binding core and `gen_bindings.py` .

---

## 16. Status as built

Built as designed above, with these known gaps:

- **Unity rig "Auto-create from template" button is missing.** The native `rig_auto_create` works (23 templates); the rig editor offers only "Create from Humanoid Avatar" so far.
- **Animation jobs run as one batch in Unity** (`AgesRange.Workers = 1`). The loader's default `worker_count()` is 1 and `AgesHost` sets no worker count, so per-worker scratch is sized for one worker. Wanted (core change): a `worker_count` field in `ages_loader_config` that `AgesHost` fills from `JobsUtility.ThreadIndexCount`.
- **AgesIK foot probes** (optional ground probes) are not done.
- **Windows binaries** are built and inspected, not run.
- **Public header provenance**. The settings structs that mirrored 5.9 field for field moved from `ages_retarget.h` and `ages_motion.h` into the derived `ages_retarget_defs.h` and `ages_motion_defs.h` under each system's `epic/include` (section 1 table, `docs/SOURCES.md`).
- **Motion matching with root motion.** The matcher builds its trajectory history from a simulated controller that follows the input, not from the character's own positions, as UE's history comes from the capsule. A history of the character's own positions handed the search the speed of the clip it was already playing and locked the gait (a jog sped up to x1.15 never became a run). With that fix and speed-change and pivot clips in the sample library, the validator's +1 s trajectory error over 50 characters is 0.108 m mean (target 0.25 m, before 0.447 m): walk 0.03, run 0.09, walk at 90 degrees 0.23, jog reversal 0.15, stop 0.02. The target is our own; UE 5.9 drives the capsule by its movement component, not by root motion, so it has no equivalent figure.

