# Eigen (vendored, unmodified)

- Upstream: https://gitlab.com/libeigen/eigen, tag `3.4.0` (commit `3147391d946bb4b6c68edd901f2add6ac1f31f8c`).
- Archive: `eigen-3.4.0.tar.gz`, SHA-256 `8586084f71f9bde545ee7fa6d00288b264a2b7ac3607b974e54d13e7162c1c72`.
- Vendored 2026-12-10: the `Eigen/` directory and `COPYING.{README,MPL2,BSD,APACHE,MINPACK}`. Not vendored:
  `unsupported/`, tests, docs, and `COPYING.{GPL,LGPL}` (no vendored file is under them).
- Licence: MPL-2.0, with some files under BSD, Apache-2.0 or MINPACK. Files are never edited.
- Used by: `native/systems/geom` (the 3x3 LDLT of the attribute quadric, and the sparse solvers behind conformal and
  spectral UV unwrapping).

## How it is compiled

- `-DEIGEN_MPL2_ONLY -DEIGEN_NO_DEBUG -fno-exceptions -fno-rtti`; on GCC also `-Wno-alloc-size-larger-than`
  (a false positive once Eigen's allocation is inlined).
- No `Eigen::SparseLU` and no `Eigen::SparseQR`: both keep their error message in a `std::string` (SparseLU also uses
  `std::ostringstream`), so instantiating them needs libstdc++. `SimplicialLDLT`, `BiCGSTAB` with `IncompleteLUT`,
  `ConjugateGradient` and the dense solvers link without it.
- Eigen 3.4 has no allocator hook: dynamic matrices call libc `malloc`, `calloc`, `realloc` and `free` directly, so that
  memory bypasses the host allocator's accounting (documented exception, DESIGN.md section 11.2). `new[]` goes to the
  host through portcore's stubs.
- Link check: `distrobox enter ages-build -- bash native/tests/eigen_spike/run.sh`.
