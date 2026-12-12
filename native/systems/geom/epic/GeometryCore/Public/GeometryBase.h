// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GeometryCore/Public/GeometryBase.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"   // required for GEOMETRYCORE_API macro
#include "Logging/LogMacros.h"

//
// The following are convenience macros that can be used to predeclare types in the ages::geom::
// namespace as one-liners.
//

/** Predeclare the type TypeName in the ages::geom:: namespace */
#define PREDECLARE_GEOMETRY(TypeName) namespace ages { namespace geom { TypeName; }}

/** Predeclare the class ClassName in the ages::geom:: namespace, and then add a using ages::geom::ClassName declaration. */
#define PREDECLARE_USE_GEOMETRY_CLASS(ClassName) namespace ages { namespace geom { class ClassName; }} using ages::geom::ClassName;

/** Predeclare struct class StructName in the ages::geom:: namespace, and then add a using ages::geom::StructName declaration. */
#define PREDECLARE_USE_GEOMETRY_STRUCT(StructName) namespace ages { namespace geom { struct StructName; }} using ages::geom::StructName;


// The above macros will not work if no other header that defines the ages::geom:: namespace has been #included,
// this declaraction resolves that problem.
namespace ages
{
	namespace geom
	{
		struct FForceGeometryNamespaceToExist
		{
			int a;
		};
	}
}

GEOMETRYCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogGeometry, Log, All);