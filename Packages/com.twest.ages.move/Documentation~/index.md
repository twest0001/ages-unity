# AGES Movement

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Character movement with fixed ticks, rollback and hot-swappable native code.
The simulation is in `ages_move`; this package feeds it Unity's colliders,
moving platforms, NavMesh and root motion, and puts the results on your objects.

## Quick start

1. `GameObject > AGES > Movement > Character` makes a capsule with a motor and a
   movement set.
2. Drive it from a script:

   ```csharp
   var motor = GetComponent<AgesCharacterMotor>();
   motor.Move(new Vector3(x, 0, z));     // magnitude 0..1 of top speed
   if (jumpPressed) motor.Jump();
   motor.Crouch(crouchHeld);
   motor.Dash(transform.forward * 20f, 0.2f);
   ```

3. Enter Play mode. A motion world is made for you if the scene has none.

An existing `CharacterController` converts in place: use the component's context
menu or `Tools > AGES > Movement > Convert CharacterController`. Radius, height,
centre, step offset and slope limit carry over.

## Components

| Component | What it does |
| --- | --- |
| Character Motor | A simulated character. Needs a `CapsuleCollider` and a movement set. |
| Motion World | Steps every motor once per fixed tick. Holds tick length, query layers and the query round budget. |
| Motion Body | Put it on anything that moves and carries characters (lifts, shuttles, discs). Move it before the world steps. |
| Motion Surface | Per-collider walkable angle, step-up refusal and surface id. |
| Root Motion Relay | Feeds an `Animator`'s root motion to a motor. |

## Assets

- **Movement Set** (`Create > AGES > Movement > Movement Set`): the modes
  (walking, falling, flying, nav walking), shared and crouch settings, and
  curves. Units are metres, seconds and degrees. Edits apply in Play mode with
  *Reapply*.
  *Analog speed proportional* (on by default) makes a half-pushed stick walk at
  half speed; off keeps Unreal Engine 5.9's turning rule, where anything below
  about 0.9 of full input settles much slower.
- **Layered Move** (`Create > AGES > Movement > Layered Move`): a preset such as
  a launch, dash, jump-to or radial push, queued with `motor.QueueMove(asset)`.

## Motion Debugger

`Window > AGES > Movement > Motion Debugger` shows the chosen character's mode,
velocity, tags and base, the world's query rounds, and the last tick's queries
in the Scene view: green were used, yellow rested on a guess and were redone.
Space pauses, `.` steps one frame.

## How a tick runs

After your `FixedUpdate` scripts and before physics, the world writes moving
bodies and inputs, then steps in *rounds*: the library asks for the sweeps it
needs, Unity answers them in one batch, and characters that guessed an answer
wrong run again. Guessing changes only how many rounds a tick takes, never the
result. Visual children are interpolated before `LateUpdate`.

## Hot swap

Rebuild the native library and it is swapped in at the next frame boundary.
Characters keep their state; movement sets are registered again under the same
ids.

## Validation

```
Unity -batchmode -nographics -projectPath . -executeMethod Ages.Move.Tests.ValidateAll
```

prints `AGES-PASS` / `AGES-FAIL` lines for stairs, slopes, moving platforms,
crouching, hot swap mid-jump, query rounds, allocations, the
`CharacterController` conversion and the editor tools.
