// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
namespace Ages.ScreenSpace
{
    /// <summary>Kernel names in the package's compute shaders.</summary>
    public static class AgesScreenSpaceKernels
    {
        public const string HzbFirst = "HZBFirstCS";
        public const string HzbDownsample = "HZBDownsampleCS";
        public const string AoCombined = "GTAOCombinedCS";
        public const string AoSpatial = "GTAOSpatialFilterCS";
        public const string AoTemporal = "GTAOTemporalFilterCS";
        public const string AoUpsample = "GTAOUpsampleCS";
        public const string ShadowBend = "ScreenSpaceShadowsBendCS";
        public const string ShadowMarch = "ScreenSpaceShadowsMarchCS";
        public const string Reflections = "SsrCS";
        public const string ReflectionClassify = "SsrClassifyCS";
        public const string ReflectionTiled = "SsrTiledCS";
        public const string ReflectionTemporal = "SsrTemporalCS";
        public const string ReflectionComposite = "SsrCompositeCS";
        public const string SubsurfaceSetup = "SssSetupCS";
        public const string SubsurfaceBlur = "SssBlurCS";
        public const string SubsurfaceRecombine = "SssRecombineCS";
        public const string SubsurfaceBurley = "SssBurleyCS";
    }
}
