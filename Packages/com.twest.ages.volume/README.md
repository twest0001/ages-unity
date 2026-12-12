# AGES Volumetrics (`com.twest.ages.volume`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Sparse volume textures and ray-marched volumes for URP. Design:
`docs/systems/volume/DESIGN.md`.

**State: built, tested and demonstrated.** Native tests (2 of 2, also under ASan and UBSan) and header checks
pass; the Linux and Windows libraries are installed in `Plugins/`. The last Unity batch run passed three EditMode tests
(`Tests/Editor`) and the shader gate (5 compute kernels and the composite compile for Vulkan). The demo's picture
checks and video (`Assets/AgesVolumeDemo`: three instances drawn, feature on/off changes the picture) passed when the
system was first built and were not rerun for this release. Not run: D3D11 or D3D12, a
Windows editor.

The renderer feature has temporal accumulation on by default (`temporalAccumulation`, weight 0.1: jittered
rays, reprojected history, variance clip), a cubic filter on the cached lighting (`antiAlias`, on) and an
optional 3x3 soften of the composite (`softenComposite`, off). Streaming keeps a per-frame tile budget
(`streamingBudgetScale`) and requests the next two keyframes of an animated volume early.

## Use

1. Cook a volume: **Window > AGES > Volumetrics > Volume Importer**.
2. **GameObject > AGES > Volumetrics > Sparse Volume**, then assign the asset. The Ages Volumetrics Feature is added to the URP renderer on its own.
3. **Window > AGES > Volumetrics > Volume Debugger** shows streaming and the last frame.

## Not done

Single scattering only (dense smoke looks grey); the lighting cache holds the brightest light's
transmittance only; no volume shadows on surfaces or between volumes, no `sky` integration, no `.vdb` import,
no depth-aware upsample for the lower presets, no use of a volume's own velocity for reprojection. Only
density is exercised (the emission path is untested). No PlayMode tests. All atlas pools have a fixed size of
16^3 tiles.

## Presets

Presets add a ready-made, editable setup to the open scene in one click, as one Undo step. Open them from **GameObject > AGES > Volumetrics**, the **Presets** dropdown with **Add to scene** on this system's row in the AGES Hub. Generated assets go to the AGES generated-files folder (`Volumetrics`, see Project Settings > AGES).

| Preset | Medium |
|---|---|
| Smoke Puff | A 3 m ball of grey smoke. |
| Smoke Column | A tall column of dark smoke that widens as it rises. |
| Haze Bank | A wide, thin bank of pale haze. |

Each cooks its density into a sparse volume asset.

