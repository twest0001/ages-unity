// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Principal components of row-major float data, by cyclic Jacobi rotations on
// the covariance matrix.
#ifndef AGES_MOTION_PCA_HPP
#define AGES_MOTION_PCA_HPP

#include <stdint.h>

#include "ages/core/array.hpp"

namespace ages {
namespace motion {

// Eigen decomposition of a symmetric n x n matrix (destroyed). `vectors` gets
// n eigenvectors as rows, `values` the eigenvalues, both by descending value.
bool jacobi_eigen(Host host, double* matrix, uint32_t n, double* vectors, double* values);

// mean[dims]; projection[components * dims] (orthonormal rows, descending
// variance, largest entry of each row positive). components <= dims.
bool pca_fit(Host host, const float* data, uint32_t count, uint32_t dims, uint32_t components, float* mean,
             float* projection);

// out[components] = projection * (point - mean).
void pca_project(const float* mean, const float* projection, uint32_t dims, uint32_t components,
                 const float* point, float* out);

}  // namespace motion
}  // namespace ages

#endif
