# AGES Ability Netcode

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Multiplayer for `com.twest.ages.ability` over Netcode for GameObjects 3.2: server authority, client prediction with rollback, and replicated actor state. The packages it depends on contain Unreal Engine EULA code; see their licence notes.

## Use

1. Put an **Ability Net Driver** beside your `NetworkManager` and give it the `AbilityDatabase`. Every peer needs the same content.
2. On each networked prefab put a `NetworkObject`, an **Ability Actor** (schema and abilities) and an **Ability Net Actor**.
3. Mark the attributes that peers must see as **replicated** on the schema. Nothing else is sent.

The driver creates the ability world when the manager starts (server world on a server or host, client world otherwise). A client drives the objects it owns: activating an ability or sending input on its own Ability Actor predicts at once and rolls back if the server refuses. Ownership is read at spawn; changing it afterwards is not supported.

## Traffic

Once a frame, after scripts have run, the driver sends:

- one packet of ability messages per peer (client to server, or server to each owner);
- the state of every actor that changed: the owner view to its owner, the proxy view to the others.

Both use reliable named messages (`CustomMessagingManager`) rather than RPCs, so no extra NetworkObject is needed and the same code runs over `Ages.Netcode.LoopbackNet` without NGO.

## Without NGO

`AbilityReplicator` takes any `Ages.Netcode.INetLink`. The AbilityArena sample's `ArenaNetMode` uses two of them over a loopback with latency, jitter and loss.

## Check

```
<Unity> -batchmode -nographics -projectPath <repo> -executeMethod Ages.Ability.Netcode.Tests.Smoke.Run
```

No `-quit`: the test needs Play mode and exits by itself. It prints `AGES-PASS ABL-C-7`.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
