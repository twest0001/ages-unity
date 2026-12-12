# Storm tools performance

Measured by the `StormShowcase` test in `Ages.Looks.Tests.Editor`. Set the environment variable `AGES_STORM_SHOTS` to an output folder and run the Edit Mode tests. The test writes screenshots and a `storm-performance.txt` report.

Scene: a small town (3 streets, 42 lit houses), volumetric clouds, height fog, a rain particle system, the storm looks and a flood plane. Camera 1920x1080, Vulkan, with a GPU wait after every frame.

GPU: AMD Radeon 8060S (integrated, roughly a mid-range PC GPU).

| Case | ms per frame (two runs) | fps |
| --- | --- | --- |
| Authored scene, no storm | 1.4 to 2.0 | 500+ |
| Peak storm (rain, dark look, clouds, 42 lit houses) | 1.7 to 3.2 | 300+ |
| Peak storm, looks off / on | 3.8 to 4.2 / 2.7 to 3.9 | 240+ |
| Hurricane eyewall | 7.7 to 11.4 | 87+ |
| Flood peak (water rising 1 m) | 6.8 to 9.3 | 107+ |

Timings vary from run to run because the machine is shared with other work.

The target is 60 fps (16.6 ms) at peak storm. Every case is well under it. The looks cost is within run-to-run noise: one global post-processing volume and a few property writes per frame.

How the cost is kept low:

- The gust and lightning schedule is built once from the seed. Each frame only evaluates a few curves.
- Rain is one pooled particle system that follows the camera. Hail and ice use the same system with different settings.
- House lights change only when a street changes state, and glow uses a property block. No materials are created per frame.
- Preview and Play mode share the same code path. Nothing runs when the director is not applying.
