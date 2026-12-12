# AGES Virtual Shadow Maps

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Paged 16k shadow maps for URP: only pages that visible pixels need are rendered, and they are kept between frames.
Directional lights (clipmaps), spot and point lights, mesh and virtual geometry cluster casters, page caching and debug views. Receiver masks and prefiltered distant pages are built but off by default. Design and known gaps: `docs/systems/vsm/DESIGN.md`.

## Licence

| What | Licence |
|---|---|
| `Shaders/EpicDerived/` and the native library `ages_vsm` (its `epic/` code) | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |
| Everything else here (C# binding, URP feature, editor tools, contract shaders) | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |

**Royalties** (EULA sections 21 and 22): a product built with this package is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."

`Window/AGES/About` shows all of this and records acceptance per project.

## Use

1. `Tools/AGES/Virtual Shadow Maps/Set Up Scene`: adds the renderer feature to the active URP renderer, an **AGES Shadow Light** to the main
   light, "Static" caster hints from static flags, and turns on the URP asset's *Use Rendering Layers* (one undo step).
2. Optional: **Create > AGES > Virtual Shadow Maps > Shadow Settings** and assign it on the feature.
3. `Window/AGES/Virtual Shadow Maps/Virtual Shadow Maps Debugger`: pages, cache, pool and the library's dump.
   Scene view overlay **AGES Shadows**: debug views (shadow mask, clipmap level, virtual / cached / dirty / invalidated /
   merged pages, static vs dynamic, page age, clipmap space, physical pool), caching and static separation toggles, level rings.

| Component / asset | What it does |
|---|---|
| `AGES Shadows Renderer Feature` | Renders virtual shadow maps per camera for the main light and binds the result as URP's screen-space main-light shadow, so URP Lit (and the virtual-geometry resolve) receive it unchanged. |
| `AGES Shadow Light` | Opts the main directional light, and spot and point lights, in; resolution bias, sun angle or source radius, invalidate. |
| `AGES Shadow Caster` | Optional per-renderer invalidation mode (Auto / Always / Rigid / Static). |
| Shadow Settings | Pool size (with memory estimate), clipmap radii, quality, bias, caching, and experimental prefiltered distant shadows (off by default; limits the pool to 4096 pages). |
| Debugger window | `Window/AGES/Virtual Shadow Maps/Virtual Shadow Maps Debugger`: pick a camera, watch its pages and the pool; click a caster to find it. |

**When no shadows show.** The debugger window lists each camera's state. *Hidden* means the shadows are rendered but
nothing can show them: the AGES Sky's clouds cover the sun over the camera (its cloud shadow is the sun's cookie), the
sun has intensity 0, or its Shadow Strength is faint. `Tools/AGES/Virtual Shadow Maps/Validate` and the Hub's
*Sunlight reaches the scene* step say the same, with a fix that sets the sky light's *Surface Shadow* to 0.5 (half the
sun gets through under clouds; the clouds look the same). Virtual geometry casters need `com.twest.virtualgeometry`,
which this package depends on; the Hub installs it.

## Limits (v1)

- The main directional light, and up to four spot and point lights per camera. Preview and reflection cameras keep URP shadows.
- Spot and point lights: URP Lit keeps URP's shadows for them; shaders that include `Shaders/AgesShadowsLocal.hlsl`
  (also a Shader Graph node) read the virtual ones. The shader needs a `DepthNormalsOnly` pass to receive.
- Transparent surfaces get no virtual shadow (screen-space output).
- Meshes and virtual-geometry clusters cast shadows through the caster backends (`Casters*/`).
- Surfaces that write depth but no camera normals (virtual geometry) take their normal from depth when receiving.
- Virtual geometry's **Cast Shadows** (into URP's map) is wasted work here; Set Up Scene turns it off and Validate offers the same.

## Layout

`Runtime/Contracts` (contracts), `Runtime/Generated` (`scripts/gen_bindings.py`), `Runtime/Gpu` (page pipeline),
`Runtime/Native` + `Components` + `Settings` + `Feature` (binding and URP integration), `Shaders`, `Casters*`,
`Editor` (tools, validator), `Plugins` (`scripts/build.sh all release --install`).

## Test

`-executeMethod Ages.Shadows.Editor.Tests.VsmValidator.Run` (graphics on; prints `AGES-PASS` / `AGES-FAIL` / `AGES-SKIP`).
Every batch check in one run: `-executeMethod Ages.Shadows.Editor.Tests.VsmAcceptance.Run` (the page pipeline validator `Ages.Shadows.Tests.Gpu.VsmGpuValidator`, the caster validator `Ages.Shadows.Tests.Casters.CasterValidator`, then the acceptance validator; the caster checks need a scene without other VG instances, so they run before the acceptance scene loads).
`-executeMethod Ages.Shadows.Editor.Tests.VsmGameCameraCheck.RunProject` renders the project's own Main Camera (a Game camera) in every quality level with shadows off and with virtual shadow maps and fails if the picture does not change (add `-agesKeepScene` to use the open scene as it is; `RunPlayMode` does the same through the player loop). It also renders the Scene view camera and checks that a scene converted to virtual geometry still casts and receives shadows.
The test scene is `Assets/AgesVsmTest/VsmTest.unity` (`Tools/AGES/Virtual Shadow Maps/Build Test Scene` rebuilds it).

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
