// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Private/Solvers/Internal/MeshUVSolver.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshUVSolver.h"

#include "Solvers/MatrixInterfaces.h"
#include "Solvers/LaplacianMatrixAssembly.h"
#include "PowerMethodSolver.h"
#include "MatrixSolver.h"
#include "MeshBoundaryLoops.h"
#include "MeshQueries.h"

using namespace ages::geom;

using ScalarT = FSparseMatrixD::Scalar;
using MatrixTripletT = Eigen::Triplet<ScalarT>;

//
// Extension of TSparseMatrixAssembler suitable for eigen sparse matrix,
// that stores each element twice. The DNCP linear system is 2Vx2V for a mesh with
// V vertices, ie a block matrix [ [X;0] , [0;Y] ], where X and Y are copies of the
// Cotan-Laplacian matrix. So in the AddEntryFunc below when we get a new entry we
// store it in both locations.
//
class FEigenDNCPSparseMatrixAssembler : public UE::Solvers::TSparseMatrixAssembler<double>
{
public:
	
	FEigenDNCPSparseMatrixAssembler(const int32 InNumVert)
	{
		NumVert = InNumVert;

		Matrix = MakeUnique<FSparseMatrixD>(2 * NumVert, 2 * NumVert);

		ReserveEntriesFunc = [this](int32 NumElements)
		{
			EntryTriplets.Reserve(NumElements);
		};

		AddEntryFunc = [this](int32 RowIdx, int32 ColIdx, double Value)
		{
			// set upper-left block value
			EntryTriplets.Add(MatrixTripletT(RowIdx, ColIdx, Value));
			// set lower-right block value
			EntryTriplets.Add(MatrixTripletT(NumVert + RowIdx, NumVert + ColIdx, Value));
		};

		AddEntriesFunc = [this](const FTupleData* Data, int32 NumData)
		{
			for (int32 Index = 0; Index < NumData; Index++)
			{
				// set upper-left block value
				EntryTriplets.Add(MatrixTripletT(Data[Index].I, Data[Index].J, Data[Index].Value));
				// set lower-right block value
				EntryTriplets.Add(MatrixTripletT(NumVert + Data[Index].I, NumVert + Data[Index].J, Data[Index].Value));
			}
		};
	}

	void ExtractResult(FSparseMatrixD& Result)
	{
		Matrix->setFromTriplets(EntryTriplets.GetData(), EntryTriplets.GetData() + EntryTriplets.Num());
		Matrix->makeCompressed();
		Result.swap(*Matrix);
	}

public:

	TUniquePtr<FSparseMatrixD> Matrix;
	TArray<MatrixTripletT> EntryTriplets; // AGES: was std::vector

	int32 NumVert;
};


//
// FConstrainedMeshUVSolver
//

FConstrainedMeshUVSolver::FConstrainedMeshUVSolver(const FDynamicMesh3& DynamicMesh)
:
IConstrainedMeshUVSolver(), Mesh(DynamicMesh)
{
	// compute linearization so we can store constraints at linearized indices
	VtxLinearization.Reset(DynamicMesh, false);
}


void FConstrainedMeshUVSolver::AddConstraint(const int32 VtxId, const double Weight, const FVector2d& Pos, const bool bPostFix)
{
	if ( ensure(VtxLinearization.IsValidId(VtxId)) == false) return;
	int32 Index = VtxLinearization.GetIndex(VtxId);

	FUVConstraint NewConstraint;
	NewConstraint.ElementID = VtxId;
	NewConstraint.ConstraintIndex = Index;
	NewConstraint.Position = Pos;
	NewConstraint.Weight = Weight;
	NewConstraint.bPostFix = bPostFix;

	ConstraintMap.Add(Index, NewConstraint);

	bConstraintPositionsDirty = true;
	bConstraintWeightsDirty = true;
}


bool FConstrainedMeshUVSolver::UpdateConstraintPosition(const int32 VtxId, const FVector2d& NewPosition, const bool bPostFix)
{
	if (ensure(VtxLinearization.IsValidId(VtxId)) == false) return false;
	int32 Index = VtxLinearization.GetIndex(VtxId);

	FUVConstraint* Found = ConstraintMap.Find(Index);
	if (ensure(Found != nullptr))
	{
		Found->Position = NewPosition;
		Found->bPostFix = bPostFix;
		bConstraintPositionsDirty = true;
		return true;
	}
	return false;
}


