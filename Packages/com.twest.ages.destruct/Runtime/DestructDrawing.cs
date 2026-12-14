// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Destruct
{
    /// <summary>
    /// Draws destructibles that share a collection with one draw per submesh: their
    /// piece transforms go into one buffer, instance i at i * node count, and the
    /// collection mesh is drawn once per instance (AGES/Destruction/Lit reads
    /// SV_InstanceID). One destructible is the same with a single instance.
    /// </summary>
    internal sealed unsafe class DestructDrawBatch : IDisposable
    {
        static readonly int s_Pieces = Shader.PropertyToID("_AgesPieces");
        static readonly int s_NodeCount = Shader.PropertyToID("_AgesNodeCount");

        GraphicsBuffer _buffer;
        AgesTransform[] _transforms = Array.Empty<AgesTransform>();
        AgesDestructObject[] _objects = Array.Empty<AgesDestructObject>();
        uint[] _first = Array.Empty<uint>();
        readonly MaterialPropertyBlock _block = new MaterialPropertyBlock();

        /// <summary>
        /// True when this machine can draw destructibles: the pieces go to the shader in a structured
        /// GraphicsBuffer, which needs compute shader support and a real graphics device. Headless
        /// players (-batchmode -nographics) have neither; there <see cref="Draw"/> returns at once and
        /// the callers still hand the transforms to <see cref="AgesDestructible"/> (Placed).
        /// </summary>
        public static bool CanDraw => s_CanDrawOverride ?? (SystemInfo.supportsComputeShaders && SystemInfo.graphicsDeviceType != GraphicsDeviceType.Null);

        /// <summary>Tests only: force <see cref="CanDraw"/> (null = ask the hardware).</summary>
        internal static bool? s_CanDrawOverride;
        static bool s_ToldNoDraw;

        /// <summary>True once a GraphicsBuffer has been made for the pieces.</summary>
        internal bool HasBuffer => _buffer != null;

        /// <summary>Piece transforms of the last Write, instance i at i * node count.</summary>
        public AgesTransform[] Transforms => _transforms;

        /// <summary>Reads the piece transforms of `items` (all of `collection`, all in `world`).</summary>
        public int Write(AgesDestructionWorld world, DestructCollectionAsset collection, List<AgesDestructible> items)
        {
            int n = collection.nodeCount, count = items.Count;
            if (count == 0 || n == 0) return 0;
            if (_objects.Length < count)
            {
                _objects = new AgesDestructObject[Mathf.NextPowerOfTwo(count)];
                _first = new uint[_objects.Length];
            }
            if (_transforms.Length < count * n) _transforms = new AgesTransform[Mathf.NextPowerOfTwo(count) * n];
            for (int i = 0; i < count; i++)
            {
                _objects[i] = items[i].Handle;
                _first[i] = (uint)(i * n);
            }
            fixed (AgesTransform* output = _transforms)
            fixed (AgesDestructObject* objects = _objects)
            fixed (uint* first = _first)
            {
                var batch = new AgesDestructPiecesBatch
                {
                    world = world.Handle,
                    objects = new AgesCview { data = objects, count = (ulong)count, stride = (uint)sizeof(AgesDestructObject) },
                    first_slot = new AgesCview { data = first, count = (ulong)count, stride = sizeof(uint) },
                    @out = new AgesView { data = output, count = (ulong)_transforms.Length, stride = (uint)sizeof(AgesTransform) },
                };
                AgesCore.Check(DestructSystem.Api.pieces_write_range(DestructSystem.Context, &batch, 0, (uint)count), "pieces_write_range");
            }
            return count;
        }

        /// <summary>Draws `instances` instances from the transforms in <see cref="Transforms"/>.</summary>
        public void Draw(DestructCollectionAsset collection, int instances, int layer, Camera camera = null)
        {
            var mesh = collection.renderMesh;
            if (mesh == null || instances == 0 || Ages.AgesGraphics.ShadersCompiling) return;
            if (!CanDraw)
            {
                // without this the GraphicsBuffer constructor threw every frame on headless players, and the throw
                // also skipped Placed() for every destructible after it
                if (!s_ToldNoDraw) { s_ToldNoDraw = true; Debug.Log("AGES Destruct: no compute shader support on this machine (headless?); destructibles are simulated but not drawn."); }
                return;
            }
            int n = collection.nodeCount, total = instances * n;
            if (_buffer == null || _buffer.count < total)
            {
                _buffer?.Dispose();
                _buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Mathf.NextPowerOfTwo(total), sizeof(AgesTransform));
            }
            _buffer.SetData(_transforms, 0, 0, total);
            if (!Bounds(mesh, total, out var bounds)) return;
            _block.SetBuffer(s_Pieces, _buffer);
            _block.SetFloat(s_NodeCount, n);
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                var material = collection.MaterialForSubmesh(s);
                if (material == null) continue;
                var rp = new RenderParams(material)
                {
                    worldBounds = bounds,
                    matProps = _block,
                    layer = layer,
                    camera = camera,
                    shadowCastingMode = ShadowCastingMode.On,
                    receiveShadows = true,
                };
                if (instances == 1) Graphics.RenderMesh(rp, mesh, s, Matrix4x4.identity);
                else Graphics.RenderMeshPrimitives(rp, mesh, s, instances);
            }
        }

        // Bounds over the live pieces, each taken as the whole mesh's size.
        bool Bounds(Mesh mesh, int total, out Bounds bounds)
        {
            var local = mesh.bounds;
            float size = local.extents.magnitude * 2;
            float extent = local.center.magnitude;
            bounds = default;
            bool any = false;
            for (int i = 0; i < total; i++)
            {
                var t = _transforms[i];
                var sc = t.scale.ToUnity();
                float k = Mathf.Max(sc.x, Mathf.Max(sc.y, sc.z));
                if (k <= 0) continue;
                var piece = new Bounds(t.pos.ToUnity(), Vector3.one * (size + 2 * extent) * k);
                if (any) bounds.Encapsulate(piece);
                else bounds = piece;
                any = true;
            }
            return any;
        }

        /// <summary>Puts transforms in directly (edit-mode preview).</summary>
        public AgesTransform[] Reserve(int total)
        {
            if (_transforms.Length < total) _transforms = new AgesTransform[total];
            return _transforms;
        }

        public void Dispose()
        {
            _buffer?.Dispose();
            _buffer = null;
        }
    }
}
