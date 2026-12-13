# AGES IK manual

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Quick start

1. Add **AgesIkCharacter** to the root of a humanoid (an Animator with a Humanoid avatar). With no IK Rig assigned it uses the standard Mecanim humanoid: `LeftArm`, `RightArm`, `LeftLeg`, `RightLeg` chains, `LeftHand` and `RightHand` with fingers, `LeftFoot` and `RightFoot`, a head look-at and a full-body set.
2. Play. Foot placement is on by default: feet probe the ground under the ankles and the pelvis drops to the lowest planted foot.
3. The solver runs after the Animator, in `LateUpdate`, for every character in one batch.

## Goals

| You want | Do this |
|---|---|
| A hand on a moving handle | Put an **AgesGripPoint** on the handle (or `AgesGripPoint.CreateOnRim(wheel, rim, tube, angle)` on a wheel), then `character.Grip("RightHand", point)`; `Release("RightHand")` lets go. The hand fades in and out over `gripBlendTime`. |
| A limb to a target | `character.Reach("RightArm", target)` or add an entry to **Limbs**: pole, stretch, soft IK, rotation matching, weight. |
| The body to reach further than the arm | Add an entry to **Effectors**: the full-body solver leans the spine and pelvis. |
| The head to look at something | Set **Look Target**. |
| A rig for a non-Mecanim skeleton | **Assets > Create > AGES > IK > IK Rig**, then name bones by path. Chains, hands, feet and aims are lists, so the same rig works with `com.twest.ages.retarget` chain names. |

Units are metres and degrees in the inspector; the library is told the host's axes and never assumes them.

## Grip points

The grip point's position is the grasp centre on the handle's axis. **Axis Local** is the handle's axis, **Contact Local** points from the axis to where the palm lands, **Radius** is the handle's radius. The thumb goes along +axis for the right hand and -axis for the left, so both hands wrap the same way round a wheel.

## Many characters

`AgesIkRunner.Stats` reports the last batch in milliseconds (goals, jobs, results). See `docs/STATUS.md` for measured numbers.
