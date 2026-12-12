// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/DynamicMesh/Private/Solvers/MeshLaplacian.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Solvers/MeshLaplacian.h"



FString LaplacianSchemeName(const ELaplacianWeightScheme Scheme)
{
	FString LaplacianName;
	switch (Scheme)
	{
	case ELaplacianWeightScheme::ClampedCotangent:
		LaplacianName = FString(TEXT("Clamped Cotangent Laplacian"));
		break;
	case ELaplacianWeightScheme::Cotangent:
		LaplacianName = FString(TEXT("Cotangent Laplacian"));
		break;
	case ELaplacianWeightScheme::Umbrella:
		LaplacianName = FString(TEXT("Umbrella Laplacian"));
		break;
	case ELaplacianWeightScheme::MeanValue:
		LaplacianName = FString(TEXT("MeanValue Laplacian"));
		break;
	case ELaplacianWeightScheme::Uniform:
		LaplacianName = FString(TEXT("Uniform Laplacian"));
		break;
	case ELaplacianWeightScheme::Valence:
		LaplacianName = FString(TEXT("Valence Laplacian"));
		break;
	case ELaplacianWeightScheme::IDTCotanget:
		LaplacianName = FString(TEXT("Intrinsic Delaunay Triangulation Contangent Laplacian"));
		break;
	default:
		check(0 && "Unknown Laplacian Weight Scheme Enum");
	}

	return LaplacianName;
}




bool bIsSymmetricLaplacian(const ELaplacianWeightScheme Scheme)
{
	bool bSymmetric = false;
	switch (Scheme)
	{
	case ELaplacianWeightScheme::ClampedCotangent:
		bSymmetric = false;
		break;
	case ELaplacianWeightScheme::Cotangent:
		bSymmetric = false;
		break;
	case ELaplacianWeightScheme::Umbrella:
		bSymmetric = false;
		break;
	case ELaplacianWeightScheme::MeanValue:
		bSymmetric = false;
		break;
	case ELaplacianWeightScheme::Uniform:
		bSymmetric = true;
		break;
	case ELaplacianWeightScheme::Valence:
		bSymmetric = true;
		break;
	case ELaplacianWeightScheme::IDTCotanget:
		bSymmetric = false;
		break;
	default:
		check(0);
	}
	return bSymmetric;
}