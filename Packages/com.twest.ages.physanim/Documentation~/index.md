# AGES Physics Animation

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Set up a character

1. Cook an **AGES Skeleton** for the character (AGES Animation).
2. Select the character (humanoid Animator) and run **GameObject > AGES > Physics Animation > Set Up Ragdoll**. It makes a Ragdoll asset with capsules, joint limits and parent-space controls, cooks it and adds the **Ragdoll** component. The hips are kinematic, so the character holds its animation; **Drop** frees every body.
3. Press Play. The inspector's Drop, Hit and Get up buttons try it out.

## Tools

Selecting a character draws its body shapes in the Scene view (blue: kinematic). **Window > AGES > Physics Animation > Debugger** lists the active controls and their targets.

## Simulation space

| Space | Bodies live in | Use it for |
|---|---|---|
| World | the shared AGES Physics World | ragdolls that touch the level |
| Component | their own world, in the character's space | secondary motion that must not lag a fast character |
| Bone | their own world, in one bone's space | the same, anchored to a bone |

In World space, targets and forces are sent once per physics step, so the bodies follow the animation one step behind.

## Script

```csharp
var ragdoll = GetComponent<AgesRagdoll>();
ragdoll.Hit("Spine", transform.forward * -30f, point);
ragdoll.Drop();
ragdoll.GetUp();                       // World space: moves the character to the body, then blends out
ragdoll.SetControl("LeftArm", 4f);     // angular strength in Hz
ragdoll.ApplyProfile("Stiff");
```

## Limits of this version

- Pose capture and write-back run on the main thread.
- Bones must have no non-uniform scale, and the character a uniform one.
- There is no Ragdoll Editor window, profile tab or Scene overlay yet; assets are edited in the inspector.
- The performance budget has not been measured.
