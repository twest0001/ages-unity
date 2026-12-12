# Animation: editor tools (`com.twest.ages.anim`, `.retarget`, `.motion`)

*Follows `docs/EDITOR-UX.md`; built on `com.twest.ages.editor` (`Ages.EditorKit`). Source of truth for the data: `docs/systems/animation/DESIGN.md` §9. This file says what each tool looks like and in what order to build it.*

Menu roots: `Window/AGES/Animation Core/…`, `Tools/AGES/Animation Core/…`, `Assets/Create/AGES/Animation Core/…`, `Component/AGES/Animation/…`. Docs: `Packages/<pkg>/Documentation~/`.

## 1. Workflow

1. **Import**: select a model prefab or Humanoid Avatar → right-click `Create > AGES > Animation Core > Skeleton from Selection`; select clips → `Create > AGES > Animation Core > Clips from Selection` (one `AgesClip` per `AnimationClip`, skeleton auto-picked). Cooking runs on save.
2. **Rig**: `Create > AGES > Animation Core > Rig` (or "Create from Humanoid Avatar" / "Auto-create" in the rig inspector), adjust chains and goals with Scene handles.
3. **Retarget**: `Window/AGES/Animation Core/Retargeter`, drop a source and target rig, auto-map, fix the retarget pose, scrub, **Bake**.
4. **Motion matching**: schema + database assets, `Window/AGES/Animation Core/Motion Database` to build, then add `AgesMotionMatcher` to a character.
5. **Debug in Play mode**: `Window/AGES/Animation Core/Motion Matching Debugger`, `Inertialization Debugger`, Scene overlay.

## 2. Assets and inspectors

All inspectors derive `AgesInspector`, are `[CanEditMultipleObjects]` where fields allow, and show a `CookStatusView` row (blob size, hash, stale, last native cook error, **Cook**).

| Asset | Inspector layout | Preview pane |
|---|---|---|
| `AgesSkeleton` | Source (prefab + root, or Avatar) · bone tree (`TreeView`, search, bone count, ref-pose toggle) · cook row | skeleton in ref pose (`PreviewRenderUtility`), click a bone to select it in the tree |
| `AgesClip` | Source clip + skeleton · sample rate, compression, max error (`[AgesUnit("mm")]`) · root motion mode/bone · **window markup strip** (below) · events table · cook row with compressed size vs. raw | playable preview with timeline scrubber; root-motion path drawn on the ground |
| `AgesBoneMask` | from `AvatarMask` button · bone tree with weight sliders (0–1) and "apply to children" | skeleton coloured by weight |
| `AgesRig` | Chains table (name, start, end, goal; `MultiColumnListView`) · goals table · **solver stack** (`ManagedReferenceList` of `[SerializeReference]` solver settings) · buttons "Auto-create from template", "Create from Humanoid Avatar" | rig with chains coloured |
| `AgesRetargeter` | source/target rigs · "Open in Retargeter" (primary button) · op stack (`ManagedReferenceList`) · chain map summary (mapped/unmapped counts) | — |
| `AgesMotionSchema` | channels (`ManagedReferenceList`: position, velocity, heading, trajectory, pose, curve, phase…) with weights · sample rate · cost preview text | — |
| `AgesMotionDatabase` | entries (clip, range, mirror, flags, tags as `[AgesTag]`) with drag-and-drop of many `AgesClip`s · search settings · "Open in Motion Database" | — |

**Window markup strip** on `AgesClip` (the part users touch most):

```
┌ Window markup ──────────────────────────────────────────────── [+ Window ▾] ┐
│ 0s        0.5s        1.0s        1.5s        2.0s        2.5s              │  TimelineStrip (scrubs the preview)
│ ▓▓▓▓▓ sync L ▓▓▓▓▓      ▓▓▓▓▓ sync R ▓▓▓▓▓                                  │  ranges, one row per kind
│            ░░░░░░ warp: "VaultTarget" ░░░░░░                                │
│ ▼ footstep                ▼ footstep                                        │  AnimationEvents (read-only, from the clip)
├─────────────────────────────────────────────────────────────────────────────┤
│ Selected: warp "VaultTarget"  start 0.62 s  end 1.20 s  mode [Skew ▾] …     │  fields of the selected window
└─────────────────────────────────────────────────────────────────────────────┘
```
Drag window edges to resize, drag the body to move, Delete removes; every edit records Undo.

## 3. Windows

### 3.1 Retargeter (`Window/AGES/Animation Core/Retargeter`)

Opens on an `AgesRetargeter` (double-click the asset or the inspector button). Data: `retarget` tools `chain_auto_map`, `pose_auto_align`, `bake_clip`; runtime path for the preview.

