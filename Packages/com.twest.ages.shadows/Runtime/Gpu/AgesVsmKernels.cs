// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code. The compute shaders of the page pipeline and the property names
// only they use (the shared names are in AgesVsmShaderIds).
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Shadows.Gpu
{
    internal sealed class AgesVsmKernels
    {
        public ComputeShader Marking, Physical, Table, Invalidation, Projection, Utility, Debug, Prefiltered;

        public int MarkPixels, MarkCoarse;
        public int InitRects, UpdateAddresses, UpdatePages, PackAvailable, AppendLists, Allocate,
                   SelectInitialize, Initialize, SelectMerge, Merge, UpdateDirty, FeedbackStatus, CopyStats;
        public int SelectHzb, BuildHzb, BuildHzbTop;
        public int Hierarchical, RectBounds, Propagate;
        public int Invalidate;
        public int Project;
        public int DebugScreen, DebugClipmap, DebugPool, ProjectLocal;
        public int ClearTexture, ClearUints, ClearMetadata, FinalizeArgs, MarkDirty;
        public int HierarchicalMasks;
        public int PropagateRequests, SelectFilterable, FilterableArgs, FilterX, FilterY, FilterBorders, FilterMerge;

        public LocalKeyword MarkingNormals, PhysicalCache, PhysicalWaves, ProjectionNormals, ProjectionWaves, ProjectionPrefiltered;

        public LocalKeyword MarkingMasks, PrefilteredMasks, DebugMasks;

        /// <summary>Wave intrinsics are used when the device runs both wave variants.</summary>
        public bool UseWaves;

        public static AgesVsmKernels Load()
        {
            var k = new AgesVsmKernels
            {
                Marking = Resources.Load<ComputeShader>("AgesVsmPageMarking"),
                Physical = Resources.Load<ComputeShader>("AgesVsmPhysicalPages"),
                Table = Resources.Load<ComputeShader>("AgesVsmPageTable"),
                Invalidation = Resources.Load<ComputeShader>("AgesVsmInvalidation"),
                Projection = Resources.Load<ComputeShader>("AgesVsmProjection"),
                Utility = Resources.Load<ComputeShader>("AgesVsmUtility"),
                Debug = Resources.Load<ComputeShader>("AgesVsmDebug"),
                Prefiltered = Resources.Load<ComputeShader>("AgesVsmPrefiltered"),
            };
            if (k.Marking == null || k.Physical == null || k.Table == null || k.Invalidation == null ||
                k.Projection == null || k.Utility == null || k.Debug == null || k.Prefiltered == null)
                return null;

            k.MarkPixels = k.Marking.FindKernel("AgesVsmGeneratePageFlagsFromPixels");
            k.MarkCoarse = k.Marking.FindKernel("AgesVsmMarkCoarsePages");
            k.InitRects = k.Physical.FindKernel("AgesVsmInitPageRectBounds");
            k.UpdateAddresses = k.Physical.FindKernel("AgesVsmUpdatePhysicalPageAddresses");
            k.UpdatePages = k.Physical.FindKernel("AgesVsmUpdatePhysicalPages");
            k.PackAvailable = k.Physical.FindKernel("AgesVsmPackAvailablePages");
            k.AppendLists = k.Physical.FindKernel("AgesVsmAppendPhysicalPageLists");
            k.Allocate = k.Physical.FindKernel("AgesVsmAllocateNewPageMappings");
            k.SelectInitialize = k.Physical.FindKernel("AgesVsmSelectPagesToInitialize");
            k.Initialize = k.Physical.FindKernel("AgesVsmInitializePhysicalPages");
            k.SelectMerge = k.Physical.FindKernel("AgesVsmSelectPagesToMerge");
            k.Merge = k.Physical.FindKernel("AgesVsmMergeStaticPhysicalPages");
            k.UpdateDirty = k.Physical.FindKernel("AgesVsmUpdateAndClearDirtyFlags");
            k.FeedbackStatus = k.Physical.FindKernel("AgesVsmFeedbackStatus");
            k.CopyStats = k.Physical.FindKernel("AgesVsmCopyStats");
            k.SelectHzb = k.Physical.FindKernel("AgesVsmSelectPagesForHzb");
            k.BuildHzb = k.Physical.FindKernel("AgesVsmBuildHzbPerPage");
            k.BuildHzbTop = k.Physical.FindKernel("AgesVsmBuildHzbPerPageTop");
            k.Hierarchical = k.Table.FindKernel("AgesVsmGenerateHierarchicalPageFlags");
            k.RectBounds = k.Table.FindKernel("AgesVsmGeneratePageRectBounds");
            k.Propagate = k.Table.FindKernel("AgesVsmPropagateMappedMips");
            k.HierarchicalMasks = k.Table.FindKernel("AgesVsmGenerateHierarchicalReceiverMasks");
            k.Invalidate = k.Invalidation.FindKernel("AgesVsmInvalidateInstancePages");
            k.Project = k.Projection.FindKernel("AgesVsmProjectDirectional");
            k.ProjectLocal = k.Projection.FindKernel("AgesVsmProjectLocal");
            k.DebugScreen = k.Debug.FindKernel("AgesVsmDebugScreen");
            k.DebugClipmap = k.Debug.FindKernel("AgesVsmDebugClipmap");
            k.DebugPool = k.Debug.FindKernel("AgesVsmDebugPool");
            k.ClearTexture = k.Utility.FindKernel("AgesVsmClearTexture");
            k.ClearUints = k.Utility.FindKernel("AgesVsmClearUints");
            k.ClearMetadata = k.Utility.FindKernel("AgesVsmClearMetadata");
            k.FinalizeArgs = k.Utility.FindKernel("AgesVsmFinalizeArgs");
            k.MarkDirty = k.Utility.FindKernel("AgesVsmMarkUncachedPagesDirty");

            k.PropagateRequests = k.Prefiltered.FindKernel("AgesVsmPropagateFilterableRequests");
            k.SelectFilterable = k.Prefiltered.FindKernel("AgesVsmSelectFilterablePages");
            k.FilterableArgs = k.Prefiltered.FindKernel("AgesVsmFinalizeFilterableArgs");
            k.FilterX = k.Prefiltered.FindKernel("AgesVsmFilterPagesX");
            k.FilterY = k.Prefiltered.FindKernel("AgesVsmFilterPagesY");
            k.FilterBorders = k.Prefiltered.FindKernel("AgesVsmGatherFilterableBorders");
            k.FilterMerge = k.Prefiltered.FindKernel("AgesVsmMergeFilterablePages");

            k.MarkingNormals = new LocalKeyword(k.Marking, "AGES_VSM_HAS_NORMALS");
            k.PhysicalCache = new LocalKeyword(k.Physical, "AGES_VSM_HAS_CACHE_DATA");
            k.PhysicalWaves = new LocalKeyword(k.Physical, "AGES_VSM_WAVE_OPS");
            k.ProjectionNormals = new LocalKeyword(k.Projection, "AGES_VSM_HAS_NORMALS");
            k.ProjectionWaves = new LocalKeyword(k.Projection, "AGES_VSM_WAVE_OPS");
            k.ProjectionPrefiltered = new LocalKeyword(k.Projection, "AGES_VSM_PREFILTERED_DISTANT");

            k.MarkingMasks = new LocalKeyword(k.Marking, "AGES_VSM_RECEIVER_MASK");
            k.PrefilteredMasks = new LocalKeyword(k.Prefiltered, "AGES_VSM_RECEIVER_MASK");
            k.DebugMasks = new LocalKeyword(k.Debug, "AGES_VSM_RECEIVER_MASK");

            // a device the kernels are not built for (OpenGL: excluded in the .compute files) gets no VSM, not broken dispatches
            if (!k.Physical.IsSupported(k.BuildHzb) || !k.Prefiltered.IsSupported(k.FilterX) || !k.Marking.IsSupported(k.MarkPixels) || !k.Projection.IsSupported(k.Project))
                return null;
            k.UseWaves = SystemInfo.computeSubGroupSize > 0 && k.WaveVariantsSupported();
            return k;
        }

        bool WaveVariantsSupported()
        {
            Physical.SetKeyword(PhysicalWaves, true);
            Projection.SetKeyword(ProjectionWaves, true);
            bool ok = Physical.IsSupported(UpdatePages) && Physical.IsSupported(Allocate) && Projection.IsSupported(Project);
            Physical.SetKeyword(PhysicalWaves, false);
            Projection.SetKeyword(ProjectionWaves, false);
            return ok;
        }
    }

    internal static class AgesVsmIds
    {
        static int Id(string name) => Shader.PropertyToID(name);

        public static readonly int ViewConstants = Id("_AgesVsmViewConstants");
        public static readonly int ReceiverMaskOut = Id("_AgesVsmReceiverMaskOut");
        public static readonly int PrevReceiverMask = Id("_AgesVsmPrevReceiverMask");
        public static readonly int HavePrevReceiverMask = Id("_AgesVsmHavePrevReceiverMask");
        public static readonly int[] ReceiverMaskMips =
        {
            Id("_AgesVsmReceiverMaskMip0"), Id("_AgesVsmReceiverMaskMip1"), Id("_AgesVsmReceiverMaskMip2"),
            Id("_AgesVsmReceiverMaskMip3"), Id("_AgesVsmReceiverMaskMip4"), Id("_AgesVsmReceiverMaskMip5"),
            Id("_AgesVsmReceiverMaskMip6"), Id("_AgesVsmReceiverMaskMip7"),
        };
        public static readonly int SceneDepth = Id("_AgesVsmSceneDepth");
        public static readonly int SceneNormals = Id("_AgesVsmSceneNormals");
        public static readonly int DirectionalLightIds = Id("_AgesVsmDirectionalLightIds");
        public static readonly int LocalLightIds = Id("_AgesVsmLocalLightIds");

        public static readonly int NumPageRectsToClear = Id("_AgesVsmNumPageRectsToClear");
        public static readonly int PageMetadata = Id("_AgesVsmPageMetadata");
        public static readonly int PageMetadataIn = Id("_AgesVsmPageMetadataIn");
        public static readonly int PhysicalPageLists = Id("_AgesVsmPhysicalPageLists");
        public static readonly int PrevPhysicalPageLists = Id("_AgesVsmPrevPhysicalPageLists");
        public static readonly int UncachedPageRectsOut = Id("_AgesVsmUncachedPageRectsOut");
        public static readonly int AllocatedPageRectsOut = Id("_AgesVsmAllocatedPageRectsOut");
        public static readonly int NextDataCount = Id("_AgesVsmNextDataCount");
        public static readonly int PrevPageRequestFlags = Id("_AgesVsmPrevPageRequestFlags");
        public static readonly int PageRequestFlagsIn = Id("_AgesVsmPageRequestFlagsIn");
        public static readonly int PageFlagsOut = Id("_AgesVsmPageFlagsOut");
        public static readonly int PageTableOut = Id("_AgesVsmPageTableOut");
        public static readonly int DynamicPageInvalidation = Id("_AgesVsmDynamicPageInvalidation");
        public static readonly int AllocateViaLru = Id("_AgesVsmAllocateViaLru");
        public static readonly int MaxPageAge = Id("_AgesVsmMaxPageAgeSinceLastRequest");
        public static readonly int DeferredBudget = Id("_AgesVsmDeferredInvalidationBudget");
        public static readonly int DirtyPageFlags = Id("_AgesVsmDirtyPageFlags");
        public static readonly int Stats = Id("_AgesVsmStats");
        public static readonly int Feedback = Id("_AgesVsmFeedback");
        public static readonly int AppendEmptyToAvailable = Id("_AgesVsmAppendEmptyToAvailable");
        public static readonly int UpdateCounts = Id("_AgesVsmUpdateCounts");
        public static readonly int ShadowMapIds = Id("_AgesVsmShadowMapIds");
        public static readonly int NumShadowMapIds = Id("_AgesVsmNumShadowMapIds");
        public static readonly int ShadowMapIdsOffset = Id("_AgesVsmShadowMapIdsOffset");
        public static readonly int PerPageDispatchDim = Id("_AgesVsmPerPageDispatchDimXY");
        public static readonly int UseThreadPerId = Id("_AgesVsmUseThreadPerId");
        public static readonly int IndirectArgsOut = Id("_AgesVsmIndirectArgsOut");
        public static readonly int SelectedPagesOut = Id("_AgesVsmSelectedPagesOut");
        public static readonly int SelectedPages = Id("_AgesVsmSelectedPages");
        public static readonly int SelectedTileCountOffset = Id("_AgesVsmSelectedTileCountOffset");
        public static readonly int UseClearedFlags = Id("_AgesVsmUseClearedFlags");
        public static readonly int PageFlagsMip1 = Id("_AgesVsmPageFlagsMip1");
        public static readonly int PageFlagsMip2 = Id("_AgesVsmPageFlagsMip2");
        public static readonly int PageFlagsMip3 = Id("_AgesVsmPageFlagsMip3");
        public static readonly int PageFlagsMip4 = Id("_AgesVsmPageFlagsMip4");
        public static readonly int PageFlagsMip5 = Id("_AgesVsmPageFlagsMip5");
        public static readonly int PageFlagsMip6 = Id("_AgesVsmPageFlagsMip6");
        public static readonly int InvalidationItemOffset = Id("_AgesVsmInvalidationItemOffset");
        public static readonly int DynamicPrimitiveWords = Id("_AgesVsmDynamicPrimitiveWords");
        public static readonly int ProjectionVsmId = Id("_AgesVsmProjectionVsmId");
        public static readonly int LocalShadow = Id("_AgesVsmLocalShadow");
        public static readonly int LocalVsmIds = Id("_AgesVsmLocalVsmIds");
        public static readonly int LocalCount = Id("_AgesVsmLocalCount");
        // Globals Shaders/AgesShadowsLocal.hlsl reads.
        public static readonly int LocalShadowMask = Id("_AgesVsmLocalShadowMask");
        public static readonly int LocalLightPositions = Id("_AgesVsmLocalLightPositions");
        public static readonly int LocalLightCount = Id("_AgesVsmLocalLightCount");
        public static readonly int DebugOutput = Id("_AgesVsmDebugOutput");
        public static readonly int DebugMode = Id("_AgesVsmDebugMode");
        public static readonly int DebugSize = Id("_AgesVsmDebugSize");
        public static readonly int ClearTexture = Id("_AgesVsmClearTexture");
        public static readonly int ClearSize = Id("_AgesVsmClearSize");
        public static readonly int ClearBuffer = Id("_AgesVsmClearBuffer");
        public static readonly int ClearCount = Id("_AgesVsmClearCount");
        public static readonly int HzbCountStats = Id("_AgesVsmHzbCountStats");
        public static readonly int[] HzbOut =
        {
            Id("_AgesVsmHzbOut0"), Id("_AgesVsmHzbOut1"), Id("_AgesVsmHzbOut2"), Id("_AgesVsmHzbOut3"), Id("_AgesVsmHzbOut4"),
        };
    }
}
