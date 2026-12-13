// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Facerig
{
    /// <summary>Which meshes of a .dna file become renderers.</summary>
    public enum DnaMeshImport
    {
        /// <summary>No meshes: the rig only, to drive a head imported from a model file.</summary>
        None,
        /// <summary>The meshes of the first kept level of detail.</summary>
        FirstLod,
        /// <summary>Every kept level of detail, under a LOD Group.</summary>
        AllLods,
    }

    /// <summary>
    /// Builds a head from a .dna file and its cooked rig: a skeleton at the rig's neutral
    /// pose, skinned meshes whose blend shapes are named "mesh__channel" (the names
    /// exported faces use), and an <see cref="AgesFaceRig"/> bound to them.
    /// </summary>
    public static class DnaHeadBuilder
    {
        public struct Result
        {
            public GameObject root;
            public List<Mesh> meshes;
            /// <summary>Why something was left out (for example meshes without skin weights).</summary>
            public List<string> notes;
        }

        /// <summary>
        /// Builds the head. <paramref name="material"/> goes on every renderer (null leaves
        /// them without one). Meshes read the file's LODs from options.firstLod on.
        /// </summary>
        public static Result Build(string name, byte[] dna, FaceRigAsset rig, DnaCookOptions options, DnaMeshImport import,
            bool blendShapes = true, Material material = null)
        {
            var result = new Result { root = new GameObject(name), meshes = new List<Mesh>(), notes = new List<string>() };
            var root = result.root.transform;
            var bones = BuildSkeleton(rig, root);

            var renderers = new List<SkinnedMeshRenderer>();
            var lodRenderers = new SortedDictionary<int, List<Renderer>>();
            if (import != DnaMeshImport.None && FaceRigDna.HasGeometry)
            {
                int count = FaceRigDna.MeshCount(dna);
                int first = Math.Max(0, options.firstLod);
                int last = import == DnaMeshImport.FirstLod ? first
                    : options.lodLimit > 0 ? first + options.lodLimit - 1 : int.MaxValue;
                for (int m = 0; m < count; m++)
                {
                    var info = FaceRigDna.MeshInfo(dna, m);
                    if (info.lod < first || info.lod > last || info.vertex_count == 0) continue;
                    var dnaMesh = FaceRigDna.ReadMesh(dna, m, blendShapes);
                    var mesh = ToMesh(dnaMesh, rig, bones, result.notes);
                    result.meshes.Add(mesh);
                    var go = new GameObject(dnaMesh.name);
                    go.transform.SetParent(root, false);
                    var smr = go.AddComponent<SkinnedMeshRenderer>();
                    smr.sharedMesh = mesh;
                    if (material != null) smr.sharedMaterial = material;
                    if (mesh.bindposeCount > 0)
                    {
                        smr.bones = bones;
                        smr.rootBone = bones.Length > 0 ? bones[0] : root;
                    }
                    smr.updateWhenOffscreen = false;
                    smr.localBounds = mesh.bounds;
                    renderers.Add(smr);
                    int lod = (int)info.lod - first;
                    if (!lodRenderers.TryGetValue(lod, out var list)) lodRenderers.Add(lod, list = new List<Renderer>());
                    list.Add(smr);
                }
            }
            if (lodRenderers.Count > 1)
            {
                var group = result.root.AddComponent<LODGroup>();
                var lods = new List<LOD>();
                int i = 0;
                foreach (var pair in lodRenderers)
                {
                    float height = i == lodRenderers.Count - 1 ? 0.01f : 0.5f / (1 << i);
                    lods.Add(new LOD(height, pair.Value.ToArray()));
                    i++;
                }
                group.SetLODs(lods.ToArray());
                group.RecalculateBounds();
            }

            var face = result.root.AddComponent<AgesFaceRig>();
            face.rig = rig;
            face.skeletonRoot = root;
            // Only the first LOD's renderers: the rig drives one level of detail at a time.
            face.renderers = lodRenderers.Count > 0
                ? lodRenderers[First(lodRenderers.Keys)].ConvertAll(r => (SkinnedMeshRenderer)r).ToArray()
                : renderers.ToArray();
            face.AutoBind();
            return result;
        }

        static int First(IEnumerable<int> keys)
        {
            foreach (var k in keys) return k;
            return 0;
        }

        /// <summary>Joints of the rig as transforms under <paramref name="root"/>, at the neutral pose.</summary>
        public static Transform[] BuildSkeleton(FaceRigAsset rig, Transform root)
        {
            if (rig == null || !rig.IsCooked || rig.jointNames.Length == 0) return Array.Empty<Transform>();
            ulong id = rig.Register();
            uint count = (uint)rig.jointNames.Length;
            var neutral = AgesFacerigLibrary.Neutral(id, count);
            var parents = AgesFacerigLibrary.Parents(id, count);
            var bones = new Transform[count];
            for (int j = 0; j < count; j++) bones[j] = new GameObject(rig.jointNames[j]).transform;
            for (int j = 0; j < count; j++)
            {
                int p = parents[j];
                bones[j].SetParent(p >= 0 && p < count ? bones[p] : root, false);
                var n = neutral[j];
                bones[j].localPosition = new Vector3(n.pos.x, n.pos.y, n.pos.z);
                bones[j].localRotation = new Quaternion(n.rot.x, n.rot.y, n.rot.z, n.rot.w);
                bones[j].localScale = new Vector3(n.scale.x, n.scale.y, n.scale.z);
            }
            return bones;
        }

        /// <summary>A Unity mesh from a .dna mesh: skinned to <paramref name="bones"/> when they match the file's joints.</summary>
        public static Mesh ToMesh(DnaMesh source, FaceRigAsset rig, Transform[] bones, List<string> notes = null)
        {
            int v = source.positions.Length;
            var mesh = new Mesh { name = source.name };
            if (v > 65535) mesh.indexFormat = IndexFormat.UInt32;
            mesh.SetVertices(source.positions);
            mesh.SetNormals(source.normals);
            mesh.SetUVs(0, source.uvs);
            mesh.SetTriangles(source.triangles, 0, false);

            bool skin = source.skinned && bones.Length > 0;
            if (skin)
            {
                for (int i = 0; i < source.boneIndices.Length && skin; i++)
                    if (source.boneWeights[i] > 0f && source.boneIndices[i] >= bones.Length) skin = false;
                if (!skin) notes?.Add($"{source.name}: skin weights name joints the rig does not have; left unskinned");
            }
            else if (source.skinned) notes?.Add($"{source.name}: the rig has no joints (skipped?); left unskinned");
            if (skin)
            {
                var perVertex = new byte[v];
                var weights = new List<BoneWeight1>(v * 4);
                for (int k = 0; k < v; k++)
                {
                    byte n = 0;
                    for (int i = 0; i < 4; i++)
                    {
                        float w = source.boneWeights[k * 4 + i];
                        if (!(w > 0f)) continue;
                        weights.Add(new BoneWeight1 { boneIndex = source.boneIndices[k * 4 + i], weight = w });
                        n++;
                    }
                    if (n == 0) { weights.Add(new BoneWeight1 { boneIndex = 0, weight = 1f }); n = 1; }
                    perVertex[k] = n;
                }
                using var counts = new NativeArray<byte>(perVertex, Allocator.Temp);
                using var all = new NativeArray<BoneWeight1>(weights.ToArray(), Allocator.Temp);
                mesh.SetBoneWeights(counts, all);
                var poses = new Matrix4x4[bones.Length];
                var root = bones[0].root;
                for (int b = 0; b < bones.Length; b++) poses[b] = bones[b].worldToLocalMatrix * root.localToWorldMatrix;
                mesh.bindposes = poses;
            }

            if (source.targetChannels.Length > 0)
            {
                var dense = new Vector3[v];
                int offset = 0;
                var used = new HashSet<string>();
                for (int t = 0; t < source.targetChannels.Length; t++)
                {
                    int channel = source.targetChannels[t];
                    string channelName = rig != null && channel < rig.blendShapeNames.Length ? rig.blendShapeNames[channel] : $"channel{channel}";
                    string shapeName = source.name + "__" + channelName;
                    int n = source.targetDeltaCounts[t];
                    for (int i = 0; i < n; i++) dense[source.deltaVertices[offset + i]] = source.deltas[offset + i];
                    if (used.Add(shapeName)) mesh.AddBlendShapeFrame(shapeName, 100f, dense, null, null);
                    for (int i = 0; i < n; i++) dense[source.deltaVertices[offset + i]] = Vector3.zero;
                    offset += n;
                }
            }
            mesh.RecalculateBounds();
            mesh.RecalculateTangents();
            return mesh;
        }
    }
}
