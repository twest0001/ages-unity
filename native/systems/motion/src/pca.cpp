// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/pca.hpp"

namespace ages {
namespace motion {

namespace {
constexpr uint32_t kMaxSweeps = 60;
inline double root(double x) { return __builtin_sqrt(x); }
inline double absd(double x) { return __builtin_fabs(x); }
}  // namespace

bool jacobi_eigen(Host host, double* a, uint32_t n, double* vectors, double* values)
{
    if (!a || !vectors || !values || !n) return false;
    Array<double> v(host, AGES_MEM_TEMP);
    Array<uint32_t> rank(host, AGES_MEM_TEMP);
    if (!v.resize(n * n) || !rank.resize(n)) return false;
    for (uint32_t i = 0; i < n; ++i) v[i * n + i] = 1.0;

    double total = 0.0;
    for (uint32_t i = 0; i < n * n; ++i) total += a[i] * a[i];
    const double tiny = total * 1e-28;

    for (uint32_t sweep = 0; sweep < kMaxSweeps; ++sweep) {
        double off = 0.0;
        for (uint32_t p = 0; p < n; ++p)
            for (uint32_t q = p + 1; q < n; ++q) off += a[p * n + q] * a[p * n + q];
        if (!(off > tiny)) break;
        for (uint32_t p = 0; p < n; ++p) {
            for (uint32_t q = p + 1; q < n; ++q) {
                const double apq = a[p * n + q];
                if (absd(apq) < 1e-300) continue;
                const double theta = (a[q * n + q] - a[p * n + p]) / (2.0 * apq);
                const double t = (theta >= 0.0 ? 1.0 : -1.0) / (absd(theta) + root(theta * theta + 1.0));
                const double c = 1.0 / root(t * t + 1.0);
                const double s = t * c;
                for (uint32_t k = 0; k < n; ++k) {
                    const double akp = a[k * n + p], akq = a[k * n + q];
                    a[k * n + p] = c * akp - s * akq;
                    a[k * n + q] = s * akp + c * akq;
                }
                for (uint32_t k = 0; k < n; ++k) {
                    const double apk = a[p * n + k], aqk = a[q * n + k];
                    a[p * n + k] = c * apk - s * aqk;
                    a[q * n + k] = s * apk + c * aqk;
                }
                for (uint32_t k = 0; k < n; ++k) {
                    const double vkp = v[k * n + p], vkq = v[k * n + q];
                    v[k * n + p] = c * vkp - s * vkq;
                    v[k * n + q] = s * vkp + c * vkq;
                }
            }
        }
    }

    // descending eigenvalue, ties by position
    for (uint32_t i = 0; i < n; ++i) rank[i] = i;
    for (uint32_t i = 1; i < n; ++i) {
        const uint32_t item = rank[i];
        const double key = a[item * n + item];
        uint32_t j = i;
        for (; j > 0 && a[rank[j - 1] * n + rank[j - 1]] < key; --j) rank[j] = rank[j - 1];
        rank[j] = item;
    }
    for (uint32_t r = 0; r < n; ++r) {
        const uint32_t c = rank[r];
        values[r] = a[c * n + c];
        for (uint32_t k = 0; k < n; ++k) vectors[r * n + k] = v[k * n + c];
    }
    return true;
}

bool pca_fit(Host host, const float* data, uint32_t count, uint32_t dims, uint32_t components, float* mean,
             float* projection)
{
    if (!data || !count || !dims || components > dims || !mean || !projection) return false;
    Array<double> m(host, AGES_MEM_TEMP), cov(host, AGES_MEM_TEMP), vec(host, AGES_MEM_TEMP),
        val(host, AGES_MEM_TEMP), centred(host, AGES_MEM_TEMP);
    if (!m.resize(dims) || !cov.resize(dims * dims) || !vec.resize(dims * dims) || !val.resize(dims) ||
        !centred.resize(dims))
        return false;
    for (uint32_t i = 0; i < count; ++i)
        for (uint32_t d = 0; d < dims; ++d) m[d] += data[uint64_t(i) * dims + d];
    for (uint32_t d = 0; d < dims; ++d) {
        m[d] /= count;
        mean[d] = float(m[d]);
    }
    for (uint32_t i = 0; i < count; ++i) {
        for (uint32_t d = 0; d < dims; ++d) centred[d] = data[uint64_t(i) * dims + d] - m[d];
        for (uint32_t p = 0; p < dims; ++p) {
            const double cp = centred[p];
            if (cp == 0.0) continue;
            for (uint32_t q = p; q < dims; ++q) cov[p * dims + q] += cp * centred[q];
        }
    }
    for (uint32_t p = 0; p < dims; ++p)
        for (uint32_t q = p; q < dims; ++q) {
            cov[p * dims + q] /= count;
            cov[q * dims + p] = cov[p * dims + q];
        }
    if (!jacobi_eigen(host, cov.data(), dims, vec.data(), val.data())) return false;
    for (uint32_t r = 0; r < components; ++r) {
        uint32_t big = 0;
        for (uint32_t d = 1; d < dims; ++d)
            if (absd(vec[r * dims + d]) > absd(vec[r * dims + big])) big = d;
        const double sign = vec[r * dims + big] < 0.0 ? -1.0 : 1.0;
        for (uint32_t d = 0; d < dims; ++d) projection[r * dims + d] = float(sign * vec[r * dims + d]);
    }
    return true;
}

void pca_project(const float* mean, const float* projection, uint32_t dims, uint32_t components,
                 const float* point, float* out)
{
    for (uint32_t r = 0; r < components; ++r) {
        const float* row = projection + uint64_t(r) * dims;
        float sum = 0.0f;
        for (uint32_t d = 0; d < dims; ++d) sum += row[d] * (point[d] - mean[d]);
        out[r] = sum;
    }
}

}  // namespace motion
}  // namespace ages
