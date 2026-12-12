// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Private/Solvers/Internal/MatrixBase.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "SparseMatrix.h"

namespace ages
{
namespace geom
{

// AGES: LU and QR removed (see MatrixSolver.h), and the debug name function
enum class EMatrixSolverType
{
	BICGSTAB /* Iterative Bi-conjugate gradient */,
	PCG /* Pre-conditioned conjugate gradient  - requires symmetric positive def.*/,
	LDLT /* Direct Cholesky, symmetric matrices */,
	FastestPSD /* Get the best available solver for the positive semidefinite matrix.*/,
};

class FMatrixSolverSettings
{
public:
	EMatrixSolverType  MatrixSolverType;

	// Used by iterative solvers
	int32  MaxIterations = 600;
	double Tolerance = 1e-4;
};



// Pure Virtual Base Class used to wrap Eigen Solvers.
class IMatrixSolverBase
{
public:
	typedef typename FSparseMatrixD::Scalar    ScalarType;
	typedef typename FSOAPositions::VectorType VectorType;
	typedef typename Eigen::Matrix<ScalarType, Eigen::Dynamic, 1>  RealVectorType;

	IMatrixSolverBase() {}
	virtual ~IMatrixSolverBase() = 0;
	virtual bool bIsIterative() const = 0;
	virtual void Solve(const RealVectorType& BVector, RealVectorType& SolVector) const = 0;
	virtual void Solve(const VectorType& BVector, VectorType& SolVector) const = 0;
	virtual void Solve(const FSOAPositions& BVectors, FSOAPositions& SolVectors) const = 0;

	virtual void SetUp(const FSparseMatrixD& Matrix, bool bIsSymmetric) = 0;
	//virtual void SetIterations(int32 MaxIterations) = 0;
	virtual void Reset() = 0;
	virtual bool bSucceeded() const = 0;
};

// Additional methods particular to the iterative solvers
class IIterativeMatrixSolverBase : public IMatrixSolverBase
{
public:
	IIterativeMatrixSolverBase() {}

	virtual ~IIterativeMatrixSolverBase() = 0;
	virtual void SetIterations(int32 MaxIterations) = 0;
	virtual void SetTolerance(double Tol) = 0;
	virtual void SolveWithGuess(const RealVectorType& GuessVector, const RealVectorType& BVector, RealVectorType& SolVector)  const = 0;
	virtual void SolveWithGuess(const VectorType& GuessVector, const VectorType& BVector, VectorType& SolVector)  const = 0;
	virtual void SolveWithGuess(const FSOAPositions& GuessVector, const FSOAPositions& BVector, FSOAPositions& SolVector)  const = 0;

};

}
}