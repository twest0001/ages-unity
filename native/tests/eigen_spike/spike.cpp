// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Eigen link spike (docs/systems/geom/DESIGN.md section 11.2): a shared library
// with the solver types the surface ops use, linked like a system library
// (-nostdlib++ -z defs, portcore's operator new/delete stubs, no exceptions).
// SparseLU and SparseQR are absent on purpose: both keep their error message in
// a std::string (SparseLU also builds it with std::ostringstream), which needs
// libstdc++, so surface code must not instantiate them.
#include <Eigen/Core>
#include <Eigen/Dense>
#include <Eigen/IterativeLinearSolvers>
#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>

#include <math.h>

#include "ages/ages_abi.h"
#include "ages/portcore/platform.hpp"

namespace {

typedef Eigen::SparseMatrix<double> Sparse;

// 5-point Laplacian on a side x side grid, plus a shift that makes it definite.
Sparse laplacian(int side)
{
    const int n = side * side;
    Eigen::Matrix<Eigen::Triplet<double>, Eigen::Dynamic, 1> t(5 * n);
    int used = 0;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const int i = y * side + x;
            t[used++] = Eigen::Triplet<double>(i, i, 4.01);
            if (x > 0) t[used++] = Eigen::Triplet<double>(i, i - 1, -1.0);
            if (x + 1 < side) t[used++] = Eigen::Triplet<double>(i, i + 1, -1.0);
            if (y > 0) t[used++] = Eigen::Triplet<double>(i, i - side, -1.0);
            if (y + 1 < side) t[used++] = Eigen::Triplet<double>(i, i + side, -1.0);
        }
    }
    Sparse m(n, n);
    m.setFromTriplets(t.data(), t.data() + used);
    m.makeCompressed();
    return m;
}

template <class Solver>
double solve_residual(const Sparse& a, const Eigen::VectorXd& b)
{
    Solver solver;
    solver.compute(a);
    if (solver.info() != Eigen::Success) return 1e30;
    const Eigen::VectorXd x = solver.solve(b);
    if (solver.info() != Eigen::Success) return 1e30;
    return (a * x - b).norm() / b.norm();
}

}  // namespace

// Writes the relative residuals of the three solvers. side = 32 gives n = 1024.
#ifdef _WIN32
#define SPIKE_EXPORT __declspec(dllexport)
#else
#define SPIKE_EXPORT __attribute__((visibility("default")))
#endif
extern "C" SPIKE_EXPORT int eigen_spike(const ages_host_api* host, int side, double out[3])
{
    ages::portcore::set_host(host);
    {
        Eigen::Matrix3d m;
        m << 4, 1, 0, 1, 3, 1, 0, 1, 2;
        const Eigen::Vector3d rhs(1, 2, 3);
        const Eigen::Vector3d x = m.ldlt().solve(rhs);
        out[0] = (m * x - rhs).norm() / rhs.norm();

        const Sparse a = laplacian(side);
        Eigen::VectorXd b(a.rows());
        for (int i = 0; i < b.size(); ++i) b[i] = 1.0 + (i % 7);
        out[1] = solve_residual<Eigen::SimplicialLDLT<Sparse> >(a, b);
        out[2] = solve_residual<Eigen::BiCGSTAB<Sparse, Eigen::IncompleteLUT<double> > >(a, b);
    }
    ages::portcore::set_host(nullptr);
    return 0;
}
