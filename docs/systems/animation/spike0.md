# Animation spike 0: Mode A hop cost (DESIGN section 9.1)

Re-run with `scripts/run_anim_spike.sh`.

## Decision

**Use (b), the batched TransformAccess path, for every Mode A feature:
inertialization and dead blending, runtime retargeting and IK.**

The rule is "(a) if it costs under 2 µs per character over (b)". Counted as
total CPU (main + workers, measured with 0 job workers), (a) costs
**4.5 to 8.2 µs per character** over (b), so the rule picks (b).

The answer depends on how "cost" is read. Wall time per frame on this
32-thread machine (31 job workers) differs by only -0.1 to 0.4 µs per
character, which would pick (a). Total CPU is the figure used here: a game
spends those cores on other things, and target machines have fewer of them.

The gap is not the native call. It is the work inside the animation graph:

| per character, 0 workers | 100 | 300 | 1000 |
|---|---|---|---|
| (a) graph job read + write, no native call, over Mecanim only | 5.2 µs | 7.6 µs | 9.7 µs |
| (b) gather + scatter, no native call, over Mecanim only | 1.1 µs | 1.1 µs | 2.1 µs |
| native call including the stub's 65-bone work, (a) | 2.5 µs | 4.0 µs | 3.4 µs |
| the same work batched, (b) | 2.1 µs | 2.3 µs | 3.1 µs |

The hop itself is the difference of the last two rows: about 0.3 to 1.7 µs.

What (b) costs: the pose is post-processed after Mecanim's own evaluation,
including its built-in IK pass (`OnAnimatorIK`) and any rig that runs inside
the graph. It is written before `LateUpdate`, so scripts there see the result.
A feature that user IK inside the graph must run after would need (a); none of
the 1.0 features does, so no graph job is shipped.

## Method

- 65 bones per character (a root and eight chains of eight), one looping clip
  per character with different start times, `AlwaysAnimate`.
- Stub plugin `native/tests/anim_spike` behind the real plugin ABI. Its
  `process_range` does inertialization-like work (quaternion difference, angle
  falloff, vector offsets) on all 65 bones; `sample_range` stands in for clip
  decompression in Mode B. It is not the shipped inertializer.
- (a): `AnimationScriptPlayable` with a Burst `IAnimationJob` per character:
  stream to scratch array, `process_range(i, i+1)` through a `SharedStatic`
  function pointer, scratch array to stream. The run checks that the job really
  ran as Burst code.
- (b): in `LateUpdate`, a Burst `IJobParallelForTransform` gather, an
  `IJobParallelFor` calling `process_range` in batches of 8, and a scatter job.
- Mode B: no Animator; `sample_range`, `process_range`, scatter.
- Controls: each path without the native call, Mecanim alone, and an empty frame.
- Frame time is the median of 120 frames after 40 warm-up frames; the table
  keeps the best median of 3 rounds. vSync off, headless (`-batchmode
  -nographics`), release player.

Machine: AMD Ryzen AI MAX+ 395, 32 threads, shared with other work and near its
thermal limit during the run, so treat differences under about 10 % as noise
(the 1000-character, 0-worker row is the noisiest: Mecanim alone does not scale
linearly there). Unity 6000.7.0b11.

Two departures from DESIGN section 9.1:

- **Mono scripting backend, not IL2CPP.** The Linux IL2CPP module is not
  installed on this machine. All measured work is Burst or the C stub, so the
  backend only affects the small amount of per-frame C# that schedules jobs.
  Worth repeating once the module is installed.
- **Built in a scratch project** (`native/build/spike_project`) that holds only
  MIT code. Player builds of the main project are blocked until the Unreal
  Engine EULA is accepted, which this spike does not need.

## Results

Job workers 31 (wall ms per frame)

| characters | empty | Mecanim only | A, no native call | **A per character** | B, no native call | **B batched** | **Mode B** |
|---|---|---|---|---|---|---|---|
| 100 | 0.008 | 0.213 | 0.241 | 0.253 | 0.224 | 0.262 | 0.094 |
| 300 | 0.008 | 0.324 | 0.512 | 0.554 | 0.438 | 0.512 | 0.167 |
| 1000 | 0.008 | 0.892 | 1.657 | 1.872 | 1.272 | 1.463 | 0.390 |

| characters | A − B (µs per character) | A hop: A − A without call | B hop: B − B without call |
|---|---|---|---|
| 100 | -0.09 | 0.12 | 0.37 |
| 300 | 0.14 | 0.14 | 0.25 |
| 1000 | 0.41 | 0.22 | 0.19 |

Job workers 0 (all work on the main thread: total CPU ms per frame)

| characters | empty | Mecanim only | A, no native call | **A per character** | B, no native call | **B batched** | **Mode B** |
|---|---|---|---|---|---|---|---|
| 100 | 0.009 | 0.150 | 0.669 | 0.915 | 0.257 | 0.465 | 0.357 |
| 300 | 0.009 | 0.444 | 2.716 | 3.914 | 0.774 | 1.465 | 1.055 |
| 1000 | 0.009 | 5.585 | 15.327 | 18.746 | 7.656 | 10.742 | 3.932 |

| characters | A − B (µs per character) | A hop: A − A without call | B hop: B − B without call |
|---|---|---|---|
| 100 | 4.50 | 2.45 | 2.08 |
| 300 | 8.16 | 3.99 | 2.30 |
| 1000 | 8.00 | 3.42 | 3.09 |

## Found along the way

`JobsUtility.ThreadIndexCount` was 36 here, while the loader's default
`worker_count()` is 1. A native system sizes its per-worker scratch from that
count, so a parallel Burst job must not pass `JobsUtility.ThreadIndex` as the
worker index until the host reports the real count.
