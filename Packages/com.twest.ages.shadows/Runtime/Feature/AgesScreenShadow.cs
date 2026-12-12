// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// How the VSM result reaches shading: the screen-space main-light shadow
// contract that URP's own screen-space shadows feature uses. The texture is
// bound as _ScreenSpaceShadowmapTexture with _MAIN_LIGHT_SHADOWS_SCREEN for the
// opaque passes, and URP's keywords are put back before transparents (which
// can't use a screen-space result).
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesScreenShadow
    {
        static readonly int s_ScreenSpaceShadowmap = Shader.PropertyToID("_ScreenSpaceShadowmapTexture");
        static readonly int s_MainLightShadowParams = Shader.PropertyToID("_MainLightShadowParams");
        static readonly int s_Output = Shader.PropertyToID("_AgesVsmScreenOutput");
        static readonly int s_Size = Shader.PropertyToID("_AgesVsmScreenSize");
        static readonly int s_Strength = Shader.PropertyToID("_AgesVsmShadowStrength");

        static readonly int s_Depth = Shader.PropertyToID("_AgesVsmDepth");
        static readonly int s_Normals = Shader.PropertyToID("_AgesVsmNormals");
        static readonly int s_CleanNormals = Shader.PropertyToID("_AgesVsmCleanNormals");
        static readonly int s_PixelToWorld = Shader.PropertyToID("_AgesVsmPixelToWorld");
        static readonly int s_Eye = Shader.PropertyToID("_AgesVsmEye");

        static GlobalKeyword s_Shadows, s_Cascades, s_Screen;
        static bool s_Keywords;
        static ComputeShader s_Compute;

        static ComputeShader Compute => s_Compute != null ? s_Compute : s_Compute = Resources.Load<ComputeShader>("AgesVsmScreen");

        static void EnsureKeywords()
        {
            if (s_Keywords) return;
            s_Shadows = GlobalKeyword.Create("_MAIN_LIGHT_SHADOWS");
            s_Cascades = GlobalKeyword.Create("_MAIN_LIGHT_SHADOWS_CASCADE");
            s_Screen = GlobalKeyword.Create("_MAIN_LIGHT_SHADOWS_SCREEN");
            s_Keywords = true;
        }

        public static GraphicsFormat Format =>
            SystemInfo.IsFormatSupported(GraphicsFormat.R8_UNorm, GraphicsFormatUsage.LoadStore)
                ? GraphicsFormat.R8_UNorm : GraphicsFormat.R16_SFloat;

        public static TextureHandle CreateTexture(RenderGraph rg, UniversalCameraData camera)
        {
            var desc = new TextureDesc(camera.cameraTargetDescriptor.width, camera.cameraTargetDescriptor.height)
            {
                format = Format,
                enableRandomWrite = true,
                name = "_AgesVsmScreenShadow",
                filterMode = FilterMode.Point,
                wrapMode = TextureWrapMode.Clamp,
                dimension = TextureDimension.Tex2D,
            };
            return rg.CreateTexture(desc);
        }

        class FillData
        {
            public ComputeShader Shader;
            public int Kernel;
            public TextureHandle Target;
            public int Width, Height;
            public float Strength;
        }

        static void RecordKernel(RenderGraph rg, string name, string kernel, TextureHandle target, UniversalCameraData camera, float strength)
        {
            var cs = Compute;
            if (cs == null) return;
            using var builder = rg.AddComputePass<FillData>(name, out var data);
            data.Shader = cs;
            data.Kernel = cs.FindKernel(kernel);
            data.Target = target;
            data.Width = camera.cameraTargetDescriptor.width;
            data.Height = camera.cameraTargetDescriptor.height;
            data.Strength = strength;
            builder.UseTexture(target, AccessFlags.ReadWrite);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(static (FillData d, ComputeGraphContext ctx) =>
            {
                ctx.cmd.SetComputeTextureParam(d.Shader, d.Kernel, s_Output, d.Target);
                ctx.cmd.SetComputeIntParams(d.Shader, s_Size, d.Width, d.Height, 0, 0);
                ctx.cmd.SetComputeFloatParam(d.Shader, s_Strength, d.Strength);
                ctx.cmd.DispatchCompute(d.Shader, d.Kernel, (d.Width + 7) / 8, (d.Height + 7) / 8, 1);
            });
        }

        public static void RecordTestPattern(RenderGraph rg, TextureHandle target, UniversalCameraData camera) =>
            RecordKernel(rg, "AGES Shadows Test Pattern", "AgesVsmFillPattern", target, camera, 1);

        public static void RecordFillLit(RenderGraph rg, TextureHandle target, UniversalCameraData camera) =>
            RecordKernel(rg, "AGES Shadows Clear", "AgesVsmFillLit", target, camera, 1);

        public static void RecordStrength(RenderGraph rg, TextureHandle target, UniversalCameraData camera, float strength)
        {
            if (strength < 0.999f) RecordKernel(rg, "AGES Shadows Strength", "AgesVsmApplyStrength", target, camera, strength);
        }

        class NormalData
        {
            public ComputeShader Shader;
            public int Kernel;
            public TextureHandle Depth, Normals, Output;
            public int Width, Height;
            public Matrix4x4 PixelToWorld;
            public Vector4 Eye;
        }

        /// <summary>
        /// The camera normals with those zeroed that don't belong to the visible
        /// surface (it wrote depth but no normal), so projection derives them from depth.
        /// </summary>
        public static TextureHandle RecordCleanNormals(RenderGraph rg, UniversalCameraData camera, TextureHandle depth, TextureHandle normals)
        {
            var cs = Compute;
            if (cs == null || !depth.IsValid() || !normals.IsValid()) return normals;
            int width = camera.cameraTargetDescriptor.width, height = camera.cameraTargetDescriptor.height;
            var output = rg.CreateTexture(new TextureDesc(width, height)
            {
                format = GraphicsFormat.R16G16B16A16_SFloat,
                enableRandomWrite = true,
                name = "_AgesVsmCleanNormals",
                filterMode = FilterMode.Point,
            });
            var view = camera.GetViewMatrix();
            var pixelToClip = Matrix4x4.identity; // the camera depth is a render texture
            pixelToClip.m00 = 2f / width;
            pixelToClip.m03 = -1f;
            pixelToClip.m11 = -2f / height;
            pixelToClip.m13 = 1f;
            Vector4 eye = camera.camera.orthographic ? (Vector4)camera.camera.transform.forward : (Vector4)camera.worldSpaceCameraPos;
            eye.w = camera.camera.orthographic ? 0 : 1;

            using var builder = rg.AddComputePass<NormalData>("AGES Shadows Normals", out var data);
            data.Shader = cs;
            data.Kernel = cs.FindKernel("AgesVsmCleanNormals");
            data.Depth = depth;
            data.Normals = normals;
            data.Output = output;
            data.Width = width;
            data.Height = height;
            data.PixelToWorld = (GL.GetGPUProjectionMatrix(camera.GetProjectionMatrix(), true) * view).inverse * pixelToClip;
            data.Eye = eye;
            builder.UseTexture(depth);
            builder.UseTexture(normals);
            builder.UseTexture(output, AccessFlags.Write);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(static (NormalData d, ComputeGraphContext ctx) =>
            {
                ctx.cmd.SetComputeTextureParam(d.Shader, d.Kernel, s_Depth, d.Depth);
                ctx.cmd.SetComputeTextureParam(d.Shader, d.Kernel, s_Normals, d.Normals);
                ctx.cmd.SetComputeTextureParam(d.Shader, d.Kernel, s_CleanNormals, d.Output);
                ctx.cmd.SetComputeIntParams(d.Shader, s_Size, d.Width, d.Height, 0, 0);
                ctx.cmd.SetComputeMatrixParam(d.Shader, s_PixelToWorld, d.PixelToWorld);
                ctx.cmd.SetComputeVectorParam(d.Shader, s_Eye, d.Eye);
                ctx.cmd.DispatchCompute(d.Shader, d.Kernel, (d.Width + 7) / 8, (d.Height + 7) / 8, 1);
            });
            return output;
        }

        class BindData
        {
            public TextureHandle Texture;
        }

        /// <summary>Binds the texture for the opaque passes that follow.</summary>
        public static void RecordBind(RenderGraph rg, TextureHandle texture)
        {
            EnsureKeywords();
            using var builder = rg.AddComputePass<BindData>("AGES Shadows Bind", out var data);
            data.Texture = texture;
            builder.UseTexture(texture);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetGlobalTextureAfterPass(texture, s_ScreenSpaceShadowmap);
            builder.SetRenderFunc(static (BindData d, ComputeGraphContext ctx) =>
            {
                ctx.cmd.SetKeyword(s_Shadows, false);
                ctx.cmd.SetKeyword(s_Cascades, false);
                ctx.cmd.SetKeyword(s_Screen, true);
                // Strength is already in the texture; no distance fade (VSM
                // covers the whole clipmap, not URP's shadow distance).
                ctx.cmd.SetGlobalVector(s_MainLightShadowParams, new Vector4(1, 0, 0, 0));
            });
        }

        class RestoreData
        {
            public bool Shadows;
            public int Cascades;
        }

        /// <summary>Puts URP's keywords back (run before transparents).</summary>
        public static void RecordRestore(RenderGraph rg, UniversalShadowData shadows)
        {
            EnsureKeywords();
            using var builder = rg.AddComputePass<RestoreData>("AGES Shadows Restore", out var data);
            data.Shadows = shadows.supportsMainLightShadows;
            data.Cascades = shadows.mainLightShadowCascadesCount;
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (RestoreData d, ComputeGraphContext ctx) =>
            {
                ctx.cmd.SetKeyword(s_Screen, false);
                ctx.cmd.SetKeyword(s_Shadows, d.Shadows && d.Cascades == 1);
                ctx.cmd.SetKeyword(s_Cascades, d.Shadows && d.Cascades > 1);
            });
        }
    }
}
