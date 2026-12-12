# AGES Netcode Base

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

What predicted systems share, independent of any one of them:

| Type | Use |
|---|---|
| `INetLink` | Send byte buffers between peers on two channels: ordered messages and state snapshots. |
| `NgoLink` | `INetLink` over Netcode for GameObjects named messages. |
| `LoopbackNet` | `INetLink` endpoints in one process, with latency, jitter and loss from a seed. |
| `NetActor` | Maps a `NetworkObject` to an AGES net id, owner peer and role. |
| `TickClock`, `RollbackHistory<T>` | Fixed ticks and per-tick records for replay after a correction. |
| `PredictionKey` (EpicDerived) | Layout-compatible with `ages_ab_pkey`. |

Peer 0 is the server. A host's own player has peer 0 too: it is local to the authority and predicts nothing.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
