// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Deform
{
    /// <summary>
    /// Runs a cooked deformer on this object's mesh. The renderer draws a private
    /// copy of the mesh whose vertex buffer the compute kernels write. On a
    /// SkinnedMeshRenderer the graph does the skinning itself.
    /// </summary>
    [AddComponentMenu("AGES/Deform/Mesh Deformer")]
    [DisallowMultipleComponent]
    [UnityEngine.Icon("Packages/com.twest.ages.deform/Editor/Icons/AgesDeformComponent.png")]
    public sealed unsafe class MeshDeformer : MonoBehaviour
    {
        [Tooltip("Cooked deformer program to run on this object's mesh.")]
        [SerializeField] DeformerProgramAsset deformer;
        [Tooltip("Added to every side of the mesh bounds, for deformation outside them.")]
        [SerializeField, Min(0)] float boundsPadding = 0.5f;

        const int Stride = 48; // float3 position, float3 normal, float4 tangent, float2 uv

        internal DeformerSystem.ProgramRecord Program { get; private set; }
        internal DeformerSystem.MeshRecord MeshData { get; private set; }
        internal AgesDeformInstance Instance { get; private set; }
        internal GraphicsBuffer OutputVertices { get; private set; }
        internal GraphicsBuffer Bones { get; private set; }

        sealed class InstanceBuffer
        {
            public GraphicsBuffer gpu;
            public uint version;
            public bool hostData;
        }

        readonly List<InstanceBuffer> _buffers = new List<InstanceBuffer>();
        SkinnedMeshRenderer _skin;
        MeshFilter _filter;
        MeshRenderer _drawn;
        Mesh _source, _copy;
        Transform[] _bones;
        Matrix4x4[] _bindposes;

        void OnEnable()
        {
            _skin = GetComponent<SkinnedMeshRenderer>();
            _filter = GetComponent<MeshFilter>();
            _source = _skin != null ? _skin.sharedMesh : _filter != null ? _filter.sharedMesh : null;
            if (deformer == null || _source == null)
            {
                Debug.LogWarning("[ages] Mesh Deformer needs a deformer asset and a mesh.", this);
                enabled = false;
                return;
            }
            Deform.Open();
            Program = DeformerSystem.Acquire(deformer);
            MeshData = DeformerSystem.Acquire(_source);
            AgesDeformInstance instance;
            AgesCore.Check(DeformerSystem.Api.instance_create(DeformerSystem.Context, deformer.programId, MeshData.id,
                &instance), $"instance_create({name})");
            Instance = instance;
            var layout = new AgesDeformVertexLayout
            {
                stride = Stride,
                position_offset = 0,
                normal_offset = 12,
                tangent_offset = 24,
                color_offset = AgesDeformH.AGES_DEFORM_NO_ATTRIBUTE,
            };
            AgesCore.Check(DeformerSystem.Api.instance_set_output_layout(DeformerSystem.Context, Instance, &layout),
                "instance_set_output_layout");
            CreateOutputMesh();
            if (_skin != null)
            {
                _bones = _skin.bones;
                _bindposes = _source.bindposes;
                if (_bones.Length > 0) // three float4 rows per bone, as the shader declares it
                    Bones = new GraphicsBuffer(GraphicsBuffer.Target.Structured, _bones.Length * 3, 16);
            }
            DeformerSystem.Add(this);
        }

        void OnDisable()
        {
            DeformerSystem.Remove(this);
            if (Instance.id != 0 && Deform.Handle.IsAttached)
                DeformerSystem.Api.instance_destroy(DeformerSystem.Context, Instance);
            Instance = default;
            DeformerSystem.Release(MeshData);
            DeformerSystem.Release(Program);
            MeshData = null;
            Program = null;
            foreach (var buffer in _buffers) buffer?.gpu?.Dispose();
            _buffers.Clear();
            OutputVertices?.Dispose();
            Bones?.Dispose();
            OutputVertices = Bones = null;
            if (_copy == null) return;
            if (_drawn != null)
            {
                // Give the object back its own renderer.
                Discard(_drawn.gameObject);
                if (_skin != null) _skin.enabled = true;
            }
            else if (_filter != null) _filter.sharedMesh = _source;
            Discard(_copy);
            _drawn = null;
            _copy = null;
        }

        // Immediate destruction is not allowed while the parent is being deactivated.
        static void Discard(Object o)
        {
            if (Application.isPlaying) Destroy(o);
            else DestroyImmediate(o);
        }

        // One interleaved float stream the kernels can write by byte address.
        void CreateOutputMesh()
        {
            int count = _source.vertexCount;
            var positions = _source.vertices;
            var normals = _source.normals;
            var tangents = _source.tangents;
            var uvs = _source.uv;
            var data = new NativeArray<float>(count * Stride / 4, Allocator.Temp);
            for (int v = 0; v < count; v++)
            {
                int at = v * Stride / 4;
                for (int c = 0; c < 3; c++) data[at + c] = positions[v][c];
                if (normals.Length == count)
                    for (int c = 0; c < 3; c++) data[at + 3 + c] = normals[v][c];
                if (tangents.Length == count)
                    for (int c = 0; c < 4; c++) data[at + 6 + c] = tangents[v][c];
                if (uvs.Length == count)
                    for (int c = 0; c < 2; c++) data[at + 10 + c] = uvs[v][c];
            }

            _copy = new Mesh { name = _source.name + " (deformed)", hideFlags = HideFlags.HideAndDontSave };
            _copy.vertexBufferTarget |= GraphicsBuffer.Target.Raw;
            _copy.SetVertexBufferParams(count,
                new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
                new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3),
                new VertexAttributeDescriptor(VertexAttribute.Tangent, VertexAttributeFormat.Float32, 4),
                new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2));
            _copy.SetVertexBufferData(data, 0, 0, data.Length);
            data.Dispose();
            _copy.indexFormat = _source.indexFormat;
            _copy.subMeshCount = _source.subMeshCount;
            for (int s = 0; s < _source.subMeshCount; s++)
                _copy.SetIndices(_source.GetIndices(s), _source.GetTopology(s), s);
            var bounds = _source.bounds;
            bounds.Expand(boundsPadding * 2f);
            _copy.bounds = bounds;
            OutputVertices = _copy.GetVertexBuffer(0);

            if (_skin != null)
            {
                // A SkinnedMeshRenderer would skin the copy again: draw it from a child.
                var child = new GameObject("AGES Deformed") { hideFlags = HideFlags.HideAndDontSave };
                child.transform.SetParent(transform, false);
                child.AddComponent<MeshFilter>().sharedMesh = _copy;
                _drawn = child.AddComponent<MeshRenderer>();
                _drawn.sharedMaterials = _skin.sharedMaterials;
                _skin.enabled = false;
            }
            else _filter.sharedMesh = _copy;
        }

        /// <summary>Sends this frame's bones, blend shape weights and transform. False: skip.</summary>
        internal bool UpdateInputs()
        {
            if (Instance.id == 0) return false;
            if (_skin != null)
            {
                UploadBones();
                int shapes = Mathf.Min(_source.blendShapeCount, (int)AgesDeformH.AGES_DEFORM_MAX_MORPHS);
                if (shapes > 0)
                {
                    var weights = stackalloc float[shapes];
                    for (int i = 0; i < shapes; i++) weights[i] = _skin.GetBlendShapeWeight(i) * 0.01f;
                    DeformerSystem.Api.instance_set_morph_weights(DeformerSystem.Context, Instance, weights,
                        (uint)shapes);
                }
            }
            var toWorld = Affine(transform.localToWorldMatrix);
            DeformerSystem.Api.instance_set_transform(DeformerSystem.Context, Instance, &toWorld);
            return true;
        }

        void UploadBones()
        {
            if (Bones == null) return;
            int count = _bones.Length;
            var world = new NativeArray<AgesDeformAffine>(count, Allocator.Temp);
            var bind = new NativeArray<AgesDeformAffine>(count, Allocator.Temp);
            var result = new NativeArray<AgesDeformAffine>(count, Allocator.Temp);
            for (int i = 0; i < count; i++)
            {
                world[i] = Affine(_bones[i] != null ? _bones[i].localToWorldMatrix : Matrix4x4.identity);
                bind[i] = Affine(i < _bindposes.Length ? _bindposes[i] : Matrix4x4.identity);
            }
            var rootInverse = Affine(transform.worldToLocalMatrix);
            var job = new AgesDeformSkinJob
            {
                bones = (AgesDeformAffine*)world.GetUnsafePtr(),
                inverse_bind = (AgesDeformAffine*)bind.GetUnsafePtr(),
                root_inverse = &rootInverse,
                out_matrices = (AgesDeformAffine*)result.GetUnsafePtr(),
                count = (uint)count,
            };
            AgesCore.Check(DeformerSystem.Api.skin_matrices_range(DeformerSystem.Context, &job, 0, (uint)count),
                "skin_matrices_range");
            Bones.SetData(result.Reinterpret<float4>(sizeof(AgesDeformAffine)));
        }

        static AgesDeformAffine Affine(Matrix4x4 m)
        {
            AgesDeformAffine a = default;
            for (int row = 0; row < 3; row++)
                for (int column = 0; column < 4; column++)
                    a.m[row * 4 + column] = m[row, column];
            return a;
        }

        /// <summary>Creates the program's buffers and uploads the ones the host fills.</summary>
        internal void SyncBuffers()
        {
            uint count = 0;
            DeformerSystem.Api.instance_get_buffers(DeformerSystem.Context, Instance, null, 0, &count);
            if (count == 0) return;
            var descs = new NativeArray<AgesDeformBufferDesc>((int)count, Allocator.Temp);
            AgesCore.Check(DeformerSystem.Api.instance_get_buffers(DeformerSystem.Context, Instance,
                (AgesDeformBufferDesc*)descs.GetUnsafePtr(), count, &count), "instance_get_buffers");
            for (int i = 0; i < count; i++)
            {
                var desc = descs[i];
                while (_buffers.Count <= desc.index) _buffers.Add(null);
                var buffer = _buffers[(int)desc.index] ??= new InstanceBuffer();
                int elements = Mathf.Max(1, (int)desc.count);
                buffer.hostData = (desc.flags & AgesDeformH.AGES_DEFORM_BUFFER_HOST_UPLOAD) != 0;
                if (buffer.gpu == null || buffer.gpu.count != elements || buffer.gpu.stride != desc.stride)
                {
                    buffer.gpu?.Dispose();
                    buffer.gpu = new GraphicsBuffer(GraphicsBuffer.Target.Structured, elements, (int)desc.stride);
                    buffer.version = 0;
                    DeformerSystem.Upload(buffer.gpu, null, (long)elements * desc.stride); // zeroed
                    if ((desc.flags & AgesDeformH.AGES_DEFORM_BUFFER_ZERO_INIT) != 0)
                        buffer.version = desc.data_version;
                }
                if ((desc.flags & AgesDeformH.AGES_DEFORM_BUFFER_ZERO_INIT) != 0 && buffer.version != desc.data_version)
                {
                    DeformerSystem.Upload(buffer.gpu, null, (long)elements * desc.stride); // instance_reset
                    buffer.version = desc.data_version;
                }
                if ((desc.flags & AgesDeformH.AGES_DEFORM_BUFFER_HOST_UPLOAD) == 0 || desc.count == 0 ||
                    buffer.version == desc.data_version)
                    continue;
                AgesDeformStream data;
                if (DeformerSystem.Api.instance_get_buffer_data(DeformerSystem.Context, Instance, desc.index, &data) !=
                    AgesAbiH.AGES_OK)
                    continue;
                DeformerSystem.Upload(buffer.gpu, data.data, (long)data.count * data.stride);
                buffer.version = desc.data_version;
            }
            descs.Dispose();
        }

        internal GraphicsBuffer Buffer(uint index) =>
            index < _buffers.Count ? _buffers[(int)index]?.gpu : null;

        /// <summary>Runs the setup graph again and clears persistent buffers.</summary>
        public bool ResetDeformer() =>
            Instance.id != 0 && DeformerSystem.Api.instance_reset(DeformerSystem.Context, Instance) == AgesAbiH.AGES_OK;

        /// <summary>After a hot swap: upload host data again.</summary>
        internal void MarkDirty()
        {
            for (int i = 0; i < _buffers.Count; i++)
                if (_buffers[i] != null && _buffers[i].hostData) _buffers[i].version = 0;
        }

        /// <summary>Sets a graph variable (up to 16 components; int values as bit patterns).</summary>
        public bool SetVariable(string variable, params float[] value)
        {
            if (Instance.id == 0) return false;
            uint id = AgesCore.NameId(variable);
            var data = stackalloc float[16];
            for (int i = 0; i < 16; i++) data[i] = i < value.Length ? value[i] : 0f;
            return DeformerSystem.Api.instance_set_variables(DeformerSystem.Context, Instance, &id, data, 1) ==
                   AgesAbiH.AGES_OK;
        }

        /// <summary>The bones of a Mask interface; their summed weight becomes the mask.</summary>
        public bool SetMask(string mask, params ushort[] boneIndices)
        {
            if (Instance.id == 0) return false;
            fixed (ushort* bones = boneIndices)
                return DeformerSystem.Api.instance_set_mask(DeformerSystem.Context, Instance, AgesCore.NameId(mask),
                    bones, (uint)boneIndices.Length) == AgesAbiH.AGES_OK;
        }

        /// <summary>
        /// The same by bone name, taking <paramref name="towardsRoot"/> levels of parents and
        /// <paramref name="towardsLeaf"/> levels of children with each. Skinned meshes only.
        /// </summary>
        public bool SetMaskByName(string mask, int towardsRoot, int towardsLeaf, params string[] boneNames) =>
            _bones != null && SetMask(mask, DeformBoneSelection.Select(_bones, boneNames, towardsRoot, towardsLeaf));

        /// <summary>Runs a triggered graph in the next frame.</summary>
        public bool Trigger(string graph) =>
            Instance.id != 0 && DeformerSystem.Api.instance_trigger(DeformerSystem.Context, Instance,
                AgesCore.NameId(graph)) == AgesAbiH.AGES_OK;
    }
}
