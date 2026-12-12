# AGES Movement Netcode

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Server-authoritative movement with client prediction, over Netcode for
GameObjects.

## Setup

1. On a character prefab with a `Character Motor`, add `Motor Network`
   (`Component > AGES > Movement > Motor Network`). It adds a `NetworkObject`.
   Do not add a `NetworkTransform`.
2. Register the prefab with your `NetworkManager` and spawn it as usual, with
   ownership for player characters.
3. Drive the motor on its owner (`Move`, `Jump`, `Crouch`). The server drives
   characters it owns.

Every peer must use the same fixed tick length.

## What happens

The owner sends its last few inputs each tick and predicts. The server runs
those inputs and sends each state back: full to the owner, pose and mode to the
others. When the owner's prediction differs by more than 5 cm (or in base or
mode), every predicted character rolls back and simulates again, and the visual
eases to the corrected place. Other clients' characters are interpolated 100 ms
behind.

While `AgesMotionWorld.IsResimulating` is true, events repeat: skip one-shot
effects then.

Forces from the game (`Launch`, `Dash`, layered moves) are predicted only if
the owner and the server both issue them for the same moment; issued on the
server alone they arrive as a correction.

## Without Netcode for GameObjects

`AgesMoveNetSync` works over any `Ages.Netcode.INetLink`, including
`LoopbackNet` for tests.
