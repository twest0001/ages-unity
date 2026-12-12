// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/CelestialVault/Source/CelestialVault/Public/VSOP87/VSOP87A_Common.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Reduced to the two plain C structs and the int32 name the tables use.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <stdint.h>

typedef int32_t int32;

typedef struct VSOP87Term
{
	double A;
	double B;
	double C;
} VSOP87Term;

typedef struct VSOP87Block
{
	const VSOP87Term* Terms;
	int32 TermsCount;
} VSOP87Block;
