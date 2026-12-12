# Notices and licences

**AGES (Awesome Game Engine Systems) is an independently maintained fork of Unreal Engine systems**, packaged as native libraries with a Unity binding. It is not made, endorsed or supported by Epic Games. Unreal and Unreal Engine are trademarks of Epic Games, Inc.

| Code | Licence |
|---|---|
| `native/epic/**`, `native/systems/*/epic/**`, `Packages/*/**/EpicDerived/**` | Derived from Unreal Engine 5.9+ source. **Unreal Engine EULA only** (`LICENSE-UnrealEngine-EULA.md`). Never MIT. Epic's notices are kept in each file. |
| Native libraries that link any of the folders above (binaries) | Unreal Engine EULA, as a whole |
| C# bindings in `Packages/com.twest.ages*/` outside `EpicDerived/` | MIT (`LICENSE`). Bindings over Epic-derived code **must be released free, as source**, if they are ever distributed (EULA section 4): they can never be sold or closed. |
| Everything else that is AGES's own (ABI headers, loader, core, CLI host, scripts, docs, virtual geometry) | MIT, Copyright (c) Tanner West (`LICENSE`) |
| Vendored third-party code | Its own licence, kept beside it (`docs/SOURCES.md`) |

Third-party code vendored under `native/third_party/` (unmodified upstream, licence kept beside each):

- Eigen 3.4.0, MPL-2.0 (some files BSD, Apache-2.0 or MINPACK): `native/third_party/eigen/`.
- xatlas, Copyright (c) 2018-2020 Jonathan Young, MIT: `native/third_party/xatlas/`.
- MikkTSpace, Copyright (C) 2011 Morten S. Mikkelsen, zlib-style: `native/third_party/mikktspace/`.
- ACL 2.1.0 and RTM 2.2.0 (Nicholas Frechette), MIT: `native/third_party/acl/`, `native/third_party/rtm/` (animation).
- Recast, Detour and DetourCrowd 1.6.0, Copyright (c) 2009 Mikko Mononen, zlib: `native/third_party/recastnavigation/` (navigation).
- zstd 1.5.7, used under its BSD licence option: `native/third_party/zstd/` (replay).
- Bend Studio screen-space shadows, Copyright 2023 Sony Interactive Entertainment, Apache-2.0: ported (modified) into `native/systems/sslight/epic/`, licence in `native/third_party/bend_sss/`.
- Separable SSS (BSD-style), in the sslight shader `AgesSslightSubsurface.compute`. Uses Separable SSS. Copyright (C) 2012 by Jorge Jimenez and Diego Gutierrez.

Vendored elsewhere: meshoptimizer 1.3 (MIT) in `Packages/com.twest.virtualgeometry/Native~/meshoptimizer/`, and Unity's MIT `AudioPluginInterface.h` in `Packages/com.twest.ages.audiograph/Native~/third_party/`.

Credits for the ephemeris (`native/systems/ephem/epic/`): VSOP87 theory by the Bureau des Longitudes; VSOP87 code adapted from Greg Miller's public-domain `vsop87-multilang`; algorithms after Meeus, Kaplan (USNO) and Hilton (USNO); fast sun solver after the NOAA solar calculator.

**What ships in the Unity packages:** native Unreal-derived code only as compiled libraries (`Plugins/<OS>/x86_64/`); the Unreal-derived C# and HLSL in `EpicDerived/` folders as source, because Unity compiles it.

**If you build a product with the EULA-licensed parts:** you must accept the Unreal Engine EULA, your product is a Product under it, and you owe Epic its royalties (5% of gross revenue after the first $1,000,000 lifetime gross of that product, as AGES reads the EULA; the EULA text is the authority). If your product has credits, it must include Epic's credit notice.

**No representations or warranties.** The Unreal Engine technology in AGES is provided "as is". Epic Games, its affiliates and licensors, and the authors of AGES disclaim all representations, warranties, conditions and liabilities related to it, to the fullest extent permitted by law. An end user licence for a product that embeds its object code must disclaim the same.

The full list of vendored third-party code and licences is in `THIRD-PARTY-NOTICES.md`.
