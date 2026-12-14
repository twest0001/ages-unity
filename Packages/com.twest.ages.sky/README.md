# AGES Sky

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

A physically based sky and atmosphere, exponential height fog, froxel volumetric fog, volumetric clouds and local fog
volumes for the Universal Render Pipeline (URP 17, RenderGraph only).

Licences: `NOTICE.md`. Design: `docs/systems/sky/DESIGN.md` in the repository.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.

## Fog on materials drawn after the fog

The fog composite runs after the skybox and before transparents, so materials in render queue 2501 or later
(transparents, and opaque-looking shaders pushed past the opaque range, such as a terrain at 2501) are drawn
unfogged unless their shader applies the fog itself with `Shaders/Unity/AgesSkyFog.hlsl`:

```hlsl
#include "Packages/com.twest.ages.sky/Shaders/Unity/AgesSkyFog.hlsl"
color.rgb = AgesSkyApplyFog(color.rgb, input.positionWS);
```

In Shader Graph, use a Custom Function node (File mode) on that file, function `AgesSkyFog`, inputs PositionWS and
Color (Vector3), output Out. The Height Fog inspector warns about late materials in the open scenes that do not
use it (also **Tools > AGES > Sky > Find Materials Without Fog**, or `SkyLateFogCheck.FindInOpenScenes()`).

## Map edges, horizon clouds and fog on the CPU

- **World boundary fog** (`AgesHeightFog.settings.boundary`): clear inside a horizontal box, rising over
  `falloffM` outside it to `densityPerM`, thinning with height above the fog's base. It is evaluated per pixel
  along each view ray, so the fog stays on the map edge wherever the camera is; it applies to surfaces, the sky,
  clouds and transparents that use `AgesSkyFog.hlsl`. Off by default.
  `boundary.horizonColor` (0..1) blends its colour from the height fog's in-scattering colour toward the
  atmosphere's horizon colour in each ray's direction (read from the sky-view LUT), so where it is opaque at the
  horizon it meets the sky above it, and horizon-faded clouds, without a darker band.
- **Cloud horizon fade** (`settings.cloudHorizonFadeDeg`): clouds within this angle of the horizon take the fog
  of a level ray of the same length, so from a high camera they fade into the ground fog instead of meeting it in
  a hard line. 0 (default) fogs clouds only along their own ray, as Unreal does.
- **CPU fog**: `SkyHaze.Opacity(settings, fogBaseY, from, to)` gives the opacity the shaders draw between two
  world points, for any slanted ray, with start, end and cutoff distances, maximum opacity and the boundary fog
  (not the volumetric froxels near the camera). Use it to fade transparents or place cameras.
