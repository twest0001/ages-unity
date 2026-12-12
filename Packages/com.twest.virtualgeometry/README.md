# Virtual Geometry (`com.twest.virtualgeometry`)

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> This package contains only AGES's own code, MIT (`LICENSE.md`); it contains no code derived from Unreal Engine.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Clustered level of detail for URP: an editor builder cuts meshes into clusters with a LOD hierarchy, the GPU culls them (frustum and two-pass HZB occlusion), and a software and hardware rasteriser writes a visibility buffer that is resolved to URP Lit. VG instances cast shadows from their own clusters into URP's main-light cascades.

This is AGES's own code under the MIT licence (`LICENSE.md`). It contains no Unreal Engine code. The editor builder uses meshoptimizer 1.3 (MIT), vendored in `Native~/meshoptimizer/` and shipped as an editor-only plugin.

## Use

1. Add the **VirtualGeometry** renderer feature to your URP renderer.
2. Select a mesh and run **Assets > Virtual Geometry > Build From Selected Mesh**, then add a **Virtual Geometry Renderer** to each object that draws it.
3. Test scene: `Assets/VGSamples/TestScene/VGTestScene.unity`. Press **C** to switch VG on and off.

Design, validators and measured frame times: `docs/DESIGN.md` §9.

## Limits

- D3D12 is untested; the Windows plugin has not been loaded on Windows.
- Only the main directional light casts VG shadows. VG surfaces do not receive AGES virtual shadow map shadows yet.

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