bool FConstrainedMeshUVSolver::UpdateConstraintWeight(const int32 VtxId, const double NewWeight)
{
	if (ensure(VtxLinearization.IsValidId(VtxId)) == false) return false;
	int32 Index = VtxLinearization.GetIndex(VtxId);

	FUVConstraint* Found = ConstraintMap.Find(Index);
	if ( ensure(Found != nullptr) )
	{
		Found->Weight = NewWeight;
		bConstraintWeightsDirty = true;
		return true;
	}
	return false;
}


bool FConstrainedMeshUVSolver::IsConstrained(const int32 VtxId) const
{
	if (VtxLinearization.IsValidId(VtxId) == false) return false;
	int32 Index = VtxLinearization.GetIndex(VtxId);
	return ConstraintMap.Contains(Index);
}


void FConstrainedMeshUVSolver::ClearConstraints()
{ 
	ConstraintMap.Empty();
	bConstraintPositionsDirty = true;
	bConstraintWeightsDirty = true;
}


//
//  FConformalMeshUVSolver
//

void FConformalMeshUVSolver::ConstructVectorAreaMatrix(FSparseMatrixD& OutAreaMatrix) 
{
	const int32 NumVert = VtxLinearization.NumVerts();
	 
	FMeshBoundaryLoops Loops(&Mesh, true);	

	// Compute how many matrix entries to expect 
	int32 NumTripletEntries = 0; 
	for (const FEdgeLoop& Loop : Loops.Loops)
	{
		NumTripletEntries += 4*Loop.GetVertexCount(); // 4 entries per loop edge
	}	

	TArray<MatrixTripletT> Triplets; // AGES: was std::vector
	Triplets.Reserve(NumTripletEntries);

	for (FEdgeLoop& Loop : Loops.Loops)
	{
		const int32 NumLoopVert = Loop.GetVertexCount();
		for (int32 Idx = 0; Idx < NumLoopVert; ++Idx)
		{
			// Directed edge is [EdgeVertex1, EdgeVertex2] with UVs [(U1,V1), (U2,V2)]
			// Note we are reversing the direction of the edge to handle UE mesh orientation.
			// Otherwise our Area matrix will be the negative of the correct Area matrix.
			const int32 EdgeVertex1 = Loop.Vertices[(Idx + 1) % NumLoopVert];
			const int32 EdgeVertex2 = Loop.Vertices[Idx];
			
			const int32 U1 = VtxLinearization.GetIndex(EdgeVertex1);
			const int32 V1 = U1 + NumVert;
			
			const int32 U2 = VtxLinearization.GetIndex(EdgeVertex2);
			const int32 V2 = U2 + NumVert;

			Triplets.Add(MatrixTripletT(U1, V2, 1));
			Triplets.Add(MatrixTripletT(U2, V1, -1));
			
			// Make it symmetric
			Triplets.Add(MatrixTripletT(V2, U1, 1));
			Triplets.Add(MatrixTripletT(V1, U2, -1));
		}
	}

	OutAreaMatrix.resize(2 * NumVert, 2 * NumVert);
	OutAreaMatrix.setFromTriplets(Triplets.GetData(), Triplets.GetData() + Triplets.Num());
}


