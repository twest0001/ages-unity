# AGES Gameplay (`com.twest.ages.gplay`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

World conditions, targeting, smart object interactions and property copy batches.
Design: `docs/systems/gplay/DESIGN.md`.

- `Runtime/GameplaySystem.cs`: loads the library; registers the dictionary and assets again on a hot swap.
- `Runtime/AgesGameplayWorld.cs`: advances targeting, answers jobs with PhysX queries, raises commands.
- `Runtime/AgesGameplayWorld.Interactions.cs`: sessions, behaviors and condition states.
- `Runtime/AgesTargetable.cs`: entity ids and tags for GameObjects.
- `Runtime/EpicDerived/`: asset types and cookers (Unreal Engine EULA only).
- `Tools > AGES > Gameplay > Validate`: registers one asset of each kind.

Status: built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). Not built: tag dictionary cooking, condition state components, behavior assets, the glue to `com.twest.ages.smartobjects` and `com.twest.ages.hsm`, debuggers, command batching for the physics jobs, a sample scene and a Unity test assembly. Known gaps: `docs/STATUS.md`.
