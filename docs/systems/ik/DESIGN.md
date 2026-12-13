# IK: design (ages_ik)

> **Status:** see [`docs/STATUS.md`](../../STATUS.md) for what is built, tested and still missing.

Awesome Game Engine Systems (AGES), system **ik**: character IK. Contract: `native/systems/ik/include/ages/ages_ik.h` (public, MIT). Derived code: `native/systems/ik/epic/soft_ik.hpp` and the shared `native/epic/anim/two_bone_ik.hpp` (Unreal Engine 5.9.0, tag `5.9.0-release`, commit `3eff67728f3af055923319b71972e86b39cc77bd`, local source tree).

## 1. Decisions

1. **One native library, `ages_ik`, plain C ABI**, prefix `ages_ikx_*` so it never clashes with the `ages_ik_*` assets of `ages_retarget`. C# namespace `Ages.IK`.
2. **It works on model-space pose arrays** (`ages_transform`), not on engine objects. The host reads bones, converts to the character's model space, calls `solve_range`, converts back. The same library therefore serves Unity's Mecanim humanoid, retargeted skeletons and the physanim output.
3. **A character is built once** from a descriptor: parents, reference pose, limbs, hands (with 15 finger joints), feet, aims, full-body bones. The library derives lengths, hints, hand frames, finger curl axes and ankle heights from the reference pose.
4. **Goals are per frame**: limb, grip, foot, aim, full body. Solve order inside one character: foot placement (pelvis, legs), full body, limbs, grips, aims.
5. **RANGE job-safe**: each character owns its state (smoothed pelvis and foot offsets, finger curl), characters solve in parallel, serial and threaded results are bit-identical.
6. **Hot swap**: the state chunk carries the descriptor, the reference pose, the parameters and the smoothed state.
7. **Space**: the host declares axes and handedness; tests run in z-up cm LH, y-up LH m and y-up RH m.

## 2. Solvers

- **Two-bone** (UE TwoBoneIK): analytic, soft IK (UE SoftIK), stretch with a maximum and a start ratio, pole or the animated middle joint as the bend plane.
- **Grip**: the grasp point is where a thin bar lies across the palm, a little before the knuckle line (0.68 of the wrist-to-knuckle length), and it lands at `centre + contact * radius` on a cylinder given by axis and radius. The thumb direction picks the wrap sign so the wrap is continuous while the wheel turns (`AGES_IKX_GF_FLIP_WRAP` wraps the other way; `AGES_IKX_GF_OWN_ROLL` lets the caller own the hand's roll, and with curl 0 the fingers). Each finger joint is curled by bisection until its pad reaches the finger surface or the phalanx touches the tube, so nothing passes through a thin rim (a 1.35 cm car wheel rim is tested). The thumb is searched, not preset: a swing across the palm plus three flexions are chosen so its tip lands on the tube from the side opposite the palm, starting from last frame's answer. Optional curl smoothing.
- **Foot placement**: plant weight from the sole height between a plant and a lift height, ground offset with the ankle height, pelvis follows the lowest planted foot within a drop and raise limit, smoothed with half-lives, sole tilted to the ground normal up to a limit.
- **Full body**: position-based. Parent and sibling edges, mass by descendant count, effector pull, a pose-preserving pull, a pinned phase, a hinge-side fix, then positions are turned back into rotations. This is a compact own solver; the asset-driven UE PBIK stays in `ages_retarget`.
- **Aim**: spreads the turn over up to four bones by weights, with a maximum angle.

## 3. Unity

`AgesIkProfile` (IK Rig asset, optional) + `AgesIkCharacter` + `AgesGripPoint`. `AgesIkRunner` collects every character's goals on the main thread, reads and writes bones with transform jobs and calls `solve_range` from a Burst job, in `LateUpdate` at execution order 32000.

## 4. Left out

| Item | Why |
|---|---|
| UE Control Rig / IK Rig asset graphs | Already in `ages_retarget` (IK Rig, PBIK, limb and pole solvers). |
| Animation retargeting | `com.twest.ages.retarget`. |
| Hand pose libraries | Grips are solved from geometry; poses can be layered by animation. |
