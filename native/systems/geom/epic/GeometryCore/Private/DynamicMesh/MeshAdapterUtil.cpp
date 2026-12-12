// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GeometryCore/Private/DynamicMesh/MeshAdapterUtil.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicMesh/MeshAdapterUtil.h"

using namespace ages::geom;

FPointSetAdapterd ages::geom::MakePointsAdapter(const FDynamicPointSet3d* PointSet)
{
	FPointSetAdapterd Adapter;
	Adapter.MaxPointID = [PointSet]() { return PointSet->MaxVertexID(); };
	Adapter.PointCount = [PointSet]() { return PointSet->VertexCount(); };
	Adapter.IsPoint = [PointSet](int Idx) { return PointSet->IsVertex(Idx); };
	Adapter.GetPoint = [PointSet](int Idx) { return PointSet->GetVertex(Idx); };

	Adapter.HasNormals = [PointSet] { return false; };
	Adapter.GetPointNormal = [PointSet](int Idx) {return FVector3f(0,0,1); };

	return Adapter;
}



FPointSetAdapterd ages::geom::MakeVerticesAdapter(const FDynamicMesh3* Mesh)
{
	FPointSetAdapterd Adapter;
	Adapter.MaxPointID = [Mesh]() { return Mesh->MaxVertexID(); };
	Adapter.PointCount = [Mesh]() { return Mesh->VertexCount(); };
	Adapter.IsPoint = [Mesh](int Idx) { return Mesh->IsVertex(Idx); };
	Adapter.GetPoint = [Mesh](int Idx) { return Mesh->GetVertex(Idx); };

	Adapter.HasNormals = [Mesh] { return Mesh->HasVertexNormals(); };
	Adapter.GetPointNormal = [Mesh](int Idx) {return Mesh->GetVertexNormal(Idx); };

	return Adapter;
}


FPointSetAdapterd ages::geom::MakeTriCentroidsAdapter(const FDynamicMesh3* Mesh)
{
	FPointSetAdapterd Adapter;
	Adapter.MaxPointID = [Mesh]() { return Mesh->MaxTriangleID(); };
	Adapter.PointCount = [Mesh]() { return Mesh->TriangleCount(); };
	Adapter.IsPoint = [Mesh](int Idx) { return Mesh->IsTriangle(Idx); };
	Adapter.GetPoint = [Mesh](int Idx) { return Mesh->GetTriCentroid(Idx); };

	Adapter.HasNormals = [] { return true; };
	Adapter.GetPointNormal = [Mesh](int Idx) {return (FVector3f)Mesh->GetTriNormal(Idx); };

	return Adapter;
}




FPointSetAdapterd ages::geom::MakeEdgeMidpointsAdapter(const FDynamicMesh3* Mesh)
{
	FPointSetAdapterd Adapter;
	Adapter.MaxPointID = [Mesh]() { return Mesh->MaxEdgeID(); };
	Adapter.PointCount = [Mesh]() { return Mesh->EdgeCount(); };
	Adapter.IsPoint = [Mesh] (int Idx) { return Mesh->IsEdge(Idx); };
	Adapter.GetPoint = [Mesh](int Idx) { return Mesh->GetEdgePoint(Idx, 0.5); };

	Adapter.HasNormals = [] { return false; };
	Adapter.GetPointNormal = [](int Idx) { return FVector3f::UnitY();};

	return Adapter;
}


FPointSetAdapterd ages::geom::MakeBoundaryEdgeMidpointsAdapter(const FDynamicMesh3* Mesh)
{
	// may be possible to do this more quickly by directly iterating over Mesh.EdgesBuffer[eid*4+3]  (still need to check valid)
	int NumBoundaryEdges = 0;
	for (int eid : Mesh->BoundaryEdgeIndicesItr())
	{
		NumBoundaryEdges++;
	}

	FPointSetAdapterd Adapter;
	Adapter.MaxPointID = [Mesh]() { return Mesh->MaxEdgeID(); };
	Adapter.PointCount = [NumBoundaryEdges]() { return NumBoundaryEdges; };
	Adapter.IsPoint = [Mesh](int Idx) { return Mesh->IsEdge(Idx) && Mesh->IsBoundaryEdge(Idx); };
	Adapter.GetPoint = [Mesh](int Idx) { return Mesh->GetEdgePoint(Idx, 0.5); };

	Adapter.HasNormals = [] { return false; };
	Adapter.GetPointNormal = [](int Idx) { return FVector3f::UnitY(); };

	return Adapter;
}


FTriangleMeshAdapterd ages::geom::MakeTransformedDynamicMeshAdapter(const FDynamicMesh3* Mesh, FTransform3d Transform)
{
	FTriangleMeshAdapterd Adapter = MakeDynamicMeshAdapter(Mesh);
	Adapter.GetVertex = [Mesh, Transform](int32 Idx)
	{
		return FVector3d(Transform.TransformPosition(Mesh->GetVertex(Idx)));
	};
	return Adapter;
}


FTriangleMeshAdapterd ages::geom::MakeDynamicMeshAdapter(const FDynamicMesh3* Mesh)
{
	return
	FTriangleMeshAdapterd {
		[Mesh](int Idx) { return Mesh->IsTriangle(Idx); },
		[Mesh](int Idx) { return Mesh->IsVertex(Idx); },
		[Mesh]() { return Mesh->MaxTriangleID(); },
		[Mesh]() { return Mesh->MaxVertexID(); },
		[Mesh]() { return Mesh->TriangleCount(); },
		[Mesh]() { return Mesh->VertexCount(); },
		[Mesh]() { return Mesh->GetChangeStamp(); },
		[Mesh](int Idx) { return Mesh->GetTriangle(Idx); },
		[Mesh](int Idx) { return Mesh->GetVertex(Idx); }
	};
}