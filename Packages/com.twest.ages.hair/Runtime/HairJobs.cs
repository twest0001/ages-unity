// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Burst;
using Unity.Collections;
using Unity.Jobs;
using Unity.Mathematics;
using UnityEngine;

namespace Ages.Hair
{
    [BurstCompile]
    unsafe struct HairSimulateJob : IJobParallelFor
    {
        public void Execute(int index)
        {
            ref var slot = ref HairShared.Slot.Data;
            slot.api.simulate_range(slot.ctx, (uint)index, (uint)index + 1u);
        }
    }

    /// <summary>Skins the root vertices of a binding into the hair object's space.</summary>
    [BurstCompile]
    struct HairSkinJob : IJobParallelFor
    {
        [ReadOnly] public NativeArray<float3> rest;
        [ReadOnly] public NativeArray<int2> ranges;       // first weight and weight count per vertex
        [ReadOnly] public NativeArray<int> boneIndices;
        [ReadOnly] public NativeArray<float> boneWeights;
        [ReadOnly] public NativeArray<float4x4> matrices; // hair space <- mesh space, per bone
        [WriteOnly] public NativeArray<Vector3> positions;

        public void Execute(int v)
        {
            int2 range = ranges[v];
            float3 p = rest[v];
            if (range.y > 0)
            {
                float3 sum = 0f;
                for (int i = range.x; i < range.x + range.y; i++)
                    sum += boneWeights[i] * math.transform(matrices[boneIndices[i]], p);
                p = sum;
            }
            positions[v] = p;
        }
    }

    /// <summary>The skinning inputs of one binding: only the vertices that hold roots.</summary>
    sealed class HairSkin : IDisposable
    {
        NativeArray<float3> _rest;
        NativeArray<int2> _ranges;
        NativeArray<int> _bones;
        NativeArray<float> _weights;
        NativeArray<float4x4> _matrices;
        readonly Matrix4x4[] _bindposes;

        public int Count => _rest.Length;

        public HairSkin(Mesh mesh, int[] uniqueVertices)
        {
            var vertices = mesh.vertices;
            var perVertex = mesh.GetBonesPerVertex();
            var all = mesh.GetAllBoneWeights();
            var starts = new int[perVertex.Length];
            for (int i = 0, at = 0; i < perVertex.Length; at += perVertex[i], i++) starts[i] = at;

            var bones = new List<int>();
            var weights = new List<float>();
            _rest = new NativeArray<float3>(uniqueVertices.Length, Allocator.Persistent);
            _ranges = new NativeArray<int2>(uniqueVertices.Length, Allocator.Persistent);
            for (int i = 0; i < uniqueVertices.Length; i++)
            {
                int v = uniqueVertices[i];
                _rest[i] = vertices[v];
                int first = bones.Count;
                if (v < perVertex.Length)
                    for (int w = 0; w < perVertex[v]; w++)
                    {
                        var bw = all[starts[v] + w];
                        bones.Add(bw.boneIndex);
                        weights.Add(bw.weight);
                    }
                _ranges[i] = new int2(first, bones.Count - first);
            }
            _bones = new NativeArray<int>(bones.ToArray(), Allocator.Persistent);
            _weights = new NativeArray<float>(weights.ToArray(), Allocator.Persistent);
            _bindposes = mesh.bindposes;
            _matrices = new NativeArray<float4x4>(Mathf.Max(1, _bindposes.Length), Allocator.Persistent);
        }

        public JobHandle Schedule(Renderer renderer, Transform hair, NativeArray<Vector3> output)
        {
            Matrix4x4 toHair = hair.worldToLocalMatrix;
            if (renderer is SkinnedMeshRenderer skinned && skinned.bones.Length > 0)
            {
                var transforms = skinned.bones;
                for (int i = 0; i < _bindposes.Length && i < transforms.Length; i++)
                    _matrices[i] = toHair * (transforms[i] != null ? transforms[i].localToWorldMatrix : Matrix4x4.identity) * _bindposes[i];
            }
            else
                for (int i = 0; i < _matrices.Length; i++) _matrices[i] = float4x4.identity;
            return new HairSkinJob
            {
                rest = _rest, ranges = _ranges, boneIndices = _bones, boneWeights = _weights,
                matrices = _matrices, positions = output,
            }.Schedule(Count, 64);
        }

        public void Dispose()
        {
            if (_rest.IsCreated) _rest.Dispose();
            if (_ranges.IsCreated) _ranges.Dispose();
            if (_bones.IsCreated) _bones.Dispose();
            if (_weights.IsCreated) _weights.Dispose();
            if (_matrices.IsCreated) _matrices.Dispose();
        }
    }
}
