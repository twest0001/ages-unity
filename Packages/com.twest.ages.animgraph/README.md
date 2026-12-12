# AGES Animation Graph

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Animation graphs, state machines, blend spaces, montages and sync groups.

**State: built and run.** Native tests 4 of 4 (graph, state machine, sync groups, blob fuzz; also under ASan
and UBSan); the Linux and Windows libraries are installed in `Plugins/`. The demo checks (`Assets/AgesAnimGraphDemo`:
skeleton and clip cooks, blend space and graph cooks, bone binding, state-machine transitions, blend-space
interpolation, determinism, repeatable cook bytes, a broken graph is rejected) run as an EditMode test
(`Assets/AgesAnimGraphDemo/Tests/Editor`). Not done: editor windows, a validator window, PlayMode tests.

Create a Blend Space, Montage or Anim Graph asset (**Assets > Create > AGES > Animation Graph**), press **Cook**, and
add *AGES Graph Animator* to a character.

State machines follow the reference behaviour by default: a new transition out of the destination state may start
while a blend runs (mark a transition `NonInterruptible` to forbid it), transitions are looked for before the
running blends advance (a new blend gets that frame's time), and a transition taken on the machine's first update
switches at once. Each machine can bring back the earlier behaviour: `explicitInterrupt` (only `Interruptible`
blends are interrupted), `advanceBlendsFirst`, `blendOnFirstUpdate`.