void FConformalMeshUVSolver::ConstructWeightedVectorAreaMatrix(FSparseMatrixD& OutAreaMatrix,
															   double& OutMaxTriArea,
											  				   const double InSmallTriangleArea) 
{
	const int32 NumVert = VtxLinearization.NumVerts();
	
	TArray<MatrixTripletT> Triplets; // AGES: was std::vector

	const int32 NumTripletEntries = 4*3*Mesh.TriangleCount(); // 4 entries for each of the 3 edges of each triangle
	Triplets.Reserve(NumTripletEntries);

	// Compute the areas of all triangles and find max.
	// At the same time cache the results to be used later
	TArray<double> TriAreasArray;
	TriAreasArray.SetNum(Mesh.MaxTriangleID());
	OutMaxTriArea = -1;
	for (const int32 TriId : Mesh.TriangleIndicesItr()) 
	{
		const double TriArea = Mesh.GetTriArea(TriId);
		OutMaxTriArea = FMathd::Max(OutMaxTriArea, TriArea);
		TriAreasArray[TriId] = TriArea;
	}

	for (const int32 TriId : Mesh.TriangleIndicesItr()) 
	{
		const FIndex3i TriVert = Mesh.GetTriangle(TriId);
		
		double TriArea = TriAreasArray[TriId];

		if (TriArea < InSmallTriangleArea) 
		{
			TriArea = InSmallTriangleArea;
		}

		// Normalize all area values with respect to the largest area among all triangles.
		// This helps with the numerics being affected by the mesh scale and doesn't affect 
		// the result of the solve.
		TriArea /= OutMaxTriArea;
		
		const double Value = 1.0/TriArea;

		// Iterator over each edge of the triangle
		for (int32 VertIndex = 0; VertIndex < 3; ++VertIndex) 
		{
			// Directed edge is [EdgeVertex1, EdgeVertex2] with UVs [(U1,V1), (U2,V2)]
			// Note we are reversing the direction of the edge to handle UE mesh orientation.
			// Otherwise our Area matrix will be the negative of the correct Area matrix.
			const int32 EdgeVertex1 = TriVert[(VertIndex + 1) % 3];
			const int32 EdgeVertex2 = TriVert[VertIndex];

			const int32 U1 = VtxLinearization.GetIndex(EdgeVertex1);
			const int32 V1 = U1 + NumVert;
			
			const int32 U2 = VtxLinearization.GetIndex(EdgeVertex2);
			const int32 V2 = U2 + NumVert;
	
			Triplets.Add(MatrixTripletT(U1, V2,  Value));
			Triplets.Add(MatrixTripletT(V1, U2, -Value));

			// Make it symmetric
			Triplets.Add(MatrixTripletT(V2, U1,  Value));
			Triplets.Add(MatrixTripletT(U2, V1, -Value));
		}
	}

	OutAreaMatrix.resize(2 * NumVert, 2 * NumVert);
	OutAreaMatrix.setFromTriplets(Triplets.GetData(), Triplets.GetData() + Triplets.Num());
}


void FConformalMeshUVSolver::ConstructConformalEnergyMatrix(FSparseMatrixD& OutConfromalEnergy,
															const bool bInAreaWeighted, 
															const double InSmallTriangleArea,
															FSparseMatrixD* OutCotangentMatrix,
															FSparseMatrixD* OutAreaMatrix)
{
	using namespace UE::MeshDeformation;

	const int32 NumVerts = VtxLinearization.NumVerts();
	
	// Construct 2Nx2N system that includes both X and Y values for UVs. We will use block form [X, 0; 0, Y]
	FEigenDNCPSparseMatrixAssembler DNCPLaplacianAssembler(NumVerts);

	ConstructFullCotangentLaplacian<double>(Mesh,
											VtxLinearization, 
											DNCPLaplacianAssembler, 
											bInAreaWeighted ? ECotangentWeightMode::TriangleArea : ECotangentWeightMode::ClampedMagnitude,
											ECotangentAreaMode::NoArea);
	
	FSparseMatrixD CotangentMatrixLocal;
	FSparseMatrixD* CotangentMatrix = OutCotangentMatrix == nullptr ? &CotangentMatrixLocal : OutCotangentMatrix;
	DNCPLaplacianAssembler.ExtractResult(*CotangentMatrix);
	
	FSparseMatrixD AreaMatrixLocal;
	FSparseMatrixD* AreaMatrix = OutAreaMatrix == nullptr ? &AreaMatrixLocal : OutAreaMatrix;

	
	// we want diagonal of the CotangentMatrix to be positive, so that sign of quadratic form is the same as
	// the area matrix (which is a positive area)
	if (bInAreaWeighted) 
	{
		double MaxTriArea;
		ConstructWeightedVectorAreaMatrix(*AreaMatrix, MaxTriArea, InSmallTriangleArea);
		
		OutConfromalEnergy = -MaxTriArea*(*CotangentMatrix) - *AreaMatrix;
	}
	else 
	{
		ConstructVectorAreaMatrix(*AreaMatrix); 
		
		OutConfromalEnergy = -1*(*CotangentMatrix) - *AreaMatrix;
	}
}


//
// FLeastSquaresConformalMeshUVSolver
//

void FLeastSquaresConformalMeshUVSolver::ConstructSystemMatrices(FSparseMatrixD& OutSystemMatrix)
{
	const int32 NumVerts = VtxLinearization.NumVerts();
	
	ConstructConformalEnergyMatrix(OutSystemMatrix);

	// AGES: pinned vertices are eliminated in SolveParameterization, which keeps
	// the matrix symmetric
	
	OutSystemMatrix.makeCompressed();
}

