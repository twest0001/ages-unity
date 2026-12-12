# AGES VFX

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Particle effects for URP: analytic emitters, simulated on the CPU or the GPU, drawn as
camera-facing, velocity-aligned or axis-aligned sprites, or as meshes. Independently
maintained fork of Unreal Engine systems; see `NOTICE.md` and the licence files.

## Use

1. **Assets > Create > AGES > VFX > Effect**, then add emitters and give each a rate or a burst.
2. **GameObject > AGES > VFX > Effect** (with the asset selected, it is assigned).
3. The component has Play, Stop, Kill and Restart. Effects run in Edit Mode too.
4. **Window > AGES > VFX > Debugger** shows batches, particle slots and live effects.

A custom material has to use a shader that reads the particle buffer, such as `AGES/VFX/Sprite`
or `AGES/VFX/Mesh`; leave the material empty for the default.

## Emitters

An analytic emitter's particle is a function of the emitter's seed, the particle's id and
its age: nothing is carried from frame to frame, CPU and GPU give the same particles, and
particles stay in their instance's local space. Gravity and wind are world space.

Spawning is a rate and up to eight bursts per loop. Each particle gets a lifetime, colour,
size, rotation, mass and drag, a place on a shape (point, sphere, box, cylinder, ring), a
velocity (box range, cone, away from a point) and a constant force. Colour and size can
change over the lifetime, size also with speed; sprites can play a flipbook.

## Limits

16 emitters per effect, 8 bursts per emitter, 32 live spawn groups per emitter of an
instance, 1,048,576 particles per emitter, 4,096 instances per world.

## Not there yet

Particle state that persists between frames (collision, trails in world space, events),
ribbons, noise forces, sorting within a batch, lit materials.
