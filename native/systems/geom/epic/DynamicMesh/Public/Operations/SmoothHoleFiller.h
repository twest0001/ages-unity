// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Public/Operations/SmoothHoleFiller.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Port of geometry3Sharp SmoothHoleFiller

#pragma once

#include "HoleFiller.h"
#include "GeometryTypes.h"
#include "VectorTypes.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "ProjectionTargets.h"

#define UE_API DYNAMICMESH_API

class FProgressCancel; // AGES

namespace ages
{
namespace geom
{

class FDynamicMesh3;
class FSubRegionRemesher;
class FMeshFaceSelection;
class FMeshBoundaryLoops;
class FEdgeLoop;

/**
 * Fill parameters
 */
struct FSmoothFillOptions
{
	/**
	* If this is true, we don't modify any triangles outside hole (often results in lower-quality fill)
	*/
	bool bConstrainToHoleInterior = true;

	/**
	 * Controls the trade off between smoothness in the fill region vs faithfulness to the original fill surface.
	 * This value is inversely proportional to the vertex constraint weight in Laplacian smoothing, for
	 * vertices in the fill interior far away from the boundary.
	 */
	double InteriorSmoothness = 0.2;

	/**
	 * If we are not constraining remeshing to the fill interior, how many one-rings outside of the fill should we
	* include in remeshing.
	*/
	int RemeshingExteriorRegionWidth = 2;

	/**
	 * Number of one-rings to include when smoothing the fill region. Use this to control smoothness across the boundary.
	 */
	int SmoothingExteriorRegionWidth = 2;

	/**
	 * Smoothing constraint falloff region from border into the interior
	 */
	int SmoothingInteriorRegionWidth = 2;

	/**
	 * Controls the target edge length during remeshing. The target edge length is set to the average length of
	 * the input loop edges divided by this value.
	 */
	double FillDensityScalar = 1.0;

	/**
	 * Whether to use projection in the post-smooth remeshing
	 */
	bool bProjectDuringRemesh = false;
};

/**
 * This fills a hole in a mesh by doing a trivial fill, then doing a remesh, then a laplacian smooth, then a second 
 * remesh.
 */
class FSmoothHoleFiller : public IHoleFiller
{
public:
	UE_API FSmoothHoleFiller(FDynamicMesh3& Mesh, const FEdgeLoop& FillLoop);

	FSmoothFillOptions FillOptions;

	// AGES: passed to the initial fill; Unreal always fills colors.
	bool bAutoFillPrimaryColors = true;
	// AGES: polled between passes. After a cancel the mesh is incomplete and must be discarded.
	FProgressCancel* Progress = nullptr;

	UE_API bool Fill(int32 GroupID) override;

protected:

	// Mesh to operate on
	FDynamicMesh3& Mesh;

	// Loop to fill
	const FEdgeLoop& FillLoop;

	// initialized to the average edge length of FillLoop / FillDensityScalar
	double RemeshingTargetEdgeLength;

	// AGES: bound on the growth of the mesh
	int32 MaxMeshTriangles = 0;
	bool StopRemeshing() const;

	UE_API void SmoothAndRemeshPreserveRegion(FMeshFaceSelection& tris, bool bFinal);

	UE_API void SmoothAndRemesh(FMeshFaceSelection& tris);

	UE_API void ConstrainSubregionSeams(FSubRegionRemesher& Remesher, bool bConstrainROIBoundary);

	UE_API void DefaultConfigureRemesher(FSubRegionRemesher& Remesher, bool bConstrainROIBoundary);

};


} // end namespace ages::geom
} // end namespace UE

#undef UE_API
