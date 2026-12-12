// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/GeometryCore/Private/MathUtil.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MathUtil.h"

#include "Math/UnrealMath.h"

#include <cfloat>

using namespace ages::geom;

constexpr float TMathUtilConstants<float>::Epsilon;
constexpr float TMathUtilConstants<float>::ZeroTolerance;
constexpr float TMathUtilConstants<float>::MaxReal;
constexpr float TMathUtilConstants<float>::Pi;
constexpr float TMathUtilConstants<float>::FourPi;
constexpr float TMathUtilConstants<float>::TwoPi;
constexpr float TMathUtilConstants<float>::HalfPi;
constexpr float TMathUtilConstants<float>::InvPi;
constexpr float TMathUtilConstants<float>::InvTwoPi;
constexpr float TMathUtilConstants<float>::DegToRad;
constexpr float TMathUtilConstants<float>::RadToDeg;
constexpr float TMathUtilConstants<float>::Sqrt2;
constexpr float TMathUtilConstants<float>::InvSqrt2;
constexpr float TMathUtilConstants<float>::Sqrt3;
constexpr float TMathUtilConstants<float>::InvSqrt3;

constexpr double TMathUtilConstants<double>::Epsilon;
constexpr double TMathUtilConstants<double>::ZeroTolerance;
constexpr double TMathUtilConstants<double>::MaxReal;
constexpr double TMathUtilConstants<double>::Pi;
constexpr double TMathUtilConstants<double>::FourPi;
constexpr double TMathUtilConstants<double>::TwoPi;
constexpr double TMathUtilConstants<double>::HalfPi;
constexpr double TMathUtilConstants<double>::InvPi;
constexpr double TMathUtilConstants<double>::InvTwoPi;
constexpr double TMathUtilConstants<double>::DegToRad;
constexpr double TMathUtilConstants<double>::RadToDeg;
constexpr double TMathUtilConstants<double>::Sqrt2;
constexpr double TMathUtilConstants<double>::InvSqrt2;
constexpr double TMathUtilConstants<double>::Sqrt3;
constexpr double TMathUtilConstants<double>::InvSqrt3;
