# AGES Prop Tagger

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Mark the props in a scene or a folder of prefabs so the rest of the game knows how they behave: how much they weigh, whether the wind throws them around, whether they break, and what players see them called. Nothing in it is specific to one game.

## Quick start

1. Select props in the scene (or prefabs or a folder in the Project window) and open **Window > AGES > Prop Tagger > Prop Tagger**.
2. Press **Use selection** (or choose a folder and press **Plan folder**). Each row shows the guessed material, size, mass, wind and break flags and a funny display name.
3. Fix what the guess got wrong (every cell is editable), then press **Apply tags**. Scene changes are one Undo step; prefabs are saved.

Right-click shortcuts: **GameObject > AGES > Prop Tagger > Tag Selected Props** and **Assets > AGES > Prop Tagger > Tag Selected Prefabs** run the same thing with the guesses and no review.

## Components

| Component | What it does |
|---|---|
| **Prop Tag** | Material, size class (or measured from the renderers), mass (estimated, or your number), fixed-in-place, wind-liftable and breakable flags, display name. **Apply physics** sets the Rigidbody mass and a physics material from the material preset and adds the other two components when flagged. |
| **Prop Wind Lift** | Drag, lift and tumble forces from the wind. The inspector shows the wind speed at which the prop starts to slide and the speed at which it lifts off, from its mass and area. |
| **Prop Breakable** | **Impact** mode breaks on a hard hit (optionally spawning a debris prefab); **Joint** mode sets the break force and torque of the object's joints, so a board nailed to a frame tears off in strong wind; **Destruction** mode hands over to AGES Destruction. |
| **Prop Name List** (asset) | Funny names with keywords: a hot tub gets "the Hendersons' hot tub". Create your own under Assets > Create > AGES > Prop Tagger. With no list assigned the built-in list is used. |

## Material and size presets

Eleven materials (wood, metal, plastic, glass, stone, concrete, fabric, foliage, rubber, cardboard, ceramic) set density, how much of the bounding box is solid, friction, bounce, break strength and how much wind the material catches. Mass is the bounding box volume times fill times density, so a metal bin is light and a stone block is heavy. Size classes (tiny to huge) stand in when an object has no renderer. Weight bands: featherweight (under 1 kg), light (under 12 kg), medium (under 60 kg), heavy (under 400 kg), immovable.

## Auto guesses

Batch tagging reads the object's name and its material names, in that order of trust (material names first), and picks the first matching word group. Large objects and words such as house, wall or pole become fixed. Light props that catch wind become wind-liftable. Brittle or board-like props become breakable. Rows the guess could not place by a word are listed as an info issue so you can check them.

## Works with other AGES packages

- **AGES Wind** (`com.twest.ages.wind`): when installed, props read the wind at their position from the Wind World. Without it they use `PropWind.Fallback`, a constant you can set from code.
- **AGES Destruction** (`com.twest.ages.destruct`): Destruction mode adds an AGES Destructible with the collection you assign.
- **AGES Interaction Sockets** and the **Neighborhood Kit** place the spots where boards, tarps and sandbags go; tag those items with the Prop Tagger.

## Code

```csharp
PropWind.Fallback = new Vector3(14, 0, 3);          // constant wind when no AGES Wind world runs
float slides = PropWindMath.SlideSpeed(mass, area, 1f, friction);
tag.Apply();                                         // mass, physics material, components
brk.Broken += (prop, force) => Debug.Log(prop.name); // react to a break
```