```
┌ Retargeter: Villager→Giant  [● retarget gen 2]  [Source clip: Walk_F ▾] [▶][⏸] [?] ┐
├───────────────────────────────┬──────────────────────────────────────────────────────┤
│  SOURCE (Rig A)               │  TARGET (Rig B)                                      │  two PreviewRenderUtility views,
│      o                        │        o                                             │  shared orbit camera (link toggle)
│     /|\   ← chains coloured   │       /|\                                            │
│     / \                       │       / \                                            │
├───────────────────────────────┴──────────────────────────────────────────────────────┤
│ 0s ─────────●──────────────────────────────── 1.2s   TimelineStrip (scrub source clip) │
├──────────────────────────────────────────────────────────────────────────────────────┤
│ [Chain map] [Retarget pose] [Ops] [Bake]                                   tabs        │
│ Chain map:  source chain │ target chain ▾ │ FK mode │ IK goal │ status                 │
│             Spine        │ Spine          │ Rotate  │  —      │ ● mapped               │
│             LeftArm      │ (none) ▾       │         │         │ ▲ unmapped  [Auto-map] │
└──────────────────────────────────────────────────────────────────────────────────────┘
```
- **Retarget pose tab**: target bone rotate handles in the target view, "Auto-align: chain to chain / local axes / global axes", "Snap to ground", "Reset". Undo per drag.
- **Ops tab**: `ManagedReferenceList` of ops with enable toggles; edits re-run the preview immediately.
- **Bake tab**: output kind (`AnimationClip` on target hierarchy / `AgesClip`), clips list (drop many), output folder, **Bake** (background `Progress` task, cancellable); results listed with "Ping" buttons and the planted-foot error per clip.
- Issues: unmapped required chains, goals without solvers, retarget pose with a chain inverted, each with a fix.

### 3.2 Motion Database (`Window/AGES/Animation Core/Motion Database`)

```
┌ Motion Database: Locomotion  [● motion gen 1]                 [Build] [?]  ┐
├──────────────────────────────┬─────────────────────────────────────────────┤
│ Entries          [search]    │ Stats (database_info)                        │
│ ☑ Walk_F     0–1.2s  mirror  │   poses 48,120   channels 9   dims 63        │
│ ☑ Run_F      0–0.8s          │   PCA dims 24   KD-tree depth 17   12.4 MiB  │
│ ☐ Idle (blocked)             │ Build ███████████░░░ 72%  [Cancel]           │
│ + drop AgesClips here        ├─────────────────────────────────────────────┤
│                              │ Pose browser: [◀] pose 1,204 [▶]  clip Walk_F │
│                              │   preview of the pose + trajectory           │
└──────────────────────────────┴─────────────────────────────────────────────┘
```

### 3.3 Motion Matching Debugger (`Window/AGES/Animation Core/Motion Matching Debugger`, Play mode)

Target: `HandlePicker` over live `AgesMotionMatcher` characters, following the selection. Data: `mm_debug_candidates`, character state.

```
┌ Motion Matching  [Target: Hero ▾][Follow]  [⏸][⏭]           [● motion gen 1] [?] ┐
├────────────────────────────────────────────┬──────────────────────────────────────┤
│ Candidates (best 32)       [search]        │ Selected: Run_F @ 0.43 s  cost 1.82   │
│ rank clip      time  total  pose traj head │ History  ─▮▮▮──▮▮───▮ (last 5 s)      │
│  1   Run_F     0.43  1.82   0.9  0.7  0.2  │ PlotView: total cost, chosen vs best  │
│  2   Run_TurnL 0.10  2.05   1.1  0.6  0.3  │                                      │
│  …  (MultiColumnListView, sortable,        │ Channels: bar per channel cost        │
│      bars inside cells)                    │                                      │
├────────────────────────────────────────────┴──────────────────────────────────────┤
│ Log (LogView pinned to "motion")                                                   │
└───────────────────────────────────────────────────────────────────────────────────┘
```
Clicking a candidate draws its pose ghost and trajectory in the Scene view.

### 3.4 Inertialization Debugger (`Window/AGES/Animation Core/Inertialization Debugger`, optional)

Per-bone diff decay plot (`PlotView`, log Y), active request list with remaining time (`TimelineStrip` ranges), bone filter.

## 4. Scene view

- **Overlay "AGES Animation"** (`Overlay` on `SceneView`): toggles for skeleton, chains, goals, trajectory, MM query, warp targets; target dropdown.
- **Rig handles** (`EditorTool` "Rig Goals" active when an `AgesRig`/`AgesIK` is selected): goal position/rotation handles, chain lines in the chain colour, solver pins.
- **Gizmos**: `AgesMotionMatcher` desired vs. predicted trajectory (two colours, sample dots), `AgesMotionWarping` targets (axis cross + name), `AgesIK` goals.

## 5. Components (inspectors)

`AgesAnimationWorld` (stats: characters, job ms, Mode A/B, `NativeLibraryStatus` for anim/retarget/motion) · `AgesAnimator` (skeleton, clips list with drag-drop, layer/slot preview in Play mode) · `AgesInertialization` (duration default, live "active requests") · `AgesRetargetRuntime` (source Animator, retargeter, "Open in Retargeter") · `AgesIK` (goals table bound to Transforms, foot probes toggle) · `AgesMotionMatcher` (databases, trajectory source, "Open debugger") · `AgesMotionWarping` (targets table) · `AgesPoseWarping`.

## 6. Validation (with fixes)

| Check | Fix |
|---|---|
| `AgesClip` skeleton doesn't match the clip's bones | "Pick skeleton from clip's model" |
| Clip cooked with a stale skeleton hash | "Re-cook" |
| Rig chain start isn't an ancestor of its end | "Swap start and end" |
| Retargeter: required chain unmapped | "Auto-map" |
| Database entry clip uses another skeleton | "Remove entry" / "Retarget…" |
| Schema has zero total weight | "Reset weights" |
| Asset id collision (two GUIDs fold to one id) | "Regenerate id" |
