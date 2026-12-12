// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Registers programs and meshes with the library, owns every GPU buffer and,
// once per rendered frame, plans and submits the dispatches of all enabled
// MeshDeformers in one command buffer.
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Deform
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class DeformerSystem
    {
        internal sealed class ProgramRecord
        {
            public DeformerProgramAsset asset;
            public int users;
            public int[][] slotNames; // per kernel: shader property id of each binding
            public int[][] slotStrides;
        }

        internal sealed class MeshRecord
        {
            public ulong id;
            public Mesh mesh;
            public int users;
            public readonly Dictionary<uint, GraphicsBuffer> streams = new Dictionary<uint, GraphicsBuffer>();
        }

        static readonly Dictionary<ulong, ProgramRecord> s_Programs = new Dictionary<ulong, ProgramRecord>();
        static readonly Dictionary<Mesh, MeshRecord> s_Meshes = new Dictionary<Mesh, MeshRecord>();
        static readonly List<MeshDeformer> s_Deformers = new List<MeshDeformer>();
        static readonly int s_Constants = Shader.PropertyToID("AgesDeformConstants");
        static ulong s_NextMeshId = 1;

        static CommandBuffer s_Commands;
        static GraphicsBuffer s_ConstantBuffer;
        static readonly Dictionary<int, GraphicsBuffer> s_Dummies = new Dictionary<int, GraphicsBuffer>();
        static int s_Frame = -1;
        static int s_DispatchCapacity = 64, s_BindingCapacity = 512, s_ConstantCapacity = 64 * 1024;

        internal static ref AgesDeformApi Api => ref Deform.Handle.Api;
        internal static void* Context => Deform.Handle.Context;

        // ---- programs -------------------------------------------------------
        internal static ProgramRecord Acquire(DeformerProgramAsset asset)
        {
            if (!s_Programs.TryGetValue(asset.programId, out var record))
            {
                record = new ProgramRecord { asset = asset };
                AgesCore.Check(Register(Context, ref Api, asset), $"program_register({asset.name})");
                ReadSlots(record);
                s_Programs.Add(asset.programId, record);
            }
            record.users++;
            return record;
        }

        internal static void Release(ProgramRecord record)
        {
            if (record == null || --record.users > 0) return;
            if (s_Programs.Remove(record.asset.programId) && Deform.Handle.IsAttached)
                Api.program_unregister(Context, record.asset.programId);
        }

        static int Register(void* ctx, ref AgesDeformApi api, DeformerProgramAsset asset)
        {
            fixed (byte* blob = asset.blob)
                return api.program_register(ctx, asset.programId, blob, (ulong)asset.blob.Length);
        }

        static void ReadSlots(ProgramRecord record)
        {
            DeformerProgramAsset asset = record.asset;
            var names = record.slotNames = new int[asset.kernels.Length][];
            var strides = record.slotStrides = new int[asset.kernels.Length][];
            var infos = stackalloc AgesDeformBindingInfo[(int)AgesDeformH.AGES_DEFORM_MAX_BINDINGS];
            for (uint k = 0; k < names.Length; k++)
            {
                uint count = 0;
                AgesCore.Check(Api.program_get_bindings(Context, asset.programId, k, infos,
                    AgesDeformH.AGES_DEFORM_MAX_BINDINGS, &count), "program_get_bindings");
                names[k] = new int[count];
                strides[k] = new int[count];
                for (int i = 0; i < count; i++)
                {
                    names[k][i] = Shader.PropertyToID(Marshal(infos[i].name, 64));
                    strides[k][i] = (int)infos[i].stride;
                }
            }
        }

        static string Marshal(byte* text, int max)
        {
            int n = 0;
            while (n < max && text[n] != 0) n++;
            return System.Text.Encoding.UTF8.GetString(text, n);
        }

        // ---- meshes ---------------------------------------------------------
        internal static MeshRecord Acquire(Mesh mesh)
        {
            if (!s_Meshes.TryGetValue(mesh, out var record))
            {
                record = new MeshRecord { id = s_NextMeshId++, mesh = mesh };
                AgesCore.Check(RegisterMesh(Context, ref Api, record), $"mesh_register({mesh.name})");
                s_Meshes.Add(mesh, record);
            }
            record.users++;
            return record;
        }

        internal static void Release(MeshRecord record)
        {
            if (record == null || --record.users > 0) return;
            if (s_Meshes.Remove(record.mesh) && Deform.Handle.IsAttached) Api.mesh_unregister(Context, record.id);
            foreach (var buffer in record.streams.Values) buffer.Dispose();
            record.streams.Clear();
        }

        // Copies a Unity mesh into the library: all submeshes as one index list,
        // the last frame of each blend shape as a sparse morph target.
        static int RegisterMesh(void* ctx, ref AgesDeformApi api, MeshRecord record)
        {
            Mesh mesh = record.mesh;
            int vertexCount = mesh.vertexCount;
            var positions = mesh.vertices;
            var normals = mesh.normals;
            var tangents = mesh.tangents;
            var uvs = mesh.uv;
            var colors = mesh.colors32;
            var indices = new List<int>();
            for (int s = 0; s < mesh.subMeshCount; s++)
                if (mesh.GetTopology(s) == MeshTopology.Triangles) indices.AddRange(mesh.GetTriangles(s));
            var indexArray = indices.ToArray();

            var perVertex = mesh.GetBonesPerVertex();
            int influences = 0;
            for (int v = 0; v < perVertex.Length; v++) influences = Mathf.Max(influences, perVertex[v]);
            influences = Mathf.Min(influences, (int)AgesDeformH.AGES_DEFORM_MAX_INFLUENCES);
            var boneIndices = new ushort[vertexCount * influences];
            var boneWeights = new float[vertexCount * influences];
            if (influences > 0)
            {
                var all = mesh.GetAllBoneWeights();
                int at = 0;
                for (int v = 0; v < vertexCount; v++)
                {
                    float sum = 0f;
                    int kept = Mathf.Min(perVertex[v], influences);
                    for (int i = 0; i < kept; i++) sum += all[at + i].weight; // sorted, largest first
                    for (int i = 0; i < kept; i++)
                    {
                        boneIndices[v * influences + i] = (ushort)all[at + i].boneIndex;
                        boneWeights[v * influences + i] = sum > 0f ? all[at + i].weight / sum : 0f;
                    }
                    at += perVertex[v];
                }
            }

            int morphCount = Mathf.Min(mesh.blendShapeCount, (int)AgesDeformH.AGES_DEFORM_MAX_MORPHS);
            var morphs = new NativeArray<AgesDeformMorph>(morphCount, Allocator.Temp);
            var kept2 = new List<NativeArray<byte>>();
            void* Keep<T>(T[] data) where T : unmanaged
            {
                var copy = new NativeArray<byte>(Math.Max(1, data.Length * sizeof(T)), Allocator.Temp);
                fixed (T* source = data)
                    UnsafeUtility.MemCpy(copy.GetUnsafePtr(), source, data.Length * (long)sizeof(T));
                kept2.Add(copy);
                return data.Length == 0 ? null : copy.GetUnsafePtr();
            }
            var deltaP = new Vector3[vertexCount];
            var deltaN = new Vector3[vertexCount];
            for (int m = 0; m < morphCount; m++)
            {
                mesh.GetBlendShapeFrameVertices(m, mesh.GetBlendShapeFrameCount(m) - 1, deltaP, deltaN, null);
                var at = new List<uint>();
                var dp = new List<Vector3>();
                var dn = new List<Vector3>();
                for (int v = 0; v < vertexCount; v++)
                {
                    if (deltaP[v].sqrMagnitude < 1e-12f && deltaN[v].sqrMagnitude < 1e-8f) continue;
                    at.Add((uint)v);
                    dp.Add(deltaP[v]);
                    dn.Add(deltaN[v]);
                }
                morphs[m] = new AgesDeformMorph
                {
                    name_id = AgesCore.NameId(mesh.GetBlendShapeName(m)),
                    delta_count = (uint)at.Count,
                    vertex_indices = (uint*)Keep(at.ToArray()),
                    position_deltas = (AgesVec3*)Keep(dp.ToArray()),
                    normal_deltas = (AgesVec3*)Keep(dn.ToArray()),
                };
            }

            var desc = new AgesDeformMeshDesc
            {
                size = (uint)sizeof(AgesDeformMeshDesc),
                version = AgesDeformH.AGES_DEFORM_MESH_DESC_VERSION,
                vertex_count = (uint)vertexCount,
                index_count = (uint)indexArray.Length,
                uv_channel_count = uvs.Length == vertexCount ? 1u : 0u,
                bone_count = (uint)mesh.bindposes.Length,
                influences_per_vertex = (uint)influences,
                morph_count = (uint)morphCount,
                positions = (AgesVec3*)Keep(positions),
                normals = (AgesVec3*)Keep(normals),
                tangents = tangents.Length == vertexCount ? (float*)Keep(tangents) : null,
                uvs = uvs.Length == vertexCount ? (float*)Keep(uvs) : null,
                colors = colors.Length == vertexCount ? (uint*)Keep(colors) : null,
                indices = (uint*)Keep(indexArray),
                bone_indices = (ushort*)Keep(boneIndices),
                bone_weights = (float*)Keep(boneWeights),
                morphs = (AgesDeformMorph*)morphs.GetUnsafePtr(),
            };
            int result = api.mesh_register(ctx, record.id, &desc);
            foreach (var copy in kept2) copy.Dispose();
            morphs.Dispose();
            return result;
        }

        static GraphicsBuffer StreamBuffer(MeshRecord mesh, uint stream)
        {
            if (mesh.streams.TryGetValue(stream, out var buffer)) return buffer;
            AgesDeformStream data;
            if (Api.mesh_get_stream(Context, mesh.id, (int)stream, &data) != AgesAbiH.AGES_OK || data.count == 0)
                return null;
            buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)data.count, (int)data.stride);
            Upload(buffer, data.data, (long)data.count * data.stride);
            mesh.streams.Add(stream, buffer);
            return buffer;
        }

        // Every stream and buffer stride is a multiple of 4.
        internal static void Upload(GraphicsBuffer buffer, void* data, long bytes)
        {
            var words = new NativeArray<uint>((int)(bytes / 4), Allocator.Temp);
            if (data != null) UnsafeUtility.MemCpy(words.GetUnsafePtr(), data, bytes);
            buffer.SetData(words);
            words.Dispose();
        }

        // Stands in for data a mesh lacks; its stride must be the shader's.
        static GraphicsBuffer Dummy(int stride)
        {
            if (!s_Dummies.TryGetValue(stride, out var buffer))
                s_Dummies.Add(stride,
                    buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, Mathf.Max(4, stride)));
            return buffer;
        }

        // ---- frame ----------------------------------------------------------
        internal static void Add(MeshDeformer deformer)
        {
            if (s_Deformers.Count == 0) RenderPipelineManager.beginContextRendering += OnRender;
            s_Deformers.Add(deformer);
        }

        internal static void Remove(MeshDeformer deformer)
        {
            if (!s_Deformers.Remove(deformer) || s_Deformers.Count > 0) return;
            RenderPipelineManager.beginContextRendering -= OnRender;
            s_Commands?.Release();
            s_ConstantBuffer?.Dispose();
            foreach (var dummy in s_Dummies.Values) dummy.Dispose();
            s_Dummies.Clear();
            s_Commands = null;
            s_ConstantBuffer = null;
        }

        static void OnRender(ScriptableRenderContext context, List<Camera> cameras) => Flush();

        /// <summary>
        /// Runs this frame's deformation now, if it has not run yet. Rendering does this by
        /// itself; call it before RenderPipeline.SubmitRenderRequest, which raises no
        /// context event, or before reading a deformed vertex buffer back.
        /// </summary>
        public static void Flush()
        {
            if (s_Frame == Time.frameCount || !Deform.Handle.IsAttached) return;
            s_Frame = Time.frameCount;
            s_Commands ??= new CommandBuffer { name = "AGES Deform" };
            s_Commands.Clear();
            // Before any camera renders; the context itself is left to the pipeline.
            if (Plan(s_Commands)) Graphics.ExecuteCommandBuffer(s_Commands);
        }

        static bool Plan(CommandBuffer cmd)
        {
            var instances = new NativeArray<AgesDeformInstance>(s_Deformers.Count, Allocator.Temp);
            var byId = new Dictionary<ulong, MeshDeformer>();
            int n = 0;
            foreach (var deformer in s_Deformers)
            {
                if (!deformer.UpdateInputs()) continue;
                instances[n++] = deformer.Instance;
                byId[deformer.Instance.id] = deformer;
            }
            if (n == 0) return false;

            var frame = new AgesDeformFrame
            {
                size = (uint)sizeof(AgesDeformFrame),
                version = AgesDeformH.AGES_DEFORM_FRAME_VERSION,
                time = Time.time,
                delta_time = Time.deltaTime,
                frame_number = (uint)Time.frameCount,
            };
            for (int attempt = 0; attempt < 2; attempt++)
            {
                var dispatches = new NativeArray<AgesDeformDispatch>(s_DispatchCapacity, Allocator.Temp);
                var bindings = new NativeArray<AgesDeformBinding>(s_BindingCapacity, Allocator.Temp);
                var constants = new NativeArray<byte>(s_ConstantCapacity, Allocator.Temp);
                AgesDeformPlanCounts counts = default;
                int result = Api.frame_plan(Context, &frame, (AgesDeformInstance*)instances.GetUnsafePtr(), (uint)n,
                    (AgesDeformDispatch*)dispatches.GetUnsafePtr(), (uint)dispatches.Length,
                    (AgesDeformBinding*)bindings.GetUnsafePtr(), (uint)bindings.Length,
                    (byte*)constants.GetUnsafePtr(), (uint)constants.Length, &counts);
                if (result == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
                {
                    s_DispatchCapacity = Mathf.NextPowerOfTwo((int)counts.dispatch_count + 1);
                    s_BindingCapacity = Mathf.NextPowerOfTwo((int)counts.binding_count + 1);
                    s_ConstantCapacity = Mathf.NextPowerOfTwo((int)counts.constant_bytes + 16);
                    continue;
                }
                AgesCore.Check(result, "frame_plan");
                if (counts.dispatch_count == 0) return false;
                UploadConstants(constants, (int)counts.constant_bytes);
                foreach (var deformer in byId.Values) deformer.SyncBuffers();
                for (int i = 0; i < counts.dispatch_count; i++)
                    Record(cmd, byId[dispatches[i].instance.id], dispatches[i], bindings);
                return true;
            }
            return false;
        }

        static void UploadConstants(NativeArray<byte> constants, int bytes)
        {
            int rows = Mathf.NextPowerOfTwo(Mathf.Max(16, bytes / 16 + 1));
            if (s_ConstantBuffer == null || s_ConstantBuffer.count < rows)
            {
                s_ConstantBuffer?.Dispose();
                s_ConstantBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Constant, rows, 16);
            }
            // Whole registers: the plan's sizes are multiples of 256.
            s_ConstantBuffer.SetData(constants.Reinterpret<float4>(1), 0, 0, bytes / 16);
        }

        static void Record(CommandBuffer cmd, MeshDeformer deformer, AgesDeformDispatch d,
            NativeArray<AgesDeformBinding> bindings)
        {
            var program = deformer.Program;
            ComputeShader shader = program.asset.kernels[d.kernel_index];
            int kernel = shader.FindKernel(DeformerProgramAsset.EntryPoint);
            for (int i = 0; i < d.binding_count; i++)
            {
                var binding = bindings[(int)d.first_binding + i];
                GraphicsBuffer buffer = binding.source == AgesDeformH.AGES_DEFORM_BIND_MESH_STREAM
                        ? StreamBuffer(deformer.MeshData, binding.id)
                    : binding.source == AgesDeformH.AGES_DEFORM_BIND_INSTANCE_BUFFER ? deformer.Buffer(binding.id)
                    : binding.source == AgesDeformH.AGES_DEFORM_BIND_BONES ? deformer.Bones
                    : deformer.OutputVertices;
                cmd.SetComputeBufferParam(shader, kernel, program.slotNames[d.kernel_index][binding.slot],
                    buffer ?? Dummy(program.slotStrides[d.kernel_index][binding.slot]));
            }
            cmd.SetComputeConstantBufferParam(shader, s_Constants, s_ConstantBuffer, (int)d.constants_offset,
                (int)d.constants_size);
            cmd.DispatchCompute(shader, kernel, (int)d.groups[0], (int)d.groups[1], (int)d.groups[2]);
        }

        // ---- hot swap -------------------------------------------------------
        internal static void ForgetNative()
        {
            foreach (var deformer in s_Deformers.ToArray()) deformer.enabled = false;
        }

        internal sealed class Assets : IHotSwapParticipant
        {
            public string SystemName => Deform.Name;

            // Programs and meshes are host assets: not in the state blob, so they
            // go into the new image under the same ids before state moves across.
            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesDeformApi table = *(AgesDeformApi*)api;
                foreach (var program in s_Programs.Values)
                    if (Register(ctx, ref table, program.asset) < 0) return false;
                foreach (var mesh in s_Meshes.Values)
                    if (RegisterMesh(ctx, ref table, mesh) < 0) return false;
                return true;
            }

            public void OnSwapped(in AgesSwapReport report)
            {
                foreach (var deformer in s_Deformers) deformer.MarkDirty();
            }
        }
    }
}
