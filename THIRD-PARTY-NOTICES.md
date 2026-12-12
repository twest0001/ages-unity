# Third-party notices

AGES is an independently maintained fork of Unreal Engine systems, not affiliated with or endorsed by Epic Games. Code derived from Unreal Engine source is under the Unreal Engine EULA (`LICENSE-UnrealEngine-EULA.md`) and is not listed here. AGES's own code is MIT (`LICENSE`).

The libraries below are vendored unmodified (unless noted) with their own licence kept beside them. Their licences continue to apply to them.

| Component | Where | Licence | Used by |
|---|---|---|---|
| Eigen 3.4.0 | `native/third_party/eigen/` | MPL-2.0; a few files BSD, Apache-2.0 or MINPACK (`COPYING.*` there) | native math |
| xatlas | `native/third_party/xatlas/` | MIT, Copyright (c) 2018-2020 Jonathan Young | geometry (UV unwrap) |
| MikkTSpace | `native/third_party/mikktspace/` | zlib-style, Copyright (C) 2011 Morten S. Mikkelsen | geometry (tangents) |
| Animation Compression Library (ACL) 2.1.0 | `native/third_party/acl/` | MIT, Nicholas Frechette | animation |
| Realtime Math (RTM) 2.2.0 | `native/third_party/rtm/` | MIT, Nicholas Frechette | animation |
| Recast, Detour and DetourCrowd 1.6.0 | `native/third_party/recastnavigation/` | zlib, Copyright (c) 2009 Mikko Mononen | navigation |
| zstd 1.5.7 | `native/third_party/zstd/` | BSD (the BSD licence option of its dual licence) | replay |
| Bend Studio screen-space shadows | ported, with changes, into `native/systems/sslight/epic/`; licence in `native/third_party/bend_sss/` | Apache-2.0, Copyright 2023 Sony Interactive Entertainment | screen-space lighting |
| Separable SSS | in the shader `AgesSslightSubsurface.compute` (`com.twest.ages.sslight`) | BSD-style, Copyright (C) 2012 Jorge Jimenez and Diego Gutierrez | screen-space lighting |
| meshoptimizer 1.3 | `Packages/com.twest.virtualgeometry/Native~/meshoptimizer/` | MIT | virtual geometry builder |
| Unity audio plugin interface header | `Packages/com.twest.ages.audiograph/Native~/third_party/unity/` | MIT, Unity Technologies | audio graph |

MPL-2.0 files (Eigen) are included unmodified; their source is the files in this repository. The full licence texts are in the folders named above (`LICENSE`, `License.txt`, `COPYING*`), and `docs/SOURCES.md` records where each came from.

Unity packages and APIs (Burst, Collections, Mathematics, Netcode for GameObjects, URP and others) are not redistributed here; they are installed through Unity's Package Manager under Unity's licences.
