// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Private/Polygroups/GroupSetAdapter.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Polygroups/GroupSetAdapter.h"

using namespace ages::geom;

ITriangleGroupSetAdapter::~ITriangleGroupSetAdapter() = default;

ITriangleGroupSetAdapter::ITriangleGroupSetAdapter(const FDynamicMesh3* InMesh)
	: Mesh(InMesh)
{
	check(InMesh);
}

void ITriangleGroupSetAdapter::SetGroup(const int32 TriangleID, const int32 GroupID, FDynamicMesh3& WritableMesh)
{}

int32 ITriangleGroupSetAdapter::GetMaxGroupID() const
{
	return MaxGroupID;
}

const FDynamicMesh3* ITriangleGroupSetAdapter::GetMesh() const
{
	return Mesh;	
}

FPolygroupLayerAdapter::FPolygroupLayerAdapter(const FDynamicMesh3* InMesh, const FDynamicMeshPolygroupAttribute* Attribute)
	: ITriangleGroupSetAdapter(InMesh)
	, PolygroupSet(InMesh, Attribute)
{}

int32 FPolygroupLayerAdapter::GetGroup(const int32 TriangleID) const
{
	return PolygroupSet.GetGroup(TriangleID);
}

void FPolygroupLayerAdapter::SetGroup(const int32 TriangleID, const int32 NewGroupID, FDynamicMesh3& WritableMesh)
{
	return PolygroupSet.SetGroup(TriangleID, NewGroupID, WritableMesh);
}

int32 FPolygroupLayerAdapter::GetLayerIndex() const
{
	return PolygroupSet.GroupLayerIndex;
}

FTriangleLabelAdapter::FTriangleLabelAdapter(const FDynamicMesh3* InMesh, TriangleAttributeType* InAttribute, const FName InBaseLabel)
	: FTriangleAttributeAdapter(InMesh, InAttribute)
	, BaseLabel(InBaseLabel)
{
	bool AttributeFound = false;

	if (const FDynamicMeshAttributeSet* Attributes = InMesh && InAttribute ? InMesh->Attributes() : nullptr)
	{
		for (const auto&[Name, Attribute]: Attributes->GetTriangleLabelAttributes())
		{
			if (Attribute.Get() == InAttribute)
			{
				LayerName = Name;
				AttributeFound = true;
				break;
			}
		}
	}
	
	check(AttributeFound);
}

FTriangleLabelAdapter::FTriangleLabelAdapter(const FTriangleLabelAdapter* InCopy)
	: FTriangleAttributeAdapter(InCopy)
	, LayerName(InCopy->LayerName)
{}

FName FTriangleLabelAdapter::GetLayerName() const
{
	 return LayerName;
}

FName FTriangleLabelAdapter::GetUniqueValue() const
{
	int32 NumberCounter = MaxGroupID;
	// AGES: portcore names have no SetNumber; build "Base_<n-1>" (n == 0 is the bare name), as UE prints it
	const auto Numbered = [this](int32 Number) { return Number == 0 ? FName(BaseLabel) : FName(*BaseLabel.ToString(), Number - 1); };
	FName NextValue = Numbered(NumberCounter++);
	while (ValueToID.Contains(NextValue))
	{
		NextValue = Numbered(NumberCounter++);
	}
	return NextValue;
}

FTriangleReadOnlyLabelAdapter::FTriangleReadOnlyLabelAdapter(const FDynamicMesh3* InMesh, const TriangleAttributeType* InAttribute)
	: FTriangleReadOnlyAttributeAdapter(InMesh, InAttribute)
{
	auto AttributeFound = [InMesh, InAttribute]()
	{
		if(const FDynamicMeshAttributeSet* Attributes = InMesh && InAttribute ? InMesh->Attributes() : nullptr)
		{
			for (const auto&[Name, Attribute]: Attributes->GetTriangleLabelAttributes())
			{
				if (Attribute.Get() == InAttribute)
				{
					return true;
				}
			}
		}
		return false;
	};
	check(AttributeFound());
}