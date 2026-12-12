# xatlas (vendored, unmodified)

- Upstream: https://github.com/jpcy/xatlas, commit `f700c7790aaa030e794b52ba7791a05c085faf0c`.
- Archive SHA-256 `57b56dbedab3bf0a487e4c0ed3cc3fe79210d4a008d59a8326af59196a3487eb`.
- Vendored 2026-12-10: `source/xatlas/{xatlas.cpp,xatlas.h,xatlas_c.h}` and `LICENSE`. Files are never edited.
- Licence: MIT.
- Used by: the atlas method of UV unwrapping in `native/systems/geom`.
- Configured only by macros (`XA_MULTITHREADED=0`) and by `xatlas::SetAlloc` / `SetPrint`.
