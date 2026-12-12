# AGES Ephem: notices

> **Independently maintained fork of Unreal Engine systems. Use requires accepting the Unreal Engine EULA, including royalties.**
> Not made, endorsed or supported by Epic Games. Unreal and Unreal Engine are trademarks of Epic Games, Inc.

| Part | Licence |
|---|---|
| The `ages_ephem` native library in `Plugins/` (links code from `native/systems/ephem/epic/`) | Unreal Engine EULA only, as a whole (`LICENSE-UnrealEngine-EULA.md`) |
| C# in `Runtime/`, `Editor/` and `Samples~/` | MIT, Copyright (c) Tanner West. Bindings over Epic-derived code must be released free, as source, if they are ever distributed (EULA section 4). |

A product built with this package is a Product under the Unreal Engine EULA: you must accept it, you owe Epic its
royalties, and a product with credits must include Epic's credit notice.

## Credits

- VSOP87 planetary theory: Bureau des Longitudes (P. Bretagnon, G. Francou).
- The VSOP87 code was adapted from Greg Miller's `vsop87-multilang`, released to the public domain by its author.
- The astronomical algorithms follow Jean Meeus, *Astronomical Algorithms*, and publications of the U.S. Naval
  Observatory (G. Kaplan; J. Hilton).
- The fast sun solver follows the NOAA solar position calculator.

No star catalogue, texture or other content asset ships with this package.
