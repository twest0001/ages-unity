// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Prefiltered distant shadows: plates drawn only into coarser clipmap levels,
// where no ray of the receivers looks, so that any shadow comes from the
// filtered pools. A second frame reuses the cached pages and adds one plate to
// see the history blend.
using Ages.Shadows.Gpu;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Tests.Gpu
{
    internal static class VsmPrefilteredCheck
    {
        const float Margin = 0.06f;     // the blur of the second coarser level

        // Level 0 has radius 32, so a level's filtered pages keep casters above 32
        // (level 1) and above 64 (level 2).
        static Rect High1 => Rect.MinMaxRect(-0.6f, -0.3f, -0.2f, 0.3f);        // level 1, y 40: shadows
        static Rect Low1 => Rect.MinMaxRect(0.1f, -0.3f, 0.45f, 0.3f);          // level 1, y 10: too low
        static Rect High2 => Rect.MinMaxRect(-0.4f, 0.45f, 0.4f, 0.8f);         // level 2, y 80: shadows
        static Rect Low2 => Rect.MinMaxRect(-0.4f, -0.8f, 0.4f, -0.45f);        // level 2, y 40: too low
        static Rect Late => Rect.MinMaxRect(0.6f, -0.3f, 0.9f, 0.3f);           // level 1, y 40, second frame

        public static string Run(bool waves, bool receiverMasks = false)
        {
            using var rig = new VsmRig(16, 16, 3, receiverMasks: receiverMasks);
            rig.Pipeline.Kernels.UseWaves = waves;
            rig.Pipeline.PrefilteredDistant = true;
            for (int i = 0; i < rig.Levels.Length; i++)
                rig.Levels[i].HalfDepth = rig.Levels[i].Radius * 2f;
            rig.FillDepthPlane();                       // the receiver: y = 0

            var first = new RenderTexture(rig.Width, rig.Height, 0, GraphicsFormat.R8_UNorm) { enableRandomWrite = true };
            var second = new RenderTexture(rig.Width, rig.Height, 0, GraphicsFormat.R8_UNorm) { enableRandomWrite = true };
            first.Create();
            second.Create();
            try
            {
                CommandBuffer cmd = rig.BeginFrame(prevValid: false);
                rig.Pipeline.StagePageSetup(cmd, rig.Depth, default, false);
                WritePlates(rig, cmd, 1, High1, 40f, Low1, 10f);
                WritePlates(rig, cmd, 2, High2, 80f, Low2, 40f);
                rig.Pipeline.StagePostRaster(cmd);
                rig.Pipeline.StageProjectDirectional(cmd, VsmRig.FirstId, rig.Depth, default, false, first);
                rig.EndFrame(cmd);
                uint filtered = rig.Stats()[23];        // prefiltered distant pages

                cmd = rig.BeginFrame(prevValid: true);
                rig.Pipeline.StagePageSetup(cmd, rig.Depth, default, false);
                if (receiverMasks)
                {
                    // Moving casters are drawn again every frame with receiver masks.
                    WritePlates(rig, cmd, 1, High1, 40f, Low1, 10f);
                    WritePlates(rig, cmd, 2, High2, 80f, Low2, 40f);
                }
                WritePlates(rig, cmd, 1, Late, 40f, Late, 40f);
                rig.Pipeline.StagePostRaster(cmd);
                rig.Pipeline.StageProjectDirectional(cmd, VsmRig.FirstId, rig.Depth, default, false, second);
                rig.EndFrame(cmd);

                if (filtered == 0) return "no page was filtered";
                return Check(rig, Read(first), "first", filtered, late: false) ??
                       Check(rig, Read(second), "second", rig.Stats()[23], late: true);
            }
            finally
            {
                first.Release();
                second.Release();
                UnityEngine.Object.DestroyImmediate(first);
                UnityEngine.Object.DestroyImmediate(second);
            }
        }

        static NativeArray<byte> Read(RenderTexture texture)
        {
            var request = AsyncGPUReadback.Request(texture, 0);
            request.WaitForCompletion();
            return request.GetData<byte>();
        }

        static void WritePlates(VsmRig rig, CommandBuffer cmd, int level, Rect a, float aHeight, Rect b, float bHeight)
        {
            var cs = rig.Tests;
            int k = cs.FindKernel("AgesVsmTestWritePlates");
            var r = rig.Pipeline.Resources;
            var rows = new Vector4[48];
            Matrix4x4 uv = rig.WorldToShadowUv(level), inverse = uv.inverse;
            for (int i = 0; i < 4; i++)
            {
                rows[i] = inverse.GetColumn(i);
                rows[4 + i] = uv.GetColumn(i);
            }
            cmd.SetComputeConstantBufferParam(cs, AgesVsmShaderIds.Constants, r.Constants[rig.Pipeline.CurrentIndex],
                                              0, AgesVsmConstants.FrameConstantWords * 4);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmPageMetadataIn", r.PageMetadata);
            cmd.SetComputeVectorArrayParam(cs, "_AgesVsmTestFaceRows", rows);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestFirstId", VsmRig.FirstId + level);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestFaceCount", 1);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestOrtho", 1);
            cmd.SetComputeVectorArrayParam(cs, "_AgesVsmTestPlates", new[]
            {
                new Vector4(a.xMin, a.yMin, a.xMax, a.yMax), new Vector4(b.xMin, b.yMin, b.xMax, b.yMax),
            });
            cmd.SetComputeVectorParam(cs, "_AgesVsmTestPlateHeights", new Vector4(aHeight, bHeight, 0f, 0f));
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.PhysicalPool, r.PhysicalPool);
            cmd.DispatchCompute(cs, k, 16, 16, r.MaxPages);
        }

        // Positive inside the rectangle by this much.
        static float Inside(Rect r, float x, float z) => Mathf.Min(x - r.xMin, r.xMax - x, z - r.yMin, r.yMax - z);

        static string Check(VsmRig rig, NativeArray<byte> factor, string frame, uint filtered, bool late)
        {
            AgesVsmViewData view = rig.View;
            Matrix4x4 toWorld = view.PixelToTranslatedWorld;
            float d = rig.Depth.GetPixel(0, 0).r;
            int lit = 0, litRight = 0, shadowed = 0, shadowedRight = 0, blended = 0;
            long blendSum = 0;
            for (int y = 0; y < rig.Height; y++)
                for (int x = 0; x < rig.Width; x++)
                {
                    Vector4 h = toWorld * new Vector4(x + 0.5f, y + 0.5f, d, 1f);
                    float worldX = h.x / h.w + view.CameraPosition.x, worldZ = h.z / h.w + view.CameraPosition.z;
                    byte value = factor[y * rig.Width + x];
                    float shadow = Mathf.Max(Inside(High1, worldX, worldZ), Inside(High2, worldX, worldZ));
                    float added = Inside(Late, worldX, worldZ);
                    if (shadow > Margin) { shadowed++; if (value <= 40) shadowedRight++; }
                    else if (late && added > Margin) { blended++; blendSum += value; }
                    else if (shadow < -Margin && (!late || added < -Margin)) { lit++; if (value >= 215) litRight++; }
                }
            float blend = blended > 0 ? blendSum / (255f * blended) : 0f;
            Debug.Log($"AGES-INFO prefiltered {frame} frame: {filtered} pages, lit {litRight}/{lit}, " +
                      $"shadowed {shadowedRight}/{shadowed}, new plate {blend:F3} over {blended}");
            if (lit < 500 || shadowed < 500) return "the test view does not cover both: " + lit + " lit, " + shadowed + " shadowed";
            if (litRight < lit * 0.98f) return frame + " frame: lit " + litRight + " of " + lit;
            if (shadowedRight < shadowed * 0.98f) return frame + " frame: shadowed " + shadowedRight + " of " + shadowed;
            // One frame of 0.87 history keeps most of the light of a new caster.
            if (late && (blended < 200 || blend < 0.8f || blend > 0.93f)) return "history blend " + blend;
            return null;
        }
    }
}
