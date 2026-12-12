// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Runtime/GeometryProcessing/Source/GeometryAlgorithms/Private/XAtlasWrapper.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "XAtlasWrapper.h"
// AGES: upstream xatlas from native/third_party instead of Unreal Engine's copy
#include "xatlas.h"

#include <atomic>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ages/portcore/portcore.hpp"

namespace XAtlasWrapper
{
	namespace
	{
		// AGES: xatlas allocates and prints through the host. It has no realloc to
		// map onto, so each block carries its size in a 16 byte header.
		void* HostRealloc(void* Ptr, size_t Size)
		{
			size_t* Old = Ptr ? static_cast<size_t*>(Ptr) - 2 : nullptr;
			if (Size == 0)
			{
				ages::portcore::mem_free(Old);
				return nullptr;
			}
			size_t* New = static_cast<size_t*>(ages::portcore::mem_alloc(Size + 16, 16));
			New[0] = Size;
			if (Old)
			{
				memcpy(New + 2, Ptr, Old[0] < Size ? Old[0] : Size);
				ages::portcore::mem_free(Old);
			}
			return New + 2;
		}

		// AGES: xatlas stops when its progress callback returns false
		bool KeepGoing(xatlas::ProgressCategory, int, void* UserData)
		{
			FProgressCancel* Progress = static_cast<FProgressCancel*>(UserData);
			return !(Progress && Progress->Cancelled());
		}

		void HostFree(void* Ptr)
		{
			HostRealloc(Ptr, 0);
		}

		int HostPrint(const char* Format, ...)
		{
			char Message[256];
			va_list Args;
			va_start(Args, Format);
			const int Length = vsnprintf(Message, sizeof(Message), Format, Args);
			va_end(Args);
			ages::portcore::logf(AGES_LOG_DEBUG, "xatlas", "%s", Message);
			return Length;
		}

		// AGES: the hooks are library globals in xatlas; install them once, before
		// the first use, without a static constructor or guard.
		void InstallHooks()
		{
			static std::atomic<int> State{ 0 };
			int Expected = 0;
			if (State.compare_exchange_strong(Expected, 1))
			{
				xatlas::SetAlloc(HostRealloc, HostFree);
				xatlas::SetPrint(HostPrint, false);
				State.store(2, std::memory_order_release);
			}
			while (State.load(std::memory_order_acquire) != 2)
			{
			}
		}

		xatlas::ChartOptions ConvertChartOptions( const XAtlasChartOptions& InOptions )
		{
			xatlas::ChartOptions OutOptions;

			OutOptions.paramFunc = InOptions.ParamFunc;
			OutOptions.maxChartArea = InOptions.MaxChartArea;
			OutOptions.maxBoundaryLength = InOptions.MaxBoundaryLength;
			OutOptions.normalDeviationWeight = InOptions.NormalDeviationWeight;
			OutOptions.roundnessWeight = InOptions.RoundnessWeight;
			OutOptions.straightnessWeight = InOptions.StraightnessWeight;
			OutOptions.normalSeamWeight = InOptions.NormalSeamWeight;
			OutOptions.textureSeamWeight = InOptions.TextureSeamWeight;
			OutOptions.maxCost = InOptions.MaxCost;
			OutOptions.maxIterations = InOptions.MaxIterations;
			OutOptions.useInputMeshUvs = InOptions.bUseInputMeshUvs;
			OutOptions.fixWinding = InOptions.bFixWinding;

			return OutOptions;
		}

		xatlas::PackOptions ConvertPackOptions( const XAtlasPackOptions& InOptions )
		{
			xatlas::PackOptions OutOptions;

			OutOptions.maxChartSize = InOptions.MaxChartSize;
			OutOptions.padding = InOptions.Padding;
			OutOptions.texelsPerUnit = InOptions.TexelsPerUnit;
			OutOptions.resolution = InOptions.Resolution;
			OutOptions.bilinear = InOptions.bBilinear;
			OutOptions.blockAlign = InOptions.bBlockAlign;
			OutOptions.bruteForce = InOptions.bBruteForce;
			OutOptions.createImage = InOptions.bCreateImage;
			OutOptions.rotateChartsToAxis = InOptions.bRotateChartsToAxis;
			OutOptions.rotateCharts = InOptions.bRotateCharts;

			return OutOptions;
		}
	}

