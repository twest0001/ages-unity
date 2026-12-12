# AGES Interaction Sockets

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Small general system for **named attach points**. Put an `InteractionSocket` on any object (a window, a roof corner, a post), give it a type, and items in your game can find the nearest free socket of that type and snap to it. It has no game-specific names: the types are plain strings you choose (`window.board`, `tiedown`, `pump.drain`).

## Use it

1. Select an object and choose **Component > AGES > Interaction Sockets > Interaction Socket**, or **GameObject > AGES > Interaction Sockets > Socket** for a new child.
2. Set the **Socket type**; the inspector lists the types already in use.
3. Optional: **Accepted item tags** limit what can attach; **Capacity** is how many items fit.
4. In code:

```csharp
var socket = InteractionSockets.FindNearest("window.board", player.position, 3f, itemTag: "board");
if (socket != null) socket.TryAttach(boardObject, "board");
```

Other packages announce their types with `InteractionSockets.RegisterType(type, gizmoColor)`. The house and street kit (`com.twest.ages.neighborhood`) places sockets for boards, tarps, sandbags, tie-downs, pump drains and transformers automatically.

## Tools

- **Window > AGES > Interaction Sockets > Socket Browser** lists every socket in the open scenes, filtered by type and text, pings objects and adds sockets to the selection.
- Sockets draw a wire rectangle and an outward arrow in the Scene view, coloured by type.

## API

| Member | Meaning |
|---|---|
| `InteractionSocket.TryAttach(item, itemTag)` | Claim the socket; snaps the item when **Snap items** is on. |
| `InteractionSocket.Detach(item)`, `Clear()` | Free it. |
| `InteractionSockets.FindNearest(type, position, radius, itemTag, needRoom)` | Nearest matching socket. |
| `InteractionSockets.FindAll(type, position, radius)` | All within a radius, nearest first. |
| `Attached`, `Detached` events | React to items arriving and leaving. |
