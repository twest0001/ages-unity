# AGES Camera manual

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

1. Create a camera set: **Assets > Create > AGES > Camera > Camera Set**. Add rigs; each rig is a list of nodes run in order.
2. Add **AgesCameraBrain** to your Unity camera.
3. Add **AgesCameraSubject** to the character, point it at the brain and the set.
4. Add **AgesCameraInput** to feed look input (input actions, or set `look` and `move` from your script). Other variables: `SetFloat`, `SetBool`, `SetVector2`, `SetVector3` on the brain.
5. Play. The director rules of the set choose the rig; `AgesCameraBrain.ActivateRig` overrides them.

Angles are authored in degrees, offsets as x = right, y = up, z = forward, distances in metres.

## AGES camera or Cinemachine

Use AGES camera when you want rig-and-node authoring with a blend stack, director rules and deterministic, hot-swappable native evaluation. Use Cinemachine when you want Unity's supported tooling, dolly tracks and Timeline integration, or cannot accept the Unreal Engine EULA.
