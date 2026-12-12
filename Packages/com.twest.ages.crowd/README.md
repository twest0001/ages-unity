# AGES Crowd

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Draw lanes in the Scene view, cook them into a graph, and let a crowd walk it.

**Status:** built and tested on Linux (native tests and the Unity validator); the Windows library is cross-built (Windows status: `docs/STATUS.md`). Known gaps: `docs/STATUS.md`.

## Quick start

1. `Tools > AGES > Crowd > Create Sample Scene`, or by hand:
2. Create a Lane Profile asset (`Create > AGES > Crowd > Lane Profile`).
3. `GameObject > AGES > Crowd > Lane Graph`, add Lane Shape children, assign the profile, edit points with the Lane Shape tool.
4. The Lane Graph Builder bakes when the scene is saved and its lanes changed (**Bake On Save**); **Cook** bakes now.
5. `GameObject > AGES > Crowd > Crowd World`, assign the cooked graph and a Crowd Agent Type, add a Crowd Spawner and a Crowd Presenter, put a Crowd Viewer on the camera.
6. Press Play.

Bindings in `Runtime/Generated/` come from `scripts/gen_bindings.py`; run it before opening the project.

## Presets

Presets add a ready-made, editable setup to the open scene in one click, as one Undo step. Open them from **GameObject > AGES > Crowd**, the **Presets** dropdown with **Add to scene** on this system's row in the AGES Hub. Generated assets go to the AGES generated-files folder (`Crowd`, see Project Settings > AGES).

| Preset | Crowd |
|---|---|
| Quiet Street | A straight 80 m pavement, about 40 people. |
| City Block Loop | A closed loop round a block, about 160 people. |
| Busy Crossing | The block as a loop of three streets, 250 people and a traffic light at the crossing. |

Each builds the lane graph, the crowd world and the spawner; press Play to watch them walk.


## Limits of this version

- The presenter shows one set of visuals per world, not one per agent type.
- Polygon intersections and path finding are not available.
- Walkers stopped at a closed lane's end share one stop point: waiting slots are not built.
