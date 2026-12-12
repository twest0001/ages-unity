// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GeometryCore/Public/DynamicMesh/DynamicMeshAABBTree3.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Spatial/MeshAABBTree3.h"
#include "DynamicMesh/DynamicMesh3.h"

namespace ages
{
namespace geom
{

typedef TMeshAABBTree3<FDynamicMesh3> FDynamicMeshAABBTree3;

} // end namespace ages::geom
} // end namespace UE
