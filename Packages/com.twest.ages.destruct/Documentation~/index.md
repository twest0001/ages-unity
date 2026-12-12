# AGES Destruction

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Nothing here has been run yet; this describes what the code is written to do.

## Make a collection

1. **Create > AGES > Destruction > Collection**.
2. Assign a **closed** source mesh (convex or not, with any number of submeshes) and a material that uses the
   `AGES/Destruction/Lit` shader (URP). **Materials** gives each source submesh its own material.
3. Edit the recipe. Steps run in order:
   - **Fracture**: Voronoi, Clustered, Radial, Brick, Planes or Slices. Empty targets means every leaf.
   - **Cluster**: groups the children of a node, so it breaks into groups first.
   - **Delete**, **Anchor**: edit nodes by index.
4. Press **Fracture** in the inspector.

Cut faces get their own **Interior Material**. Concave meshes (an L, a U, a shell with a cavity) are cut as they
are: a cut that leaves two separate pieces makes two pieces, and a cavity stays with the solid around it. A
concave piece collides as up to 8 convex parts cut from it (an L-shaped piece is two boxes, not one hull over its
corner); collections with only convex pieces cook to the same bytes as before.

**Settings > Preset** says what the collection is made of and fills in density, thresholds, spread, cracks and hit
points; anything set by hand below it wins:

| Preset | Density (kg/m³) | Thresholds (N·s) | Cracks first | Hit points |
|---|---|---|---|---|
| Wood | 600 | 3000 / 400 / 60 | no | yes |
| Glass | 2500 | 300 / 60 / 10 | at 35% | no |
| Brick | 1900 | 8000 / 1200 / 150 | no | yes |
| Sheet Metal | 7850 | 20000 / 3000 / 400 | no | yes |
| Shingles | 1200 | 600 / 120 / 20 | no | yes |

- **Crack Ratio**: a piece strained past this share of its threshold cracks: it stays where it is, drawn a hair
  apart from its neighbours so the cuts show (a radial glass fracture shows its cracks), and `onCracked` fires once.
- **Hit Points**: strain adds up over hits, and the sum breaks a piece.

**Rebuild While Editing** (in the collection inspector) fractures again a moment after each change. Destructibles
in the scene show their pieces outside Play mode; **Preview Explode** on a destructible pulls them apart so the
cuts can be seen in the Scene view.

**Parts** fractures more meshes with the source as one collection (a compound, like a mailbox on its post): each
part has its own placement and materials, and each closed solid becomes a child of the root, so recipe steps can
target one part by its node index.

### Many collections at once

- **Assets > AGES > Destruction > Fracture All Collections In Folder** rebuilds every collection in the selected
  folders. In a build script: `-executeMethod Ages.Destruct.Editor.CollectionBuilder.BuildAllBatch -agesFolders
  Assets/Props,Assets/Walls` (exits with 1 on any failure).
- **Assets > AGES > Destruction > Make Collections From Selected Prefabs** makes one collection per prefab: its
  first mesh is the source, every other MeshFilter becomes a part, renderer materials are kept. Select a collection
  too to copy its recipe and settings. From code: `CollectionBuilder.FromPrefabs(prefabs, template, folder)`.

### At runtime

`DestructCollectionBuild.Create(mesh, recipe, material, interior)` builds a collection in a player (the mesh must
be readable); `DestructCollectionBuild.Rebuild(asset)` builds an existing one again. Same mesh, recipe and
settings give the same bytes. A cube into 50 pieces takes about a few milliseconds.

## Use it

Add **GameObject > AGES > Destruction > Destructible** with the collection selected. The scene gets a destruction
world and an AGES Physics world by itself. The object's scale is used, per axis, so one collection works at any
size (mass, hulls, strain radii and drawing all follow it; negative scale is taken as its size).

| Setting | Effect |
|---|---|
| Anchored | Stands still until broken. |
| Ignore Impacts | Only strain and fields break it. |
| Damage Scale | Multiplies the break thresholds. |
| Keep Debris | Pieces are never removed. |
| Replica | A network client's copy: only `ForceRelease` and `ApplyReleasedBits` break it. |
| Forward PhysX Impacts | PhysX hits on the object's own colliders strain it (needs a Collider; one side needs a Rigidbody). |
| Disable PhysX Colliders On Break | Turns the object's own PhysX colliders off at the first break (on by default). |
| Preview In Edit Mode, Preview Explode | Outside Play mode, draw the pieces, pulled apart by Explode. |

