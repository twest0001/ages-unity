// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GeometryCore/Public/Util/MeshCaches.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DynamicVector.h"

#include "Async/ParallelFor.h"
#include "MeshQueries.h"

namespace ages
{
namespace geom
{

/*
 * Basic cache of per-triangle information for a mesh
 */
struct FMeshTriInfoCache
{
	TDynamicVector<FVector3d> Centroids;
	TDynamicVector<FVector3d> Normals;
	TDynamicVector<double> Areas;

	void GetTriInfo(int TriangleID, FVector3d& NormalOut, double& AreaOut, FVector3d& CentroidOut) const
	{
		NormalOut = Normals[TriangleID];
		AreaOut = Areas[TriangleID];
		CentroidOut = Centroids[TriangleID];
	}

	template<class TriangleMeshType>
	static FMeshTriInfoCache BuildTriInfoCache(const TriangleMeshType& Mesh)
	{
		FMeshTriInfoCache Cache;
		int NT = Mesh.MaxTriangleID();
		Cache.Centroids.Resize(NT);
		Cache.Normals.Resize(NT);
		Cache.Areas.Resize(NT);

		ParallelFor(NT, [&](int TID)
		{
			if (Mesh.IsTriangle(TID))
			{
				TMeshQueries<TriangleMeshType>::GetTriNormalAreaCentroid(Mesh, TID, Cache.Normals[TID], Cache.Areas[TID], Cache.Centroids[TID]);
			}
		});

		return Cache;
	}
};


} // end namespace ages::geom
} // end namespace UE