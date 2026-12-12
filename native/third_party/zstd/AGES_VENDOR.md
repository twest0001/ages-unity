# zstd (vendored)

- Version: 1.5.7
- Source: https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
- sha256: `eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3` (matches the published `.sha256` file)
- Used under the **BSD licence option** of its dual BSD / GPL-2.0 licence (`LICENSE`; `COPYING` is kept as shipped but that option is not taken).
- Kept, unmodified: `lib/common/`, `lib/compress/`, `lib/decompress/`, `lib/zstd.h`, `lib/zstd_errors.h`, `LICENSE`, `COPYING`.
- Not vendored: `programs/`, `contrib/`, `lib/legacy/`, `lib/dictBuilder/`, `lib/deprecated/` and everything else.
- Build: only the `*.c` files, with `ZSTD_DISABLE_ASM`, no multithreading, no legacy formats, memory through `ages_host_api` (`native/systems/replay/CMakeLists.txt`).