With an **AGES PhysX Mirror** on the physics world, dynamic Rigidbodies and CharacterControllers push debris and
debris pushes them back (see the AGES Physics manual). The mirror never copies a destructible's own colliders.
`onBroken` fires before the next PhysX step.

**Thresholds** are impulses in N·s. The defaults match UE 5.9 and suit heavy impacts; lower them in the
collection's settings if nothing breaks.

## Break it from code

- `AgesDestructionWorld.ApplyStrain(position, radius, strain)`.
- Damage that adds up: `destructible.ApplyDamage(position, radius, strain)`. A steady load (wind on shingles,
  water, weight): call `destructible.ApplyLoad(position, radius, strainPerSecond)` (or the world's `ApplyLoad`)
  every FixedUpdate while it lasts. `Damage(values)` reads each piece's damage as a share of its threshold
  (0 to 1), for a health bar or a creak sound.
- **AgesDestructionField**: a radial blast.
- `onEvent` on the world or the destructible reports breaks and removals; `onBroken` fires once, on the first
  break; `onReleased` gives the nodes released in a step (ascending).

## Networking

Breaking is decided by strain, and strain comes from physics contacts, which differ from machine to machine. So
break on the server only and send what broke:

- Server: send `onReleased`'s node list, or `ReleasedBits(words)` (one bit per node, `BitWords` words; for late
  joiners too).
- Client: mark the destructible **Replica**, then `ForceRelease(nodes, impulse)` or `ApplyReleasedBits(words)`.
  Nodes are released exactly, without strain or spreading; already released ones are skipped, so repeats are safe.
  `RemovedBits` gives the removed pieces. Cracks the same way: `CrackedBits` on the server, `Crack(nodes)` or
  `ApplyCrackedBits(words)` on the client.
- Debris positions, when gameplay needs them the same everywhere: `ReleasedPieces(list, minVolume)` gives each
  broken-off piece above a size with its pose; `PieceTransforms(array)` gives every node's transform.
- Syncing debris poses: on the server, `Poses()` gives one `AgesDestructPose` per body of the object (a node that
  names the body on every peer, its position, rotation, velocities, type and sleep flag). On the client, after
  `ApplyReleasedBits`, `ApplyPoses(poses)` moves each named body there, physics body included, and sets its velocity;
  a static pose freezes a moving body. Unchanged bodies are left alone, and a pose whose body has not broken off on
  the client yet is skipped, so send poses with the bits, at whatever rate the game needs. Frozen debris packed
  into shared static bodies comes out of its group to move and is packed again after the step. Native:
  `object_poses` and `object_set_poses` (API minor 3).

Determinism: fracturing and cooking give the same bytes for the same input. Breaking gives the same releases for
the same inputs in the same order on the same build. Physics is not deterministic, so debris positions are not:
send releases, and send poses (above) only where the debris must match.

## Debris budget

On the world, **Debris budget**: **Max Debris Bodies** caps the broken-off pieces simulated at once (the oldest are
removed, or frozen in place with **Freeze Over Cap**); **Freeze After Sleep** turns pieces static for good after
they have slept that long; **Min Debris Volume** removes small pieces once asleep. Intact objects are never touched.
`Stats()` reports bodies, dynamic, sleeping and frozen counts. The collection's **Sleep Threshold Scale** makes
pieces fall asleep sooner.

**Merge Frozen Debris** (on by default) packs frozen pieces into shared static physics bodies of up to 256 pieces,
so a settled pile costs a few bodies instead of hundreds. A merged piece that is hit still takes strain, and it
becomes its own body again if it is moved or removed. `MergeStats()` reports how many are merged.

## Drawing

Each destructible's pieces are one mesh. With **Instanced Drawing** on the world (the default), all destructibles
of the same collection on the same layer are drawn together: one draw per submesh, whatever their number. Custom
Shader Graph shaders use the `AgesDestructPieceInstanced` function with the Instance ID node for this, or
`AgesDestructPiece` when the world draws each one alone.

## Debug

Select a destructible in Play mode with Gizmos on: lines join the pieces that still hold each other, from green to
red as strain builds.

## Try it

**Tools > AGES > Destruction > Create Demo Scene**, then press Play: a ball drops on a brick wall.
**Tools > AGES > Destruction > Run Validation** checks the library and bindings without physics.