	bool ComputeAtlas(const TArray<int32>& IndexBuffer,
					  const TArray<FVector3f>& VertexBuffer,
					  const TArray<FVector2f>* InputUVs,
					  const XAtlasChartOptions& InChartOptions,
					  const XAtlasPackOptions& InPackOptions,
					  FProgressCancel* Progress,
					  FAtlas& Out)
	{
		xatlas::ChartOptions ChartOptions = ConvertChartOptions(InChartOptions);
		xatlas::PackOptions PackOptions = ConvertPackOptions(InPackOptions);		
		// The packer turns a chart by swapping its U and V, which mirrors it and undoes the winding fix
		if (ChartOptions.fixWinding)
		{
			PackOptions.rotateCharts = false;
		}

		InstallHooks(); // AGES
		xatlas::Atlas* Atlas = xatlas::Create();
		xatlas::SetProgressCallback(Atlas, KeepGoing, Progress); // AGES
		xatlas::MeshDecl XAtlasMesh;

		XAtlasMesh.vertexCount = VertexBuffer.Num();
		XAtlasMesh.vertexPositionStride = sizeof(float) * 3;
		XAtlasMesh.vertexPositionData = (float*)VertexBuffer.GetData();

		// AGES
		if (InputUVs && InputUVs->Num() == VertexBuffer.Num())
		{
			XAtlasMesh.vertexUvStride = sizeof(FVector2f);
			XAtlasMesh.vertexUvData = InputUVs->GetData();
		}

		// TODO: Add normal information
		//if (NormalBuffer.Num() == NumVertices)
		//{
		//	XAtlasMesh.vertexNormalStride = sizeof(float) * 3;
		//	XAtlasMesh.vertexNormalData = NormalBuffer.GetData();
		//}
		  
		XAtlasMesh.indexCount = IndexBuffer.Num();
		XAtlasMesh.indexFormat = xatlas::IndexFormat::UInt32;	// TODO: We are actually passing in signed int32s. Does that matter?
		XAtlasMesh.indexData = IndexBuffer.GetData();

		xatlas::AddMeshError Error = xatlas::AddMesh(Atlas, XAtlasMesh);
		xatlas::AddMeshJoin(Atlas);
		// AGES: report failure instead of asserting; the input reaches these
		if (Error != xatlas::AddMeshError::Success)
		{
			xatlas::Destroy(Atlas);
			return false;
		}

		xatlas::Generate(Atlas, ChartOptions, PackOptions);

		// AGES: the charts may not fit one page of the asked resolution; pages
		// would overlap, so pack again into a single atlas that grows.
		if (Atlas->atlasCount > 1)
		{
			PackOptions.resolution = 0;
			xatlas::PackCharts(Atlas, PackOptions);
		}

		if ((Progress && Progress->Cancelled()) || Atlas->meshCount != 1 || !Atlas->meshes
			|| Atlas->atlasCount != 1 || Atlas->width == 0 || Atlas->height == 0)
		{
			xatlas::Destroy(Atlas);
			return false;
		}

		const xatlas::Mesh& CurrentMesh = Atlas->meshes[0];
		Out.UVs.Empty(CurrentMesh.vertexCount);
		Out.SourceVertex.Empty(CurrentMesh.vertexCount);
		Out.Indices.Empty(CurrentMesh.indexCount);
		Out.Width = Atlas->width;
		Out.Height = Atlas->height;
		Out.TexelsPerUnit = Atlas->texelsPerUnit;

		for (uint32 VertexID = 0; VertexID < CurrentMesh.vertexCount; ++VertexID)
		{
			const xatlas::Vertex& UVVert = CurrentMesh.vertexArray[VertexID];
			Out.UVs.Add(FVector2f(UVVert.uv[0], UVVert.uv[1]));
			Out.SourceVertex.Add((int32)UVVert.xref);
		}

		for (uint32 IndexID = 0; IndexID < CurrentMesh.indexCount; ++IndexID)
		{
			Out.Indices.Add((int32)CurrentMesh.indexArray[IndexID]);
		}

		xatlas::Destroy(Atlas);

		return true;
	}

}	// namespace XAtlasWrapper
