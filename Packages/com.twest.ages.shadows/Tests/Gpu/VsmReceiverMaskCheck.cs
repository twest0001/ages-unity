// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Receiver masks: the bits marking sets against the pixels projected on the CPU,
// the bits carried up to a coarser level, the mip hierarchy, the caster test on
// many rects and the debug view.
using System;
using System.Collections.Generic;
using Ages.Shadows.Gpu;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Tests.Gpu
{
    internal static class VsmReceiverMaskCheck
    {
        const int Texels = 16384;
        const int BitTexels = 16;           // virtual texels per mask bit
        const int Bits = Texels / BitTexels;

        public static string Run(bool waves)
        {
            using var rig = new VsmRig(16, 16, 3, coarseFromIndex: 2, receiverMasks: true);
            rig.Pipeline.Kernels.UseWaves = waves;
            rig.Pipeline.PrefilteredDistant = true;         // for the requests of coarser levels
            float depth = rig.FillDepthPlane();

            var output = new RenderTexture(rig.Width, rig.Height, 0, GraphicsFormat.R8G8B8A8_UNorm) { enableRandomWrite = true };
            output.Create();
            try
            {
                CommandBuffer cmd = rig.BeginFrame(prevValid: false);
                rig.Pipeline.StagePageSetup(cmd, rig.Depth, default, false);
                rig.Pipeline.StagePostRaster(cmd);
                rig.Pipeline.StageDebugView(cmd, VsmRig.FirstId, AgesVsmDebugView.ReceiverMask, rig.Depth, output);
                rig.EndFrame(cmd);

                var mask = rig.Pipeline.Resources.ReceiverMask[rig.Pipeline.CurrentIndex];
                var mips = new uint[6][];
                for (int mip = 0; mip < mips.Length; mip++)
                {
                    var request = AsyncGPUReadback.Request(mask, mip);
                    request.WaitForCompletion();
                    mips[mip] = request.GetData<uint>().ToArray();
                }

                HashSet<Vector2Int> level0 = LevelBits(mips[0], mask.width, 0);
                return CheckMarked(rig, depth, level0)
                       ?? CheckCoarser(level0, LevelBits(mips[0], mask.width, 1), LevelBits(mips[0], mask.width, 2))
                       ?? CheckHierarchy(mips, mask.width, level0)
                       ?? CheckCasterTest(rig, mask, level0)
                       ?? CheckDebug(output);
            }
            finally
            {
                output.Release();
                UnityEngine.Object.DestroyImmediate(output);
            }
        }

        // The set bits of one level, in bits of its own 1024 x 1024.
        static HashSet<Vector2Int> LevelBits(uint[] words, int width, int level)
        {
            Vector2Int origin = VsmRig.TableOrigin(level) * 2;      // in mask words
            var set = new HashSet<Vector2Int>();
            for (int y = 0; y < Bits / 4; y++)
                for (int x = 0; x < Bits / 4; x++)
                {
                    uint word = words[(origin.y + y) * width + origin.x + x];
                    for (int bit = 0; bit < 16; bit++)
                        if ((word & (1u << bit)) != 0) set.Add(new Vector2Int(x * 4 + bit % 4, y * 4 + bit / 4));
                }
            return set;
        }

        static string CheckMarked(VsmRig rig, float depth, HashSet<Vector2Int> actual)
        {
            AgesVsmViewData view = rig.View;
            Matrix4x4 toWorld = view.PixelToTranslatedWorld, toUv = rig.WorldToShadowUv(0);
            var expected = new HashSet<Vector2Int>();
            int stride = AgesVsmViewData.Settings.Default.MarkingStride;
            for (int y = 0; y < rig.Height; y += stride)
                for (int x = 0; x < rig.Width; x += stride)
                {
                    Vector4 h = toWorld * new Vector4(x + 0.5f, y + 0.5f, depth, 1f);
                    Vector3 uv = toUv.MultiplyPoint3x4((Vector3)h / h.w + view.CameraPosition);
                    expected.Add(new Vector2Int((int)(uv.x * Texels) / BitTexels, (int)(uv.y * Texels) / BitTexels));
                }
            int missing = 0, extra = 0;
            foreach (var b in expected) if (!actual.Contains(b)) missing++;
            foreach (var b in actual) if (!expected.Contains(b)) extra++;
            Debug.Log($"AGES-INFO receiver mask: {expected.Count} bits expected, {actual.Count} set, {missing} missing, {extra} extra");
            if (expected.Count < 500) return "the view covers too few mask bits: " + expected.Count;
            return missing + extra > expected.Count / 200 ? $"marking: {missing} missing, {extra} extra bits" : null;
        }

        // Level 1 is reached by no pixel: its bits are level 0's, carried up with
        // the page requests. Level 2 is a coarse level, wanted whole at its centre.
        static string CheckCoarser(HashSet<Vector2Int> level0, HashSet<Vector2Int> level1, HashSet<Vector2Int> level2)
        {
            var expected = new HashSet<Vector2Int>();
            foreach (var b in level0) expected.Add(new Vector2Int((b.x + Bits / 2) >> 1, (b.y + Bits / 2) >> 1));
            if (!expected.SetEquals(level1)) return $"level 1: {level1.Count} bits, expected {expected.Count} from level 0";
            return level2.Count == 4 * 64 ? null : "coarse level: " + level2.Count + " bits, expected four full pages";
        }

        static string CheckHierarchy(uint[][] mips, int width, HashSet<Vector2Int> level0)
        {
            Vector2Int origin = VsmRig.TableOrigin(0);
            for (int mip = 1; mip < mips.Length; mip++)
            {
                var expected = new HashSet<Vector2Int>();
                foreach (var b in level0) expected.Add(new Vector2Int((origin.x * 8 + b.x) >> mip, (origin.y * 8 + b.y) >> mip));
                var actual = new HashSet<Vector2Int>();
                int w = width >> mip;
                // The words over the level's table.
                for (int y = (origin.y * 2) >> mip; y <= (origin.y * 2 + Bits / 4 - 1) >> mip; y++)
                    for (int x = (origin.x * 2) >> mip; x <= (origin.x * 2 + Bits / 4 - 1) >> mip; x++)
                        for (int bit = 0; bit < 16; bit++)
                            if ((mips[mip][y * w + x] & (1u << bit)) != 0) actual.Add(new Vector2Int(x * 4 + bit % 4, y * 4 + bit / 4));
                if (!expected.SetEquals(actual)) return $"mask mip {mip}: {actual.Count} bits, expected {expected.Count}";
            }
            return null;
        }

        static string CheckCasterTest(VsmRig rig, RenderTexture mask, HashSet<Vector2Int> level0)
        {
            const int count = 2048;
            var random = new System.Random(5);
            var rects = new uint[count * 4];
            var expected = new uint[count];
            int hits = 0;
            for (int i = 0; i < count; i++)
            {
                // Mostly around what the camera sees (the middle), from a texel to thousands.
                int size = (int)Math.Pow(2, random.NextDouble() * 12);
                int spread = i % 8 == 0 ? 8000 : 700;
                var lo = new Vector2Int(Mathf.Clamp(Texels / 2 + random.Next(-spread, spread) - size / 2, 0, Texels - 1),
                                        Mathf.Clamp(Texels / 2 + random.Next(-spread, spread) - size / 2, 0, Texels - 1));
                var hi = new Vector2Int(Mathf.Min(lo.x + size, Texels - 1), Mathf.Min(lo.y + random.Next(1, size + 1), Texels - 1));
                rects[i * 4] = (uint)lo.x; rects[i * 4 + 1] = (uint)lo.y;
                rects[i * 4 + 2] = (uint)hi.x; rects[i * 4 + 3] = (uint)hi.y;

                // The test reads the mip where the rect spans at most two half pages,
                // so it sees whole blocks of that size.
                int m = 0;
                while ((hi.x >> 6 >> m) - (lo.x >> 6 >> m) > 1 || (hi.y >> 6 >> m) - (lo.y >> 6 >> m) > 1) m++;
                int x0 = lo.x / BitTexels >> m << m, x1 = (hi.x / BitTexels >> m) + 1 << m;
                int y0 = lo.y / BitTexels >> m << m, y1 = (hi.y / BitTexels >> m) + 1 << m;
                foreach (var b in level0)
                    if (b.x >= x0 && b.x < x1 && b.y >= y0 && b.y < y1) { expected[i] = 1; hits++; break; }
            }

            var cs = rig.Tests;
            int k = cs.FindKernel("AgesVsmTestMaskOverlap");
            using var input = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, 16);
            using var result = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, 4);
            input.SetData(rects);
            var r = rig.Pipeline.Resources;
            var cmd = new CommandBuffer { name = "vsm mask overlap test" };
            cmd.SetComputeConstantBufferParam(cs, AgesVsmShaderIds.Constants, r.Constants[rig.Pipeline.CurrentIndex],
                                              0, AgesVsmConstants.FrameConstantWords * 4);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmTestPages", input);
            cmd.SetComputeBufferParam(cs, k, "_AgesVsmTestOutput", result);
            cmd.SetComputeTextureParam(cs, k, AgesVsmShaderIds.ReceiverMask, mask);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestPageCount", count);
            cmd.SetComputeIntParam(cs, "_AgesVsmTestFirstId", VsmRig.FirstId);
            cmd.DispatchCompute(cs, k, (count + 63) / 64, 1, 1);
            Graphics.ExecuteCommandBuffer(cmd);
            cmd.Release();

            var actual = new uint[count];
            result.GetData(actual);
            int wrong = 0, first = -1;
            for (int i = 0; i < count; i++)
                if (actual[i] != expected[i]) { wrong++; if (first < 0) first = i; }
            Debug.Log($"AGES-INFO receiver mask caster test: {count} rects, {hits} hit, {wrong} wrong");
            if (hits < count / 10 || hits > count * 9 / 10) return "the rects do not cover both outcomes: " + hits;
            return wrong == 0 ? null
                : $"caster test: {wrong} wrong, first ({rects[first * 4]},{rects[first * 4 + 1]})-({rects[first * 4 + 2]},{rects[first * 4 + 3]}) gave {actual[first]}";
        }

        // The receiver plane fills the view, so most pages are largely covered.
        static string CheckDebug(RenderTexture output)
        {
            var request = AsyncGPUReadback.Request(output, 0);
            request.WaitForCompletion();
            var pixels = request.GetData<Color32>();
            int covered = 0;
            long red = 0;
            foreach (Color32 c in pixels)
                if (c.a > 200) { covered++; red += c.r; }
            if (covered < pixels.Length * 9 / 10) return "debug view covers " + covered + " pixels";
            return red / covered > 100 ? null : "debug view is dark: mean red " + red / covered;
        }
    }
}
