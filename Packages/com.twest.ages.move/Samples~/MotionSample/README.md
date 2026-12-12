# Motion Playground

- `MotionPlayground.unity`: ramps, stairs, a crouch tunnel, moving platforms, a jump pad, a teleporter,
  scripted walkers and a hot swap mid-jump compared against a ghost. One character is yours:
  WASD move, Space jump, C crouch, Left Shift dash, Tab changes character, H hot swaps.
- `MotionNet.unity`: a server and two clients in one process over a lossy loopback, with a button
  that forces a misprediction.

Needs `com.twest.ages.move.netcode` and `com.twest.ages.netcode` (the sample assembly references them),
and the Universal Render Pipeline for its materials. The keyboard controls read the legacy Input Manager
(Project Settings > Player > Active Input Handling). The hot swap works in the editor only.
