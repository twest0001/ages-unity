# Release notes

## 0.1.0-experimental

> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.**
> Parts of AGES are derived from Unreal Engine source and are licensed under the Unreal Engine EULA (`LICENSE-UnrealEngine-EULA.md`); AGES's own code is MIT. Epic's royalty terms apply to products that ship the derived parts past Epic's thresholds. No representations or warranties are made about the Unreal Engine technology.

**First public release. Experimental.** Interfaces, asset formats and the native ABI can change without notice.

### What is in it

- Native libraries behind a plain C ABI with a hot-swap loader, and Unity (URP) packages for rendering (virtual geometry, virtual shadow maps, global illumination, many lights, screen-space lighting, distance fields, virtual texturing, sky, volumetrics, post-processing, materials, terrain, water, wind, hair, particle effects, deformers, texture graphs), physics and animation (physics, ragdolls, destruction, cloth, flesh, vehicles, animation, animation graphs, rig graphs, face rigs, customizable characters, geometry processing), gameplay and world (smart objects, state machines, abilities and movement with prediction, environment queries, navigation, crowds, dialogue, gameplay extras, input mapping, UI flow, cameras, cinematics, world streaming, replay, procedural generation, ephemeris) and audio (audio graph, audio modulation, music). The per-system list is in `README.md`; measurements and gaps are in `docs/STATUS.md`.
- **Disclosure everywhere it is required:** an AGES About window (Window > AGES > About, Window > AGES > About), a disclosure line under the header of every AGES editor window, `ages_loader_about()` in the native loader (and `AgesCore.About()` in C#) for headless and API use, and a notice in each package's README and LICENSE.
- Each package ships `README.md`, `LICENSE.md` and, where it contains or links Unreal-derived code, `LICENSE-UnrealEngine-EULA.md`.
- `THIRD-PARTY-NOTICES.md` lists vendored third-party code and its licences.

### Core ABI

- Added `ages_loader_about()` (returns a static UTF-8 string with release, disclosure and licence summary). Additive: the loader version does not change.

### Fixes

- Hot swap: entering Play mode after the editor swapped a native library no longer crashes. The sky kept the previous library's function table and called it from `OnDisable`; every kept table now carries the library's epoch and is refreshed before use, and a test swaps every library before entering Play mode with domain reload off and on.
- Script reloads: cloth and virtual texturing no longer leave Persistent native arrays behind, and the editor finishes pending GPU readbacks before Play mode changes and reloads.
- Entering Play mode no longer drops the list the cloth scheduler uses to free its native arrays before a reload, and a test checks that every static that can own native memory is kept across Play mode.
- Script reloads after Play mode: virtual geometry's scene and stand-in GPU buffers, the post stack's stand-in list and the cinematic world's native lists are freed before the reload, so Unity no longer reports leaked Persistent allocations. The leak test now runs by default, and the statics check also covers GPU buffers.
- Editor: AGES systems use the job system again for their parallel work. The loader readiness check cleared the parallel callbacks on every call; it now asks the loader without changing it.
- The Linux player probe waits until the player has been running for a few seconds before it quits. Unity 6000.7's HID input thread crashes a player that quits during its first device scan.
- Sky: the ambient light no longer drops to black at night or stays clear blue under storm cloud. The sky capture sees the clear atmosphere only; Ambient Fill adds overcast light through the clouds, skylight from directional lights that are not AGES Sky Lights (a moon), the night sky glow and ground bounce.
- Sky: the cloud composite pass compiles in seconds instead of about ten minutes per variant. Its late fog was inlined at about a dozen call sites; it now runs once, in a loop, and the full-screen vertex stages leave the cloud and fog code out. A player build now fails, naming the shader, when an AGES Sky shader does not compile or the compiler times out (it used to ship a player with no sky), and the player logs an error if the composite shader is unsupported.

### Known limits

- Tested almost entirely on Linux (Vulkan). Most systems have also been tested on Windows 11 (Direct3D 12) (`docs/STATUS.md`). No macOS build.
- Unity 6000.7.0f1 with URP 17.7 only.
- ML deformer: not built.
- Customizable characters are experimental: there is no compiler or graph editor yet.
- See "Known issues" in `docs/STATUS.md` (open items and timing targets that are missed under load).

### Install

See `README.md` (Package Manager git URLs, one per package, and a quick start).
