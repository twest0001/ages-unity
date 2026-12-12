// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Private/Solvers/Internal/ConstrainedMeshSmoothers.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConstrainedMeshSmoothers.h"
#include "MatrixSolver.h"
#include "ConstrainedPoissonSolver.h"

using namespace ages::geom;

bool FBiHarmonicMeshSmoother::ComputeSmoothedMeshPositions(TArray<FVector3d>& UpdatedPositions)
{

	UpdateSolverConstraints();

	// Compute the source vector
	FSOAPositions SourceVector(InternalVertexCount);

	if (InternalVertexCount != VertexCount) // have boundary points
	{
		for (int32 dir = 0; dir < 3; ++dir)
		{
			SourceVector.Array(dir) = BoundaryOperator * BoundaryPositions.Array(dir);
		}
	}
	else
	{
		SourceVector.SetZero(InternalVertexCount);
	}

	// Solves the constrained system and updates the mesh 

	FSOAPositions SolutionVector(InternalVertexCount);

	bool bSuccess = ConstrainedSolver->Solve(SourceVector, SolutionVector);


	// Move any vertices to match bPostFix constraints

	UpdateWithPostFixConstraints(SolutionVector);

	// Allocate Position Buffer for random access writes
	int32 MaxVtxId = VtxLinearization.ToIndex().Num();
	UpdatedPositions.Empty(MaxVtxId);
	UpdatedPositions.AddUninitialized(MaxVtxId);

	// Export the computed internal positions:
	// Copy the results into the array of structs form.  
	// NB: this re-indexes so the results can be looked up using VtxId

	CopyInternalPositions(SolutionVector, UpdatedPositions);

	// Copy the boundary
	// NB: this re-indexes so the results can be looked up using VtxId
	CopyBoundaryPositions(UpdatedPositions);

	return bSuccess;
}






bool FCGBiHarmonicMeshSmoother::ComputeSmoothedMeshPositions(TArray<FVector3d>& UpdatedPositions)
{
	// NB: This conjugate gradient solver could be updated to use  solveWithGuess() method on the iterative solver

	UpdateSolverConstraints();

	// Compute the source vector
	FSOAPositions SourceVector(InternalVertexCount);

	if (InternalVertexCount != VertexCount) // have boundary points
	{
		for (int32 dir = 0; dir < 3; ++dir)
		{
			SourceVector.Array(dir) = BoundaryOperator * BoundaryPositions.Array(dir);
		}
	}
	else
	{
		SourceVector.SetZero(InternalVertexCount);
	}

	// Solves the constrained system and updates the mesh 

	// Solves the constrained system

	FSOAPositions SolutionVector(InternalVertexCount);

	bool bSuccess = ConstrainedSolver->Solve(SourceVector, SolutionVector);


	// Move any vertices to match bPostFix constraints

	UpdateWithPostFixConstraints(SolutionVector);

	// Allocate Position Buffer for random access writes
	int32 MaxVtxId = VtxLinearization.ToIndex().Num();
	UpdatedPositions.Empty(MaxVtxId);
	UpdatedPositions.AddUninitialized(MaxVtxId);

	// Export the computed internal postions:
	// Copy the results into the array of structs form.  
	// NB: this re-indexes so the results can be looked up using VtxId

	CopyInternalPositions(SolutionVector, UpdatedPositions);

	// Copy the boundary
	// NB: this re-indexes so the results can be looked up using VtxId
	CopyBoundaryPositions(UpdatedPositions);

	return bSuccess;
}

