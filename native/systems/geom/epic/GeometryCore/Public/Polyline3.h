// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GeometryCore/Public/Polyline3.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Polyline.h"

namespace ages
{
namespace geom
{

template<typename T>
using TPolyline3 = TPolyline<T, 3>;

typedef TPolyline3<double> FPolyline3d;
typedef TPolyline3<float> FPolyline3f;


} // end namespace ages::geom
} // end namespace UE
