# AGES Replay

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

## Record

1. `GameObject > AGES > Replay > Recorder`. Create settings with `Assets > Create > AGES > Replay > Recorder Settings` and assign them.
2. Add a source next to the recorder:
   - **Netcode for GameObjects:** `NgoReplaySource` records every spawned `NetworkObject`: its transform and the `NetworkVariable`
     fields of its behaviours. Mark a field `[ReplayIgnore]` to leave it out. It records on the network tick.
   - **Netcode for Entities:** `GhostReplaySource` records every ghost of the server (or client) world. A `GhostReplayConfig`
     lists the unmanaged components kept per ghost type, besides `LocalTransform`.
   - **Anything else:** put `ReplayRecordable` on the objects (transform, chosen fields, Animator parameters) and keep
     `ReplayRecordableSource` on the recorder.
3. `StartRecording()` / `StopRecording()`, or tick **Auto start**. The default file is `Replays/<name>_<date>.agrp` under
   `Application.persistentDataPath`.

While recording: `SetMarker` (a named point on the timeline), `AddEvent` (delivered to the object during playback),
`BeginSegment`, `RequestKeyframe`, `SaveClip(seconds, path)` (needs **ring seconds** in the settings).

## Play

1. Make proxies: `Tools > AGES > Replay > Generate Proxies`. Each recorded prefab gets a variant without networking under
   `Assets/ReplayProxies/`, listed in a **Replay Proxy Catalog**. Classes without an entry show as capsules.
2. `GameObject > AGES > Replay > Player`, assign the catalog, then `Open(path)` and `Play()`. `Seek`, `Speed` (0.25–8×),
   `Loop` and `JumpToLive` (while the file is still being written) are on the same component.
3. UI: `ReplayTimelineUI` (scrub bar, keyframes, markers, speed) and `ReplaySpectatorCamera` (free, follow, first person, orbit).

Proxies read the recording through:

- `NgoNetworkVariableMirror.Get<NetworkVariable<int>>("health")` (added by the generator);
- `GhostComponentReceiver` with your `IReplayComponentReceiver<T>`;
- `IReplayChannelCodec<T>` / field bindings on `ReplayRecordable`;
- `ReplayTransformReceiver.Velocity` for animation.

Playback never goes through the netcode, so it runs beside a live session.

## Kill cam

A recorder with storage **Memory ring** and `GameObject > AGES > Replay > Kill Cam`. Call
`killCam.Show(victimKey, killerKey)`; it replays the last seconds with its own proxies and camera, hides the live renderers
you list, and returns to the live view.

Keys: `NgoReplaySource.Key(networkObjectId)`, `GhostReplaySource.Key(ghostInstance)`, `ReplayRecordable.Key`.

## Editor

- `Window > AGES > Replay > Replay Browser`: list, inspect, play, recover a file cut off by a crash, save a clip, delete.
- `Window > AGES > Replay > Replay Debugger`: players and recorders in Play mode.
- Scene view: the **AGES Replay** overlay and proxy gizmos (the dotted line is the gap interpolation adds).
- `.agrp` files under `Assets/` import as Replay Assets.

## Limits

- One class name is at most 255 bytes; a class has at most 32 channels; a fixed channel at most 4096 bytes.
- A ghost component's stable type hash is part of its channel name (`Type@hash`): after the component's layout changes,
  old values are not delivered to the new type.
- Ghost types created from code cannot be listed by the generator; register their proxies with
  `catalog.RegisterRuntime(GhostReplayConfig.Fold(ghostType), prefab)`.
- Clips (the browser, `ReplayClip.Extract`, `SaveClip` and `Snapshot` on a running recorder) are re-recorded from
  playback, so they start exactly where asked; times are within 1/120 s of the original. `Snapshot(seconds, trim: false)`
  copies the recorded bytes instead, starting at the keyframe before.
- NGO: a tick is captured at the end of the frame it fired in and stamped with that frame's game time (at most one
  capture per frame), so slowed playback stays smooth.