bool FLeastSquaresConformalMeshUVSolver::SolveParameterization(const FSparseMatrixD& InSystemMatrix, 
															   const EMatrixSolverType InSolverType,
															   FColumnVectorD& OutSolution)
{
	const int32 NumVerts = VtxLinearization.NumVerts();
	
	// AGES: remove the pinned rows and columns (Unreal Engine replaces only the
	// rows by identity rows and solves the unsymmetric system by LU). The
	// pinned columns move to the right hand side; the solution is the same.
	FColumnVectorD Pinned(2 * NumVerts);
	Pinned.setZero();
	TArray<uint8> IsPinned;
	IsPinned.SetNumZeroed(2 * NumVerts);
	for (const TPair<int32, FUVConstraint>& ElemPair : ConstraintMap)
	{
		const int32 RowIdx = ElemPair.Value.ConstraintIndex;

		Pinned(RowIdx) = ElemPair.Value.Position.X;
		Pinned(RowIdx + NumVerts) = ElemPair.Value.Position.Y;
		IsPinned[RowIdx] = 1;
		IsPinned[RowIdx + NumVerts] = 1;
	}

	FSparseMatrixD Reduced = InSystemMatrix;
	Reduced.prune([&IsPinned](const Eigen::Index Row, const Eigen::Index Col, const double&)
	{
		return !IsPinned[static_cast<int32>(Row)] && !IsPinned[static_cast<int32>(Col)];
	});
	for (int32 Idx = 0; Idx < 2 * NumVerts; ++Idx)
	{
		if (IsPinned[Idx])
		{
			Reduced.coeffRef(Idx, Idx) = 1.0;
		}
	}
	Reduced.makeCompressed();

	// create a suitable matrix solver
	TUniquePtr<IMatrixSolverBase> MatrixSolver = ConstructMatrixSolver(InSolverType);
	MatrixSolver->SetUp(Reduced, true);
	if (MatrixSolver->bSucceeded() == false)  // check that the factorization succeeded 
	{
		return false;
	}

	// set the constraint positions in the RHS
	FColumnVectorD RHSVector = -(InSystemMatrix * Pinned);
	for (int32 Idx = 0; Idx < 2 * NumVerts; ++Idx)
	{
		if (IsPinned[Idx])
		{
			RHSVector(Idx) = Pinned(Idx);
		}
	}

	// solve the linear system
	OutSolution.resize(2 * NumVerts, 1);
	MatrixSolver->Solve(RHSVector, OutSolution);
	const bool bSuccess = MatrixSolver->bSucceeded();

	return bSuccess;
}


bool FLeastSquaresConformalMeshUVSolver::SolveUVs(const FDynamicMesh3* InMeshPtr /*ignored*/, TArray<FVector2d>& OutUVBuffer)
{
	// InMeshPtr and Mesh class member variable should be the same meshes.
	checkSlow(InMeshPtr->IsSameAs(Mesh, FDynamicMesh3::FSameAsOptions()));

	// build DNCP system
	FSparseMatrixD SystemMatrix;
	ConstructSystemMatrices(SystemMatrix);

	// Transfer to solver and solve
	FColumnVectorD Solution;
	// AGES: no QR fallback; the caller handles failure
	const bool bSolveOK = SolveParameterization(SystemMatrix, EMatrixSolverType::LDLT, Solution) && Solution.allFinite();
	
	OutUVBuffer.SetNum(Mesh.MaxVertexID());
	if (bSolveOK) 
	{
		// Copy back to input buffer
		const int32 NumVerts = VtxLinearization.NumVerts();
		for (int32 Idx = 0; Idx < VtxLinearization.NumVerts(); ++Idx)
		{
			const int32 VertexID = VtxLinearization.GetId(Idx);
			OutUVBuffer[VertexID] = FVector2d(Solution(Idx), Solution(Idx + NumVerts)); //Solution[Idx];
		}
	}
	else 
	{
		// TODO: This should be deleted, the caller of the method should handle the case if SolveUVs returns false.
		// Keeping this for now for the backwards compatibility
		for (int32 Idx = 0; Idx < VtxLinearization.NumVerts(); ++Idx)
		{
			const int32 VertexID = VtxLinearization.GetId(Idx);
			OutUVBuffer[VertexID] = FVector2d::Zero();
		}
	}

	return bSolveOK;
}


