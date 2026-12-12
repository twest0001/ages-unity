# Navigation: editor and runtime guide

Not run yet: the native library has no build, so nothing below has been exercised.

## Set up a scene

1. `GameObject/AGES/Navigation/Nav World`, give it a `NavAgentType` (the inspector offers to create one).
2. `GameObject/AGES/Navigation/Nav Surface` on, or above, the level geometry. Pick render meshes or colliders.
3. Press **Bake** (surface inspector or `Window/AGES/Navigation/Navigation`, Bake). The tiles are saved to a
   `NavData` asset next to the scene and referenced by the world.
4. Add `NavAgent` to anything that should move and call `MoveTo`.

## Pieces

| Piece | Use |
|---|---|
| `NavArea`, `NavObstacle` | Box volumes that set the area (obstacle: not walkable) in the next bake. An obstacle with a surface set rebuilds tiles in Play Mode. |
| `NavLink` | Off-mesh link. Smart links pause the agent: handle `NavEvent`, then `FinishLink`. |
| `NavInvoker` | With `buildAroundInvokers` on the surface, tiles are built as it moves. Far tiles are not yet removed. |
| `NavAreaTable`, `NavQueryFilter` | Area names, costs and exclusions. |
| `NavAvoidanceProfile` | Avoidance tuning, per slot on the world. |

## Windows

- **Navigation**: agent types, area tables, bake, with validation and one-click fixes.
- **Nav Debugger**: live worlds and agents. Selecting an agent draws its path and desired velocity.
- Gizmos: navmesh tile triangles (while the world exists), links, volumes.

## Batch validator

`-executeMethod Ages.Nav.Editor.NavValidation.Run`

## Not done

Terrain collection, the stream and movement bridges, a navmesh convert tab, drawing the navmesh in Edit Mode
without a live world, a sample scene.
