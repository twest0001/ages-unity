# AGES Geometry

<!-- ages-legal-notice -->
> **Independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games.** Experimental release 0.1.0-experimental.
> Parts of this package are derived from Unreal Engine source and are licensed under the Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here). AGES's own code is MIT (`LICENSE.md`). A product built with the EULA-licensed parts is subject to the EULA, including Epic's royalty terms.
> **No representations or warranties.** The Unreal Engine technology in this package is provided "as is" and use is at your own risk. Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to the Unreal Engine technology, express or implied, including merchantability, fitness for a particular purpose, title and non-infringement, to the fullest extent permitted by law. If you ship this package's object code in a product, your end user licence must disclaim the same for the Unreal Engine technology (EULA section 4).

Mesh processing at edit time and at runtime: booleans, plane cuts, hole filling, welding, convex hulls,
simplification, remeshing, normals and tangents, UV unwrapping and packing, voxel tools, and ray,
closest-point and inside tests from jobs.

## Licence

| What | Licence |
|---|---|
| C# binding in this package (outside any `EpicDerived/` folder) | MIT (`LICENSE.md`). If it is ever distributed, EULA section 4 requires it to be free, in source. |
| Native system library (`ages_geom`), which contains code from `epic/` folders | Unreal Engine EULA only (`LICENSE-UnrealEngine-EULA.md`, shipped here) |

**Royalties** (EULA sections 21 and 22): a product built with this package is a Royalty Product. Epic is owed 5% of its gross
revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store products) and
calendar quarters in which the product grosses under $10,000.

**Credits** (EULA section 9(a)): a product with credits includes, with the current year for xxxx:

- "[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."
- "Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved."

`Window/AGES/About` shows all of this and records acceptance per project.

The library also contains Eigen (MPL-2.0, unmodified), xatlas (MIT) and MikkTSpace (zlib); see `third_party/` in the repository.

## Where things are

- `Window/AGES/Geometry Processing/Geometry Tools`, `Mesh Report`, `LOD Generator` (also on the AGES hub).
- `Tools/AGES/Geometry Processing/`: the same windows, and `Lightmap UVs` for the selection.
- `GameObject/AGES/Geometry Processing/`: a sliceable cube and a boolean brush.
- `Assets/Create/AGES/Geometry Processing/`: recipes and import rules.
- Components under `AGES/Geometry`: Mesh Source, Slicer, Boolean Brush.

See [Documentation~/geometry.md](Documentation~/geometry.md).

---

Status, known gaps and measured performance: `docs/STATUS.md` in the repository. Unity 6000.7.0f1 (URP) on Windows x64 and Linux x64; no macOS. Tested mainly on Linux; Windows status is in `docs/STATUS.md`.