//
// FSpectralConformalMeshUVSolver
//

void FSpectralConformalMeshUVSolver::ConstructSystemMatrices(FSparseMatrixD& OutConformalEnergy,
															 FSparseMatrixD& OutMatrixB,
															 FSparseMatrixD& OutMatrixE)
{
	using namespace UE::MeshDeformation;

	const int32 NumVerts = VtxLinearization.NumVerts();

	// Ensures that we are using the same area floor value as UE::MeshDeformation::CotanTriangleData::Initialize
	// method which computes cotangent entries for the Laplacian matrix.
	const double SmallTriangleArea = UE::MeshDeformation::CotanTriangleData::SmallTriangleArea;
	ConstructConformalEnergyMatrix(OutConformalEnergy, bPreserveIrregularity, SmallTriangleArea);
	OutConformalEnergy.makeCompressed();

	// construct matrix B
	const int32 NumBndrVerts = ConstraintMap.Num();
	TArray<MatrixTripletT> TripletsB; // AGES: was std::vector	
	TripletsB.Reserve(2*NumBndrVerts);

	for (const TPair<int32, FUVConstraint>& ElemPair : ConstraintMap)
	{
		const int32 RowIdx = ElemPair.Value.ConstraintIndex;
		checkSlow(RowIdx < NumVerts);

		TripletsB.Add(MatrixTripletT(RowIdx, RowIdx, 1.0));
		TripletsB.Add(MatrixTripletT(RowIdx + NumVerts, RowIdx + NumVerts, 1.0));
	}

	OutMatrixB = FSparseMatrixD(2*NumVerts, 2*NumVerts); 
	OutMatrixB.setFromTriplets(TripletsB.GetData(), TripletsB.GetData() + TripletsB.Num());
	OutMatrixB.makeCompressed();
		
	// construct matrix E
	TArray<MatrixTripletT> TripletsE; // AGES: was std::vector
	TripletsE.Reserve(2*NumBndrVerts);

	const ScalarT SqrtBndrNum = 1.0/FMath::Sqrt(static_cast<ScalarT>(NumBndrVerts));		
	for (const TPair<int32, FUVConstraint>& ElemPair : ConstraintMap)
	{
		const int32 RowIdx = ElemPair.Value.ConstraintIndex;

		TripletsE.Add(MatrixTripletT(RowIdx, 0, SqrtBndrNum));
		TripletsE.Add(MatrixTripletT(RowIdx + NumVerts, 1, SqrtBndrNum)) ;
	}
	
	OutMatrixE = FSparseMatrixD(2*NumVerts, 2); 
	OutMatrixE.setFromTriplets(TripletsE.GetData(), TripletsE.GetData() + TripletsE.Num());
	OutMatrixE.makeCompressed();
}


