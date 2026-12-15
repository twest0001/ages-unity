// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Buffers and the procedural draw of one groom's strands. Cooked sections are
// uploaded as they are (layout: ages_hair_asset.h).
using System;
using System.Runtime.InteropServices;
using Unity.Collections;
using UnityEngine;

namespace Ages.Hair
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed unsafe class HairRenderer : IDisposable
    {
        const int AssetHeader = 32, GroomHeader = 64, BindingHeader = 48, SectionSize = 24;
        static Material s_Default;

        readonly MaterialPropertyBlock _block = new MaterialPropertyBlock();
        readonly System.Collections.Generic.List<GraphicsBuffer> _buffers = new System.Collections.Generic.List<GraphicsBuffer>();
        GraphicsBuffer _vertices;
        readonly int[] _segmentsBefore; // [curve count + 1], segments of the curves before each
        float _maxRadius;
        Bounds _bounds;

        static ReadOnlySpan<T> Section<T>(byte[] blob, int headerSize, int index) where T : unmanaged
        {
            int at = AssetHeader + headerSize + index * SectionSize;
            int offset = checked((int)BitConverter.ToUInt64(blob, at + 8));
            int count = checked((int)BitConverter.ToUInt64(blob, at + 16));
            return MemoryMarshal.Cast<byte, T>(new ReadOnlySpan<byte>(blob, offset, count * sizeof(T)));
        }

        GraphicsBuffer Upload<T>(string name, ReadOnlySpan<T> data) where T : unmanaged
        {
            var buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, data.Length, sizeof(T));
            buffer.SetData(data.ToArray());
            _buffers.Add(buffer);
            _block.SetBuffer(name, buffer);
            return buffer;
        }

        /// <summary>The blobs were validated when the library registered them.</summary>
        public HairRenderer(byte[] groom, byte[] binding, int pointsPerGuide)
        {
            Upload("_HairPoints", Section<AgesHairPoint>(groom, GroomHeader, 0));
            Upload("_HairInterp", Section<AgesHairInterp>(groom, GroomHeader, 2));
            var curves = Section<AgesHairCurve>(groom, GroomHeader, 1);
            var segments = new System.Collections.Generic.List<Vector2Int>();
            _segmentsBefore = new int[curves.Length + 1];
            for (int c = 0; c < curves.Length; c++)
            {
                for (uint p = 0; p + 1 < curves[c].point_count; p++)
                    segments.Add(new Vector2Int((int)(curves[c].first_point + p), c));
                _segmentsBefore[c + 1] = segments.Count;
            }
            var table = new GraphicsBuffer(GraphicsBuffer.Target.Structured, segments.Count, sizeof(Vector2Int));
            table.SetData(segments);
            _buffers.Add(table);
            _block.SetBuffer("_HairSegments", table);

            if (binding != null)
            {
                Upload("_HairTriangles", Section<AgesHairTriangle>(binding, BindingHeader, 1));
                Upload("_HairRoots", Section<AgesHairRoot>(binding, BindingHeader, 2));
                var rest = Section<Vector3>(binding, BindingHeader, 4);
                Upload("_HairRestVertices", rest);
                _vertices = Upload("_HairVertices", rest);
            }
            else
            {
                // Unused by the shader but every declared buffer needs one bound.
                ReadOnlySpan<Vector4> none = new Vector4[1];
                Upload("_HairTriangles", none);
                Upload("_HairRoots", none);
                var dummy = new Vector3[1];
                Upload<Vector3>("_HairRestVertices", dummy);
                Upload<Vector3>("_HairVertices", dummy);
            }
            _block.SetInteger("_HairBound", binding != null ? 1 : 0);
            _block.SetInteger("_HairPointsPerGuide", pointsPerGuide);

            // Groom header: max_radius follows bounds_min.
            _maxRadius = BitConverter.ToSingle(groom, AssetHeader + 32 + 12);
            var min = new Vector3(BitConverter.ToSingle(groom, AssetHeader + 32), BitConverter.ToSingle(groom, AssetHeader + 36),
                                  BitConverter.ToSingle(groom, AssetHeader + 40));
            var max = new Vector3(BitConverter.ToSingle(groom, AssetHeader + 48), BitConverter.ToSingle(groom, AssetHeader + 52),
                                  BitConverter.ToSingle(groom, AssetHeader + 56));
            _bounds.SetMinMax(min, max);
        }

        /// <summary>Projected height of the groom's bounds in pixels; infinite-like without a camera.</summary>
        public float ScreenPixels(Camera camera, Transform transform)
        {
            const float full = 1e6f;
            if (camera == null) return full;
            float height = 2f * _bounds.extents.magnitude * Mathf.Abs(transform.lossyScale.x);
            if (camera.orthographic)
                return height / Mathf.Max(2f * camera.orthographicSize, 1e-6f) * camera.pixelHeight;
            float distance = Vector3.Distance(camera.transform.position, transform.TransformPoint(_bounds.center));
            float view = 2f * distance * Mathf.Tan(0.5f * camera.fieldOfView * Mathf.Deg2Rad);
            return view > 1e-6f ? Mathf.Min(full, height / view * camera.pixelHeight) : full;
        }

        static readonly UnityEngine.Rendering.SphericalHarmonicsL2[] s_Sh = new UnityEngine.Rendering.SphericalHarmonicsL2[1];

        /// <summary>Draws the first `curves` strands (shuffled at cook time), widened by `widthScale`.</summary>
        public void Draw(Material material, Transform transform, GraphicsBuffer deltas, NativeArray<Vector3> vertices, int layer,
                         int curves, float widthScale, UnityEngine.Rendering.SphericalHarmonicsL2? lightProbe = null)
        {
            if (material == null)
            {
                if (s_Default == null)
                {
                    var shader = Shader.Find("AGES/Hair/Strands");
                    if (shader == null) return;
                    s_Default = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
                }
                material = s_Default;
            }
            if (_vertices != null && vertices.IsCreated) _vertices.SetData(vertices);
            _block.SetBuffer("_HairDeltas", deltas);
            _block.SetMatrix("_HairLocalToWorld", transform.localToWorldMatrix);
            float scale = Mathf.Abs(transform.lossyScale.x);
            _block.SetFloat("_HairRadius", _maxRadius * scale * widthScale);

            var world = new Bounds(transform.TransformPoint(_bounds.center),
                                   Vector3.one * (2f * _bounds.extents.magnitude * scale + 1f));
            var parameters = new RenderParams(material) { matProps = _block, worldBounds = world, layer = layer,
                shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.On, receiveShadows = true,
                lightProbeUsage = lightProbe.HasValue ? UnityEngine.Rendering.LightProbeUsage.CustomProvided : UnityEngine.Rendering.LightProbeUsage.BlendProbes };
            if (lightProbe.HasValue) { s_Sh[0] = lightProbe.Value; _block.CopySHCoefficientArraysFrom(s_Sh); }
            int segments = _segmentsBefore[Mathf.Clamp(curves, 0, _segmentsBefore.Length - 1)];
            if (segments > 0) Graphics.RenderPrimitives(parameters, MeshTopology.Triangles, segments * 6);
        }

        public void Dispose()
        {
            foreach (var b in _buffers) b.Release();
            _buffers.Clear();
        }
    }
}
