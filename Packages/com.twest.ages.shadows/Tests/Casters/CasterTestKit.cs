// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: shared pieces of the caster tests (raster views, a registry, a
// CPU reference rasteriser, pool readback).
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Shadows.Tests.Casters
{
    /// <summary>An orthographic light view: clip rows over world space.</summary>
    public struct TestView
    {
        public Vector4 RowX, RowY, RowZ;  // world -> clip (x right, y up, z reversed depth)
        public Vector3 PreViewTranslation;
        public int TargetId, Mip;
        public float LodScale;
        public uint Flags;

        public int Resolution => AgesVsmConstants.VirtualResolution >> Mip;

        /// <summary>Looks down -Y over the square [centre +- half] in x and z; depth 1 at yTop.</summary>
        public static TestView Down(Vector2 centreXz, float half, float yBottom, float yTop, int mip, int targetId = 0)
        {
            float k = 1f / half, d = 1f / (yTop - yBottom);
            return new TestView
            {
                RowX = new Vector4(k, 0, 0, -centreXz.x * k),
                RowY = new Vector4(0, 0, k, -centreXz.y * k),
                RowZ = new Vector4(0, d, 0, -yBottom * d),
                PreViewTranslation = new Vector3(3.25f, 0.5f, -1.5f),
                TargetId = targetId,
                Mip = mip,
                LodScale = (AgesVsmConstants.VirtualResolution >> mip) / (2f * half),
                Flags = AgesVsmH.AGES_VSM_VIEW_FLAG_ORTHO,
            };
        }

        public unsafe AgesVsmRasterView ToRecord()
        {
            var v = new AgesVsmRasterView
            {
                target_id = TargetId,
                mip_level_and_count = (uint)(Mip | (1 << 8)),
                lod_scale = LodScale,
                flags = Flags,
                prev_target_id = -1,
            };
            var rows = new[] { RowX, RowY, RowZ, new Vector4(0, 0, 0, 1) };
            var t = PreViewTranslation;
            for (int r = 0; r < 4; r++)
            {
                // The matrix takes translated world: undo the translation in w.
                var row = rows[r];
                float w = row.w - (row.x * t.x + row.y * t.y + row.z * t.z);
                v.translated_world_to_clip[r * 4] = row.x;
                v.translated_world_to_clip[r * 4 + 1] = row.y;
                v.translated_world_to_clip[r * 4 + 2] = row.z;
                v.translated_world_to_clip[r * 4 + 3] = w;
            }
            for (int a = 0; a < 3; a++)
                v.pre_view_translation_high[a] = t[a];
            return v;
        }

        /// <summary>World position to virtual texel (x, y) and depth, in double.</summary>
        public void Project(double x, double y, double z, out double u, out double v, out double depth)
        {
            double cx = RowX.x * x + RowX.y * y + RowX.z * z + RowX.w;
            double cy = RowY.x * x + RowY.y * y + RowY.z * z + RowY.w;
            depth = RowZ.x * x + RowZ.y * y + RowZ.z * z + RowZ.w;
            u = (cx * 0.5 + 0.5) * Resolution;
            v = (0.5 - 0.5 * cy) * Resolution;
        }
    }

    /// <summary>Depth buffer rasterised on the CPU with the casters' fill rule.</summary>
    public sealed class ReferenceRaster
    {
        public readonly int Size;
        public readonly float[] Depth;
        public readonly bool[] OnEdge; // texel centre within 1/50 texel of some triangle edge
        public readonly float[] Slope; // |dz/dx| + |dz/dy| per texel of the triangle that won

        /// <summary>
        /// How much depth may differ because a GPU vertex, transformed in float,
        /// snapped one 1/256 subpixel away from the reference's double one.
        /// </summary>
        public float Snapping(int i) => Slope[i] / 256f;

        public ReferenceRaster(int size)
        {
            Size = size;
            Depth = new float[size * size];
            OnEdge = new bool[size * size];
            Slope = new float[size * size];
        }

        public void Triangle(double ax, double ay, double az, double bx, double by, double bz, double cx, double cy, double cz)
        {
            long pax = (long)Math.Round(ax * 256), pay = (long)Math.Round(ay * 256);
            long pbx = (long)Math.Round(bx * 256), pby = (long)Math.Round(by * 256);
            long pcx = (long)Math.Round(cx * 256), pcy = (long)Math.Round(cy * 256);
            long area = (pbx - pax) * (pcy - pay) - (pby - pay) * (pcx - pax);
            if (area == 0)
                return;
            if (area < 0)
            {
                (pbx, pcx) = (pcx, pbx);
                (pby, pcy) = (pcy, pby);
                (bz, cz) = (cz, bz);
                area = -area;
            }
            long minX = Math.Max(0, (Math.Min(pax, Math.Min(pbx, pcx)) >> 8) - 1);
            long maxX = Math.Min(Size - 1, (Math.Max(pax, Math.Max(pbx, pcx)) >> 8) + 1);
            long minY = Math.Max(0, (Math.Min(pay, Math.Min(pby, pcy)) >> 8) - 1);
            long maxY = Math.Min(Size - 1, (Math.Max(pay, Math.Max(pby, pcy)) >> 8) + 1);
            // Edge function steps per texel give the depth plane's gradient.
            double dzdx = 256.0 * ((pcy - pay) * (bz - az) + (pay - pby) * (cz - az)) / area;
            double dzdy = 256.0 * ((pax - pcx) * (bz - az) + (pbx - pax) * (cz - az)) / area;
            float slope = (float)(Math.Abs(dzdx) + Math.Abs(dzdy));
            for (long y = minY; y <= maxY; y++)
                for (long x = minX; x <= maxX; x++)
                {
                    long sx = x * 256 + 128, sy = y * 256 + 128;
                    long w0 = Edge(pbx, pby, pcx, pcy, sx, sy, out bool e0);
                    long w1 = Edge(pcx, pcy, pax, pay, sx, sy, out bool e1);
                    long w2 = Edge(pax, pay, pbx, pby, sx, sy, out bool e2);
                    long i = y * Size + x;
                    if ((e0 || e1 || e2) && w0 >= -2000000 && w1 >= -2000000 && w2 >= -2000000)
                        OnEdge[i] = true;
                    if (!Inside(w0, pcx - pbx, pcy - pby) || !Inside(w1, pax - pcx, pay - pcy) ||
                        !Inside(w2, pbx - pax, pby - pay))
                        continue;
                    double depth = az + (double)w1 / area * (bz - az) + (double)w2 / area * (cz - az);
                    float d = (float)Math.Min(depth, 1.0);
                    if (d > Depth[i])
                    {
                        Depth[i] = d;
                        Slope[i] = slope;
                    }
                }
        }

        static long Edge(long x0, long y0, long x1, long y1, long px, long py, out bool near)
        {
            long dx = x1 - x0, dy = y1 - y0;
            long w = dx * (py - y0) - dy * (px - x0);
            near = Math.Abs(w) <= Math.Sqrt((double)dx * dx + (double)dy * dy) * (256.0 / 50.0);
            return w;
        }

        static bool Inside(long w, long dx, long dy) => w + ((dy < 0 || (dy == 0 && dx > 0)) ? 0 : -1) >= 0;
    }

    /// <summary>A registry that only records what the backend asked for.</summary>
    public sealed class TestRegistry : IAgesVsmCasterRegistry
    {
        public sealed class Caster
        {
            public AgesVsmCasterInfo Info;
            public AgesVsmGpuInstance[] Records;
            public int Updates;
            public int First;           // index of Records[0] in the instance buffer
        }

        public readonly Dictionary<ulong, Caster> Casters = new Dictionary<ulong, Caster>();
        public int Added, Updated, Removed;
        ulong m_Next = 1;
        int m_Instances;

        public AgesVsmCasterSlot Add(in AgesVsmCasterInfo info, int instanceCount)
        {
            ulong handle = m_Next++;
            Casters.Add(handle, new Caster { Info = info, Records = new AgesVsmGpuInstance[instanceCount], First = m_Instances });
            var slot = new AgesVsmCasterSlot(handle, m_Instances, instanceCount, (uint)handle - 1);
            m_Instances += instanceCount;
            Added++;
            return slot;
        }

        public void Update(in AgesVsmCasterSlot slot, in AgesVsmCasterInfo info)
        {
            Casters[slot.Handle].Info = info;
            Casters[slot.Handle].Updates++;
            Updated++;
        }

        public void Notify(in AgesVsmCasterSlot slot, AgesVsmCasterEventType evt) { }

        public void Remove(in AgesVsmCasterSlot slot)
        {
            Casters.Remove(slot.Handle);
            Removed++;
        }

        public void WriteInstances(in AgesVsmCasterSlot slot, ReadOnlySpan<AgesVsmGpuInstance> records) =>
            records.CopyTo(Casters[slot.Handle].Records);
    }

    /// <summary>A pool texture array and its readback.</summary>
    public sealed class TestPool : IDisposable
    {
        public readonly RenderTexture Texture;

        public TestPool(int width, int height, int slices, uint fill = 0)
        {
            var d = new RenderTextureDescriptor(width, height)
            {
                graphicsFormat = GraphicsFormat.R32_UInt,
                depthStencilFormat = GraphicsFormat.None,
                dimension = TextureDimension.Tex2DArray,
                volumeDepth = slices,
                enableRandomWrite = true,
                msaaSamples = 1,
            };
            Texture = new RenderTexture(d) { name = "AgesVsm TestPool" };
            Texture.Create();
            Fill(fill);
        }

        public void Fill(uint value)
        {
            var cs = Gpu.TestTextures();
            int kernel = cs.FindKernel("Fill");
            cs.SetInt("_Width", Texture.width);
            cs.SetInt("_Height", Texture.height);
            cs.SetInt("_Value", unchecked((int)value));
            cs.SetTexture(kernel, "_TargetArray", Texture);
            for (int s = 0; s < Texture.volumeDepth; s++)
            {
                cs.SetInt("_Slice", s);
                cs.Dispatch(kernel, (Texture.width + 7) / 8, (Texture.height + 7) / 8, 1);
            }
        }

        public uint[] Read(int slice)
        {
            var request = AsyncGPUReadback.Request(Texture, 0, 0, Texture.width, 0, Texture.height, slice, 1);
            request.WaitForCompletion();
            if (request.hasError)
                throw new InvalidOperationException("pool readback failed");
            return request.GetData<uint>().ToArray();
        }

        public void Dispose()
        {
            Texture.Release();
            UnityEngine.Object.DestroyImmediate(Texture);
        }
    }

    public static class Gpu
    {
        public static ComputeShader TestTextures()
        {
            const string path = "Packages/com.twest.ages.shadows/Shaders/Tests/Casters/AgesVsmTestTextures.compute";
            var cs = UnityEditor.AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
            CasterValidator.Require(cs != null, $"missing {path}");
            return cs;
        }

        /// <summary>An R32_UInt texture with one array of texels per mip level.</summary>
        public static RenderTexture UIntTexture(int width, int height, params uint[][] mips)
        {
            var d = new RenderTextureDescriptor(width, height)
            {
                graphicsFormat = GraphicsFormat.R32_UInt,
                depthStencilFormat = GraphicsFormat.None,
                enableRandomWrite = true,
                useMipMap = mips.Length > 1,
                autoGenerateMips = false,
                mipCount = mips.Length,
                msaaSamples = 1,
            };
            var texture = new RenderTexture(d) { name = "AgesVsm TestTable", filterMode = FilterMode.Point };
            texture.Create();
            var cs = TestTextures();
            int kernel = cs.FindKernel("Upload");
            for (int level = 0; level < mips.Length; level++)
            {
                int w = Math.Max(1, width >> level), h = Math.Max(1, height >> level);
                using var source = Structured(mips[level]);
                cs.SetInt("_Width", w);
                cs.SetInt("_Height", h);
                cs.SetBuffer(kernel, "_Source", source);
                cs.SetTexture(kernel, "_Target", texture, level);
                cs.Dispatch(kernel, (w + 7) / 8, (h + 7) / 8, 1);
            }
            return texture;
        }

        public static void Destroy(RenderTexture texture)
        {
            texture.Release();
            UnityEngine.Object.DestroyImmediate(texture);
        }

        public static T[] Read<T>(GraphicsBuffer buffer) where T : unmanaged
        {
            var request = AsyncGPUReadback.Request(buffer);
            request.WaitForCompletion();
            if (request.hasError)
                throw new InvalidOperationException("buffer readback failed");
            return request.GetData<T>().ToArray();
        }

        public static GraphicsBuffer Structured<T>(T[] data) where T : unmanaged
        {
            var b = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Math.Max(1, data.Length),
                                       Unity.Collections.LowLevel.Unsafe.UnsafeUtility.SizeOf<T>());
            if (data.Length > 0)
                b.SetData(data);
            return b;
        }
    }
}
