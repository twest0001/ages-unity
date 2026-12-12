// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Private/Polygroups/PolygroupUtil.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Polygroups/PolygroupUtil.h"

using namespace ages::geom;

FDynamicMeshPolygroupAttribute* ages::geom::FindPolygroupLayerByName(FDynamicMesh3& Mesh, FName Name)
{
	FDynamicMeshAttributeSet* AttributeSet = Mesh.Attributes();
	if (AttributeSet == nullptr) return nullptr;
	int32 NumPolygroupLayers = AttributeSet->NumPolygroupLayers();
	for (int32 k = 0; k < NumPolygroupLayers; ++k)
	{
		if (AttributeSet->GetPolygroupLayer(k)->GetName() == Name)
		{
			return AttributeSet->GetPolygroupLayer(k);
		}
	}
	return nullptr;
}

const FDynamicMeshPolygroupAttribute* ages::geom::FindPolygroupLayerByName(const FDynamicMesh3& Mesh, FName Name)
{
	const FDynamicMeshAttributeSet* AttributeSet = Mesh.Attributes();
	if (AttributeSet == nullptr) return nullptr;
	int32 NumPolygroupLayers = AttributeSet->NumPolygroupLayers();
	for (int32 k = 0; k < NumPolygroupLayers; ++k)
	{
		if (AttributeSet->GetPolygroupLayer(k)->GetName() == Name)
		{
			return AttributeSet->GetPolygroupLayer(k);
		}
	}
	return nullptr;
}

FDynamicMeshTriangleLabelAttribute* ages::geom::FindTriangleLabelLayerByName(FDynamicMesh3& Mesh, const FName Name)
{
	FDynamicMeshAttributeSet* AttributeSet = Mesh.Attributes();
	return AttributeSet && Name != NAME_None ? AttributeSet->FindTriangleLabelAttribute(Name) : nullptr;
}

const FDynamicMeshTriangleLabelAttribute* ages::geom::FindTriangleLabelLayerByName(const FDynamicMesh3& Mesh, FName Name)
{
	const FDynamicMeshAttributeSet* AttributeSet = Mesh.Attributes();
	return AttributeSet && Name != NAME_None ? AttributeSet->FindTriangleLabelAttribute(Name) : nullptr;
}

int32 ages::geom::FindPolygroupLayerIndexByName(const FDynamicMesh3& Mesh, FName Name)
{
	const FDynamicMeshAttributeSet* AttributeSet = Mesh.Attributes();
	if (AttributeSet == nullptr) return -1;
	int32 NumPolygroupLayers = AttributeSet->NumPolygroupLayers();
	for (int32 k = 0; k < NumPolygroupLayers; ++k)
	{
		if (AttributeSet->GetPolygroupLayer(k)->GetName() == Name)
		{
			return k;
		}
	}
	return -1;
}


int32 ages::geom::FindPolygroupLayerIndex(const FDynamicMesh3& Mesh, const FDynamicMeshPolygroupAttribute* Layer)
{
	const FDynamicMeshAttributeSet* AttributeSet = Mesh.Attributes();
	if (AttributeSet == nullptr) return -1;
	int32 NumPolygroupLayers = AttributeSet->NumPolygroupLayers();
	for (int32 k = 0; k < NumPolygroupLayers; ++k)
	{
		if (AttributeSet->GetPolygroupLayer(k) == Layer)
		{
			return k;
		}
	}
	return -1;
}


int32 ages::geom::ComputeGroupIDBound(const FDynamicMesh3& Mesh, const FDynamicMeshPolygroupAttribute* Layer)
{
	int Bound = 0;
	for (int TID : Mesh.TriangleIndicesItr())
	{
		Bound = FMath::Max(Bound, Layer->GetValue(TID) + 1);
	}
	return Bound;
}


FString ages::geom::MakeUniqueGroupLayerName(const FDynamicMesh3& Mesh, FString BaseName)
{
	if (BaseName.Len() == 0)
	{
		BaseName = TEXT("group");
	}

	if (Mesh.HasAttributes() == false)
	{
		return BaseName;
	}
	const FDynamicMeshAttributeSet* AttribSet = Mesh.Attributes();
	int32 NumGroupLayers = AttribSet->NumPolygroupLayers();
	if (NumGroupLayers == 0)
	{
		return BaseName;
	}

	// TODO: would be nice to detect if BaseName has a numeric suffix in either basename_0 or basename0 style
	// and increment the number. But we should have a general utility function for that because it is so common...

	FString UniqueName = BaseName;
	int32 NumberCounter = 0;
	while (true)
	{
		bool bFoundDuplicate = false;
		for (int32 k = 0; k < NumGroupLayers; ++k)
		{
			if ( AttribSet->GetPolygroupLayer(k)->GetName() == FName(UniqueName) )
			{
				bFoundDuplicate = true;
			}
		}
		if (!bFoundDuplicate)
		{
			return UniqueName;
		}
		UniqueName = FString::Printf(TEXT("%s_%d"), *BaseName, NumberCounter++);
	}
	ensureMsgf(false, TEXT("Failed to create unique name, returning base name"));
	return BaseName;

}