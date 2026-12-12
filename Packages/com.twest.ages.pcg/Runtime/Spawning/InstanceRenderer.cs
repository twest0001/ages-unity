// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Pcg
{
    /// <summary>
    /// Draws instance batches with one BatchRendererGroup: one BRG batch per spawn
    /// batch, one draw per submesh. Where BRG cannot be used it falls back to
    /// Graphics.RenderMeshInstanced (no custom floats), driven by <see cref="DrawFallback"/>.
    /// </summary>
    public sealed unsafe class InstanceRenderer : IDisposable
    {
        const int Header = 64;       // zeros: the default value of unset properties
        const int MatrixBytes = 48;  // float3x4

        sealed class Batch
        {
            public ProceduralGraphAsset.MeshEntry entry;
            public int count;
            public int layer;
            public bool flip;
            public Bounds bounds;
            public BatchID id;
            public GraphicsBuffer buffer;
            public BatchMeshID mesh;
            public BatchMaterialID[] materials;
            public Matrix4x4[] matrices; // fallback only
        }

        readonly Dictionary<ulong, Batch> _batches = new Dictionary<ulong, Batch>();
        readonly Dictionary<Mesh, BatchMeshID> _meshes = new Dictionary<Mesh, BatchMeshID>();
        readonly Dictionary<Material, BatchMaterialID> _materials = new Dictionary<Material, BatchMaterialID>();
        readonly bool _forceFallback;
        BatchRendererGroup _group;
        int _instances;

        public int BatchCount => _batches.Count;
        public int InstanceCount => _instances;
        public bool UsesBatchRendererGroup => _group != null;

        public InstanceRenderer(bool forceFallback = false)
        {
            _forceFallback = forceFallback;
            if (!forceFallback && SystemInfo.supportsInstancing && BatchRendererGroup.BufferTarget == BatchBufferTarget.RawBuffer)
            {
                _group = new BatchRendererGroup(OnPerformCulling, IntPtr.Zero);
                _group.SetGlobalBounds(new Bounds(Vector3.zero, Vector3.one * 1e6f));
                _group.SetEnabledViewTypes(new[] { BatchCullingViewType.Camera, BatchCullingViewType.Light });
            }
        }

        public bool Contains(ulong batchId) => _batches.ContainsKey(batchId);

        /// <summary>World bounds and instance count of a batch.</summary>
        public bool TryGet(ulong batchId, out Bounds bounds, out int count)
        {
            bool found = _batches.TryGetValue(batchId, out var b);
            bounds = found ? b.bounds : default;
            count = found ? b.count : 0;
            return found;
        }

        /// <summary>Adds or replaces a batch. `custom` holds `customCount` floats per instance.</summary>
        public void Set(ulong batchId, ProceduralGraphAsset.MeshEntry entry, NativeArray<AgesTransform> transforms,
                        NativeArray<float> custom, int customCount, int layer, bool reverseCulling)
        {
            Remove(batchId);
            int n = transforms.Length;
            if (n == 0 || entry == null || entry.mesh == null || entry.materials == null || entry.materials.Length == 0) return;

            var matrices = new NativeArray<float3x4>(n * 2, Allocator.TempJob, NativeArrayOptions.UninitializedMemory);
            var bounds = new NativeArray<float3>(2, Allocator.TempJob);
            new PackJob
            {
                transforms = transforms,
                matrices = matrices,
                bounds = bounds,
                boundsMin = entry.mesh.bounds.min,
                boundsMax = entry.mesh.bounds.max,
            }.Run();

            var batch = new Batch { entry = entry, count = n, layer = layer, flip = reverseCulling };
            batch.bounds.SetMinMax(bounds[0], bounds[1]);

            if (_group != null) Upload(batch, matrices, custom, customCount);
            else
            {
                batch.matrices = new Matrix4x4[n];
                for (int i = 0; i < n; i++)
                {
                    float3x4 m = matrices[i];
                    var r = Matrix4x4.identity;
                    r.SetColumn(0, new Vector4(m.c0.x, m.c0.y, m.c0.z, 0));
                    r.SetColumn(1, new Vector4(m.c1.x, m.c1.y, m.c1.z, 0));
                    r.SetColumn(2, new Vector4(m.c2.x, m.c2.y, m.c2.z, 0));
                    r.SetColumn(3, new Vector4(m.c3.x, m.c3.y, m.c3.z, 1));
                    batch.matrices[i] = r;
                }
            }
            matrices.Dispose();
            bounds.Dispose();
            _batches.Add(batchId, batch);
            _instances += n;
        }

        void Upload(Batch batch, NativeArray<float3x4> matrices, NativeArray<float> custom, int customCount)
        {
            int n = batch.count;
            if (!custom.IsCreated || custom.Length < n * customCount) customCount = 0;
            int bytes = Header + n * (MatrixBytes * 2 + 4 * customCount);
            batch.buffer = new GraphicsBuffer(GraphicsBuffer.Target.Raw, bytes / 4, 4);

            var data = new NativeArray<byte>(bytes, Allocator.Temp);
            var p = (byte*)data.GetUnsafePtr();
            UnsafeUtility.MemCpy(p + Header, matrices.GetUnsafeReadOnlyPtr(), (long)n * MatrixBytes * 2);
            // Custom floats arrive interleaved per instance; each property is its own array.
            var floats = (float*)(p + Header + n * MatrixBytes * 2);
            for (int c = 0; c < customCount; c++)
                for (int i = 0; i < n; i++) floats[c * n + i] = custom[i * customCount + c];
            var ints = data.Reinterpret<int>(1);
            batch.buffer.SetData(ints);
            data.Dispose();

            var metadata = new NativeArray<MetadataValue>(2 + customCount, Allocator.Temp);
            metadata[0] = Metadata("unity_ObjectToWorld", Header);
            metadata[1] = Metadata("unity_WorldToObject", Header + n * MatrixBytes);
            var names = batch.entry.customProperties;
            for (int c = 0; c < customCount; c++)
                metadata[2 + c] = Metadata(names != null && c < names.Length && !string.IsNullOrEmpty(names[c]) ? names[c] : "_AgesCustom" + c,
                                           Header + n * MatrixBytes * 2 + c * n * 4);
            batch.id = _group.AddBatch(metadata, batch.buffer.bufferHandle);
            metadata.Dispose();

            batch.mesh = Register(batch.entry.mesh);
            batch.materials = new BatchMaterialID[batch.entry.mesh.subMeshCount];
            for (int s = 0; s < batch.materials.Length; s++)
            {
                var material = batch.entry.materials[Mathf.Min(s, batch.entry.materials.Length - 1)];
                batch.materials[s] = material != null ? Register(material) : BatchMaterialID.Null;
            }
        }

        static MetadataValue Metadata(string property, int offset) =>
            new MetadataValue { NameID = Shader.PropertyToID(property), Value = 0x80000000u | (uint)offset };

        BatchMeshID Register(Mesh mesh)
        {
            if (!_meshes.TryGetValue(mesh, out var id)) _meshes.Add(mesh, id = _group.RegisterMesh(mesh));
            return id;
        }

        BatchMaterialID Register(Material material)
        {
            if (!_materials.TryGetValue(material, out var id)) _materials.Add(material, id = _group.RegisterMaterial(material));
            return id;
        }

        public void Remove(ulong batchId)
        {
            if (!_batches.TryGetValue(batchId, out var batch)) return;
            Release(batch);
            _batches.Remove(batchId);
        }

        void Release(Batch batch)
        {
            _instances -= batch.count;
            if (_group != null) _group.RemoveBatch(batch.id);
            batch.buffer?.Dispose();
        }

        public void Clear()
        {
            foreach (var b in _batches.Values) Release(b);
            _batches.Clear();
        }

        public void Dispose()
        {
            Clear();
            _group?.Dispose();
            _group = null;
        }

        /// <summary>Call once per frame; does nothing while BRG is in use.</summary>
        public void DrawFallback()
        {
            if (_group != null) return;
            foreach (var b in _batches.Values)
            {
                var entry = b.entry;
                if (entry.mesh == null) continue;
                for (int s = 0; s < entry.mesh.subMeshCount; s++)
                {
                    var material = entry.materials[Mathf.Min(s, entry.materials.Length - 1)];
                    if (material == null || !material.enableInstancing) continue;
                    var p = new RenderParams(material)
                    {
                        layer = b.layer,
                        shadowCastingMode = entry.shadows,
                        receiveShadows = entry.receiveShadows,
                        worldBounds = b.bounds,
                    };
                    for (int start = 0; start < b.count; start += 1023)
                        Graphics.RenderMeshInstanced(p, entry.mesh, s, b.matrices, Mathf.Min(1023, b.count - start), start);
                }
            }
        }

        // ---- culling --------------------------------------------------------------

        static T* Alloc<T>(int count) where T : unmanaged =>
            (T*)UnsafeUtility.Malloc(sizeof(T) * (long)Mathf.Max(1, count), UnsafeUtility.AlignOf<T>(), Allocator.TempJob);

        readonly List<Batch> _visible = new List<Batch>();

        JobHandle OnPerformCulling(BatchRendererGroup group, BatchCullingContext context, BatchCullingOutput output, IntPtr user)
        {
            _visible.Clear();
            int draws = 0, instances = 0;
            var planes = context.cullingPlanes;
            bool shadows = context.viewType == BatchCullingViewType.Light;
            foreach (var b in _batches.Values)
            {
                if (shadows && b.entry.shadows == ShadowCastingMode.Off) continue;
                if (Outside(planes, b.bounds)) continue;
                _visible.Add(b);
                draws += b.materials.Length;
                instances += b.count;
            }

            var commands = (BatchCullingOutputDrawCommands*)output.drawCommands.GetUnsafePtr();
            commands->drawCommands = Alloc<BatchDrawCommand>(draws);
            commands->drawRanges = Alloc<BatchDrawRange>(draws);
            commands->visibleInstances = Alloc<int>(instances);
            commands->drawCommandPickingEntityIds = null;
            commands->instanceSortingPositions = null;
            commands->instanceSortingPositionFloatCount = 0;

            int command = 0, visible = 0;
            foreach (var b in _visible)
            {
                for (int i = 0; i < b.count; i++) commands->visibleInstances[visible + i] = i;
                for (int s = 0; s < b.materials.Length; s++)
                {
                    if (b.materials[s] == BatchMaterialID.Null) continue;
                    commands->drawCommands[command] = new BatchDrawCommand
                    {
                        flags = b.flip ? BatchDrawCommandFlags.FlipWinding : BatchDrawCommandFlags.None,
                        batchID = b.id,
                        materialID = b.materials[s],
                        meshID = b.mesh,
                        submeshIndex = (ushort)s,
                        splitVisibilityMask = 0xff,
                        visibleOffset = (uint)visible,
                        visibleCount = (uint)b.count,
                        sortingPosition = 0,
                    };
                    commands->drawRanges[command] = new BatchDrawRange
                    {
                        drawCommandsType = BatchDrawCommandType.Direct,
                        drawCommandsBegin = (uint)command,
                        drawCommandsCount = 1,
                        filterSettings = new BatchFilterSettings
                        {
                            renderingLayerMask = 0xffffffffu,
                            sceneCullingMask = ulong.MaxValue,
                            layer = (byte)b.layer,
                            shadowCastingMode = b.entry.shadows,
                            receiveShadows = b.entry.receiveShadows,
                            motionMode = MotionVectorGenerationMode.Camera,
                        },
                    };
                    command++;
                }
                visible += b.count;
            }
            commands->drawCommandCount = command;
            commands->drawRangeCount = command;
            commands->visibleInstanceCount = visible;
            return default;
        }

        static bool Outside(NativeArray<Plane> planes, Bounds b)
        {
            Vector3 c = b.center, e = b.extents;
            for (int i = 0; i < planes.Length; i++)
            {
                var n = planes[i].normal;
                float reach = e.x * Mathf.Abs(n.x) + e.y * Mathf.Abs(n.y) + e.z * Mathf.Abs(n.z);
                if (Vector3.Dot(n, c) + planes[i].distance < -reach) return true;
            }
            return false;
        }

        /// <summary>Object-to-world then world-to-object matrices, and the batch's world bounds.</summary>
        [BurstCompile(CompileSynchronously = true)]
        struct PackJob : IJob
        {
            [ReadOnly] public NativeArray<AgesTransform> transforms;
            public NativeArray<float3x4> matrices;
            public NativeArray<float3> bounds;
            public float3 boundsMin, boundsMax;

            public void Execute()
            {
                int n = transforms.Length;
                float3 min = float.MaxValue, max = float.MinValue;
                float3 center = (boundsMin + boundsMax) * 0.5f, extents = (boundsMax - boundsMin) * 0.5f;
                for (int i = 0; i < n; i++)
                {
                    AgesTransform t = transforms[i];
                    var q = new quaternion(t.rot.x, t.rot.y, t.rot.z, t.rot.w);
                    var pos = new float3(t.pos.x, t.pos.y, t.pos.z);
                    var scale = new float3(t.scale.x, t.scale.y, t.scale.z);
                    var r = new float3x3(q);
                    var m = new float3x3(r.c0 * scale.x, r.c1 * scale.y, r.c2 * scale.z);
                    matrices[i] = new float3x4(m.c0, m.c1, m.c2, pos);
                    // inverse of (R S): S^-1 R^T
                    float3 inv = math.select(1f / scale, 0f, math.abs(scale) < 1e-12f);
                    var rt = math.transpose(r);
                    var w = new float3x3(rt.c0 * inv, rt.c1 * inv, rt.c2 * inv);
                    matrices[n + i] = new float3x4(w.c0, w.c1, w.c2, -math.mul(w, pos));

                    float3 c = pos + math.mul(m, center);
                    float3 e = math.abs(m.c0) * extents.x + math.abs(m.c1) * extents.y + math.abs(m.c2) * extents.z;
                    min = math.min(min, c - e);
                    max = math.max(max, c + e);
                }
                bounds[0] = min;
                bounds[1] = max;
            }
        }
    }
}
