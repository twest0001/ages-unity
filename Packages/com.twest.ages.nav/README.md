# AGES Navigation

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

**State: built and run, cook is a stub.** Recast, Detour and DetourCrowd 1.6.0 are vendored unmodified
(`native/third_party/recastnavigation/`, with their licence). Tiled builds, path, point and ray queries, wall edges,
off-mesh links and Detour crowd steering (with the avoidance profiles) work. **`world_cook` and loading
cooked tiles are still stubs**, so `NavData` cooking does not work yet; runtime `NavSurface.Bake()` does. Native
tests: 16 of 17 pass under release and under ASan and UBSan; `contract_world` runs its world and query
sections and skips the cook section, so ctest reports it as skipped (exit code 77). The Linux and Windows
libraries are installed in `Plugins/`; the Windows one is never loaded on Windows. Unity: the last batch run passed the validator (binding layouts, bake, arrive, avoid, editor windows, audit) and
three managed EditMode tests. The Navigation sample (import it from the Hub, then **Tools > AGES > Navigation > Create Sample Scene**) is the yard demo; its checks (`Assets/AgesSamples/Nav` in the repository: agents stay on the mesh and outside
walls, paths cross the dividing wall, also with a gap closed by an obstacle) passed when the system was first built and
were not rerun for this release. Known gaps: corridor widths are
a stand-in, invoker tile removal, link connection to the mesh, a debug snapshot, no PlayMode tests.

## Licence

| What | Licence |
|---|---|
| C# binding and glue in this package | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| The `ages_nav` native library, which contains code from `epic/` folders | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |

## Runtime

- `NavWorld`: one native world. Ticks its agents: states in, a Burst job over the agents, desired velocities and events out.
- `NavAgent`: asks for a path (`MoveTo`) and moves by `applyMode`, or just exposes `DesiredVelocity`.
- `NavSurface`: bakes the meshes under it into the world; `NavData` holds a cooked bake.
- `NavArea`, `NavObstacle`: area volumes used by the next bake. `NavLink`: off-mesh link. `NavInvoker`: keeps tiles
  built around a transform.
- Assets: `NavAgentType`, `NavAreaTable`, `NavQueryFilter`, `NavAvoidanceProfile`, `NavData`.