bool FSpectralConformalMeshUVSolver::SolveParameterization(const FSparseMatrixD& InSystemMatrix,
														   const FSparseMatrixD& InMatrixB,
														   const FSparseMatrixD& InMatrixE,
														   FColumnVectorD& OutSolution)
{	
	static constexpr FSparseMatrixD::Scalar Eps = 1e-8;
	FSparseMatrixD IdentityMat(InSystemMatrix.rows(), InSystemMatrix.cols());
	IdentityMat.setIdentity();
	
	// Make sure we are working with a PSD matrix
	FSparseMatrixD SystemMatrixPSD = InSystemMatrix + Eps * IdentityMat;
	
	// Setup a custom matrix operator to avoid the expensive computation of the large dense matrix E*E^T and avoid 
	// turning (B-E*E^T)*x into a dense matrix-vector product.
	FPowerMethod::MatrixOperator OpMatrixB;
	OpMatrixB.Product = [&InMatrixB, &InMatrixE](const FPowerMethod::RealVectorType& InVector, 
												 FPowerMethod::RealVectorType& OutVector)
	{
		FPowerMethod::RealVectorType EEVector = (InMatrixE.transpose() * InVector).eval();
		OutVector = InMatrixB * InVector - InMatrixE * EEVector;
	};

	// User-specified solver parameters
	FPowerMethod::Parameters Parms;
	Parms.Tolerance = 1e-10;
	
	// check if we need to set a custom starting vector
	if (InitialUVs.IsSet() && ensure(InitialUVs.GetValue().Num() == Mesh.MaxVertexID())) 
	{
		const int32 NumVerts = VtxLinearization.NumVerts();

		FPowerMethod::RealVectorType InitialSolution;
		InitialSolution.resize(2*NumVerts);
		
		for (int32 Idx = 0; Idx < NumVerts; ++Idx)
		{
			const int32 VertexID = VtxLinearization.GetId(Idx);
			InitialSolution(Idx) = InitialUVs.GetValue()[VertexID].X;
			InitialSolution(Idx + NumVerts) = InitialUVs.GetValue()[VertexID].Y;
		}
		Parms.InitialSolution = InitialSolution;
	}
	else if (RandomStream.IsSet()) 
	{
		const int32 NumVerts = VtxLinearization.NumVerts();
		FPowerMethod::RealVectorType InitialSolution;
        RandomDenseMatrix(InitialSolution, 2*NumVerts, 1, RandomStream.GetValue());
		Parms.InitialSolution = InitialSolution;
	}
	
	FPowerMethod::ScalarType EigenValue;
	FPowerMethod::RealVectorType EigenVector;
	TUniquePtr<FPowerMethod> PMSolverPtr = MakeUnique<FSparsePowerMethod>(SystemMatrixPSD, 
																		  FSparsePowerMethod::FMatrixHints(true), 
																		  Parms);
	PMSolverPtr->OpMatrixB = OpMatrixB;
	
	FPowerMethod::ESolveStatus SolveStatus = PMSolverPtr->Solve(EigenValue, OutSolution);
	
	if (ensure(SolveStatus == FPowerMethod::ESolveStatus::Success || SolveStatus == FPowerMethod::ESolveStatus::NotConverged))
	{
		// We allow the NotConverged case to go through since most likely the result should still be ok.
		// But let the user know that tha result is not optimal.
		if (SolveStatus == FPowerMethod::ESolveStatus::NotConverged)
		{
			checkSlow(false);
			UE_LOG(LogTemp, Error, TEXT("Spectral Conformal UV Solver failed to converge. Resulting parametarization \
										 might be invalid. You alternatively can try the default Conformal solve instead."));
		} 
		
		return true;
	}
	else
	{
		UE_LOGF(LogTemp, Error, "Spectral Conformal UV Solver failed.");
		
		return false;
	}
}


bool FSpectralConformalMeshUVSolver::SolveUVs(const FDynamicMesh3* InMeshPtr, TArray<FVector2d>& OutUVBuffer)
{
	// InMeshPtr and Mesh class member variable should be the same meshes.
	checkSlow(InMeshPtr->IsSameAs(Mesh, FDynamicMesh3::FSameAsOptions()));

	FSparseMatrixD SystemMatrix, MatrixB, MatrixE;
	ConstructSystemMatrices(SystemMatrix, MatrixB, MatrixE);

	FColumnVectorD Solution;
	const bool bSolveOK = SolveParameterization(SystemMatrix, MatrixB, MatrixE, Solution);
	
	OutUVBuffer.SetNum(Mesh.MaxVertexID());
	if (bSolveOK) 
	{
		const int32 NumVerts = VtxLinearization.NumVerts();
		for (int32 Idx = 0; Idx < VtxLinearization.NumVerts(); ++Idx)
		{
			const int32 VertexID = VtxLinearization.GetId(Idx);
			OutUVBuffer[VertexID] = FVector2d(Solution(Idx), Solution(Idx + NumVerts));
		}
	}
	else 
	{
		// TODO: This should be deleted, the caller of the method should handle the case if SolveUVs returns false.
		// Keeping this for now for the backwards compatibility
		for (int32 Idx = 0; Idx < VtxLinearization.NumVerts(); ++Idx)
		{
			const int32 VertexID = VtxLinearization.GetId(Idx);
			OutUVBuffer[VertexID] = FVector2d::Zero();
		}
	}	

	return bSolveOK;;
}

void FSpectralConformalMeshUVSolver::SetInitialSolution(const TArray<FVector2d>& InInitialUVs) 
{
	RandomStream.Reset();
	InitialUVs = InInitialUVs;
}

void FSpectralConformalMeshUVSolver::SetInitialSolution(const FRandomStream& InRandomStream) 
{
	InitialUVs.Reset();
	RandomStream = InRandomStream;
}