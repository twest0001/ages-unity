# AGES Interaction Sockets (`com.twest.ages.sockets`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

A small general interaction-socket system: named attach points on any object that items can find, claim and snap to. Docs: `Documentation~/index.md`.

## Quick start

1. Select an object and add Component > AGES > Interaction Sockets > Interaction Socket.
2. Give it a type such as `window.board`; the inspector lists the types in use.
3. In code, `InteractionSockets.FindNearest(type, position, radius)` returns the nearest free socket and `TryAttach` claims it. Window > AGES > Interaction Sockets > Socket Browser lists every socket in the open scenes.
