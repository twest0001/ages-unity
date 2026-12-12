# AGES Character Setup

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Turn a humanoid model into a playable, ragdoll-ready character in one step.

## What the setup does

Each step is shown in the window with a status chip and a **Fix** button. **Set up everything** runs them all as one Undo step, and running it again changes nothing.

| Step | Result |
|---|---|
| Animator | An Animator on the root. |
| Bones | Humanoid bones found from the avatar, or by name (Mixamo, Biped, `_L`/`.L` and `Left`/`Right` styles). Missing bones are listed as problems; hands and feet are optional, and rigs that skin the feet to separate foot-control bones are handled. |
| Human size | A rig far from human height (under 0.9 m or over 2.6 m) is scaled to 1.8 m. |
| Collider | A capsule on the root for walking. |
| Ragdoll | 17 bodies with box, sphere and capsule colliders and a joint per bone. Elbows and knees are hinges that bend one way only. Mass is split by body part (75 kg total by default). |
| Component | **Character Ragdoll** on the root. |
| Wind | **Ragdoll Wind** on the root. |
| Outfit | **Outfit Swapper** with a hi-vis outfit asset. |

Importing: **Assets > AGES > Character Setup > Make Humanoid** sets a model's rig to Humanoid. **Tools > AGES > Character Setup > Make New Models Humanoid** does it for every model you import afterwards.

## Ragdoll styles

Realistic, Floppy (wider limits, for comic falls) and Stiff (tight limits).

## Character Ragdoll

States: **Animated**, **Active**, **Ragdoll**, **GettingUp**.

| Call | What it does |
|---|---|
| `Fall()` | Drops to a full ragdoll. |
| `Stumble(direction, strength)` | Active ragdoll: the body is driven toward the animation pose by joint motors with a balance force at the hips. A small shove recovers, a big one falls. |
| `GetUp()` | After the body settles, turns to face the right way (head side if it lies on the front, away from the head if on the back) and blends back to the animation. |
| `Push(direction)` and `Explode(position, force, radius)` | Impulses. |
| `SetMuscle(0..1)` | How strongly the pose is held while active. |

Hard hits fall automatically: collision impulse above the fall threshold calls `Fall()`. Events: `onFall`, `onStumble`, `onGetUp`, `onStanding`.

## Wind

**Ragdoll Wind** reads `CharacterWind.Sample`: the AGES Wind World (`WindWorld.Main`) when one runs, every enabled Wind Vortex, `CharacterWind.Uniform` and `CharacterWind.Provider`. A simulated character gets per-bone drag, scaled by its **exposure**. A standing one stumbles in a gust over `stumbleSpeed` (17 m/s) and falls over `knockdownSpeed` (28 m/s).

## Outfits

A **Character Outfit** asset holds material swaps (by renderer or slot name) and attachments (vest, hard hat, boots, or any prefab). **Outfit Swapper** applies and reverts it. The built-in hi-vis outfit draws a vest with reflective stripes from primitives, so it works on any rig.

## Presets

**GameObject > AGES > Character Setup**: Mannequin and Hi-vis Mannequin. Generated assets go to the AGES generated-files folder (`CharacterSetup`).

## Limits

- Uses Unity physics joints, so a ragdoll needs a body with a physics layer that collides with the ground.
- The vest is simple geometry; assign your own prefab for a detailed one.
