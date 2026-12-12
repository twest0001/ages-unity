// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Public/Operations/PlanarHoleFiller.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Port of geometry3Sharp PlanarHoleFiller

#pragma once

#include "HoleFiller.h"
#include "CoreMinimal.h"
#include "MathUtil.h"
#include "VectorTypes.h"
#include "IndexTypes.h"
#include "GeometryTypes.h"
#include "Curve/GeneralPolygon2.h"
#include "MeshBoundaryLoops.h"

#define UE_API DYNAMICMESH_API


namespace ages
{
namespace geom
{

class FDynamicMesh3;

/**
 * Fill a set of boundary loops with planar surfaces.  User must provide the triangulation function.
 */
class FPlanarHoleFiller : public IHoleFiller
{
public:
	//
	// Inputs
	//
	FDynamicMesh3* Mesh;
	const TArray<TArray<int>> *VertexLoops;

	TFunction<TArray<FIndex3i>(const FGeneralPolygon2d&)> PlanarTriangulationFunc;

	FVector3d PlaneOrigin;
	FVector3d PlaneNormal;

	// whether to automatically fill in PrimaryColors on new hole fill triangles
	bool bAutoFillPrimaryColors = true;

public:
	/**
	 *  Construct planar hole filler (projects the hole edges to a plane and fills the hole w/ a general 2D polygon triangulation)
	 */
	FPlanarHoleFiller(FDynamicMesh3* Mesh, const TArray<TArray<int>> *VertexLoops, TFunction<TArray<FIndex3i>(const FGeneralPolygon2d&)> PlanarTriangulationFunc, FVector3d PlaneOrigin, FVector3d PlaneNormal) 
		: Mesh(Mesh), VertexLoops(VertexLoops), PlanarTriangulationFunc(PlanarTriangulationFunc), PlaneOrigin(PlaneOrigin), PlaneNormal(PlaneNormal)
	{
	}
	virtual ~FPlanarHoleFiller() = default;
	
	
	/**
	 * @return EOperationValidationResult::Ok if we can apply operation, or error code if we cannot
	 */
	virtual EOperationValidationResult Validate()
	{
		// TODO: validation

		return EOperationValidationResult::Ok;
	}

	UE_API bool Fill(int GroupID = -1) override;
};


} // end namespace ages::geom
} // end namespace UE

#undef UE_API
