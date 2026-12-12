# AGES Neighborhood

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**

Build whole neighborhoods from modular lots: houses made of walls, roofs, windows, doors and garages, with fences, yards, trees, power poles and power lines, laid out from a seed. The kit places **attach sockets** on everything it builds, so a game can later find the spot where a board goes over a window, a tarp is tied to the roof, a sandbag sits at a door, a strap goes to the ground, a pump drains a yard or a transformer hangs on a pole. Nothing in it is specific to one game.

## Quick start

1. Choose **GameObject > AGES > Neighborhood > Small Street** (or **Window > AGES > Neighborhood > Neighborhood Builder** and press **New neighborhood**).
2. Change the **seed**, the number of streets and lots, and press **Generate**. The same seed always gives the same street; one Undo step removes it.
3. Open **Window > AGES > Interaction Sockets > Socket Browser** to see every socket, or select a house and read the socket counts in its inspector.

No assets are needed: with an empty kit the builder uses simple boxes in default colors, so the first result works at once.

## What gets built

| Part | Detail |
|---|---|
| **House** | 1 to 3 floors, 2 to 8 bays wide and 2 to 6 deep (a bay is 2 m), gable, shed or flat roof, a two-bay garage door, a front door and a back door, windows chosen with the house seed. |
| **Lot** | A lawn with the house at its setback, a path from the front door to the sidewalk, an optional fence (front only or all around), trees and yard props from the kit. |
| **Street** | A road with two sidewalks and lots on both sides, each facing the road. Several parallel streets are spaced so lots never overlap. |
| **Power** | Poles along one sidewalk, three wires between poles (a sagging line renderer), a transformer on every Nth pole. |

## Attach sockets

Every socket is an **Interaction Socket** (see the `com.twest.ages.sockets` package) with an outward-facing direction and an accepted item tag.

| Type | Where | Item tag |
|---|---|---|
| `window.board` | on the outside of every window | `board` |
| `roof.tarp` | four corners of every roof plane | `tarp` |
| `door.sandbag` | three spots in front of each door, four in front of a garage door | `sandbag` |
| `tiedown` | the four ground corners of the house and the roof ends | `strap` |
| `pump.drain` | the low back corner of the yard | `pump` |
| `transformer` | the mount on each pole that carries a transformer | `transformer` |

```csharp
var spot = InteractionSockets.FindNearest(HouseSockets.WindowBoard, player.position, 3f, "board");
spot?.TryAttach(boardObject, "board");
```

## Using your own parts

Create a kit: **Assets > Create > AGES > Neighborhood > House Kit** (or the **Create a kit** fix in the generator inspector). Drop prefabs into the slots. A piece faces +Z; with **Fit pieces** on (the default) the builder measures it and scales it to one bay (2 m wide, one 2.8 m floor high, 0.2 m thick) with the pivot at the bottom center; with it off the prefab must already be that size and is only scaled sideways. Empty slots keep the simple boxes. With Fit pieces off, the kit inspector warns when a prefab's size does not match. Colors, module size, window and door sizes and the roof pitch are in the kit too.

## Streaming and procedural scatter

- **AGES World Streaming** (`com.twest.ages.stream`): when installed, every lot gets a Stream Unit, so the streaming splitter treats a lot (house, yard, fence, sockets) as one object that loads and unloads together. Assign a **Stream layer** to put all lots in a layer. Turn it off with **Stream lots**.
- **AGES Procedural Graph** (`com.twest.ages.pcg`): assign a graph to **Yard graph** and each lot gets a Generator child sized to the lot with the lot's seed, so scatter (grass, bushes, litter) is repeatable per lot.

## Seeds and repeatability

Every lot, house, fence and tree is built from a seed mixed from the street seed and the lot's position, so changing the number of lots does not reshuffle the lots that remain at the start of a street. A single house is built from its own **House Spec** seed.

## Testing with a free kit

The unit tests build streets from primitives. A second test builds houses from a real third-party pack: Kenney's *Modular Buildings* (public domain, CC0, free on opengameart.org). To run it, unpack the pack and set `AGES_TEST_KIT_DIR` to its folder (the one that holds `Models/FBX format`) before starting the Unity test run; without the variable the test is skipped. The pack is copied into a temporary Assets folder and removed afterwards, and nothing from it is shipped with AGES.

To use any such pack in a game, drop its wall, window, door and garage prefabs into a House Kit. With **Fit pieces** on (the default) the builder measures each prefab and scales it to one bay with its pivot at the bottom center, so pieces of any native size work; their front must face +Z. Keep the pack's licence file next to the prefabs.
