// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Facerig
{
    /// <summary>
    /// Runtime face customisation: blends several heads of one family (same rig layout
    /// and mesh topology, such as faces imported from .dna files of one generation)
    /// into the face this object shows. The rig's numbers, the skeleton's neutral pose,
    /// the mesh shapes and their blend shape deltas are all weighted averages.
    /// </summary>
    [AddComponentMenu("AGES/Face Rig/Face Head Blend")]
    [HelpURL("Packages/com.twest.ages.facerig/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.facerig/Editor/Icons/AgesFaceHeadBlend.png")]
    [RequireComponent(typeof(AgesFaceRig))]
    public sealed class AgesFaceHeadBlend : MonoBehaviour
    {
        [Serializable]
        public struct Head
        {
            [Tooltip("The head's cooked rig (an imported .dna file).")]
            public FaceRigAsset rig;
            [Tooltip("The head's meshes, one per renderer of the face rig, in the same order.")]
            public Mesh[] meshes;
            [Tooltip("How much of this head is in the blend. Weights are normalized.")]
            [Min(0f)] public float weight;
        }

        [Tooltip("Heads to blend. The first one is the head this object was built from.")]
        public Head[] heads = Array.Empty<Head>();
        [Tooltip("Blend when the object starts.")]
        public bool blendOnStart = true;

        FaceRigAsset _blendedRig;
        readonly List<Mesh> _blendedMeshes = new List<Mesh>();

        public FaceRigAsset BlendedRig => _blendedRig;

        void Start()
        {
            if (blendOnStart) Blend();
        }

        void OnDestroy() => DestroyBlended();

        void DestroyBlended()
        {
            foreach (var m in _blendedMeshes) DestroyAsset(m);
            _blendedMeshes.Clear();
            DestroyAsset(_blendedRig);
            _blendedRig = null;
        }

        static void DestroyAsset(UnityEngine.Object o)
        {
            if (o == null) return;
            if (Application.isPlaying) Destroy(o);
            else DestroyImmediate(o);
        }

        /// <summary>Blends the heads at their weights and shows the result. Throws when they do not match.</summary>
        public void Blend()
        {
            var face = GetComponent<AgesFaceRig>();
            var used = new List<Head>();
            foreach (var h in heads)
                if (h.rig != null && h.weight > 0f && float.IsFinite(h.weight)) used.Add(h);
            if (used.Count == 0) throw new InvalidOperationException("no head has a rig and a weight above 0");
            float total = 0f;
            foreach (var h in used) total += h.weight;

            var rigs = new FaceRigAsset[used.Count];
            var weights = new float[used.Count];
            for (int i = 0; i < used.Count; i++) { rigs[i] = used[i].rig; weights[i] = used[i].weight / total; }
            var rig = ScriptableObject.CreateInstance<FaceRigAsset>();
            rig.name = name + " (blended rig)";
            rig.hideFlags = HideFlags.DontSave;
            rig.SetBlob(FaceRigDna.Blend(rigs, weights));

            // Meshes, by renderer index.
            var meshes = new List<Mesh>();
            var renderers = face.renderers ?? Array.Empty<SkinnedMeshRenderer>();
            for (int r = 0; r < renderers.Length; r++)
            {
                var sources = new Mesh[used.Count];
                bool all = true;
                for (int i = 0; i < used.Count; i++)
                {
                    sources[i] = used[i].meshes != null && r < used[i].meshes.Length ? used[i].meshes[r] : null;
                    all &= sources[i] != null;
                }
                meshes.Add(all ? BlendMeshes(sources, weights) : null);
            }

            // Everything built: now swap it in.
            face.RestoreBindPose();
            face.Release();
            MoveSkeletonToNeutral(face, face.rig, rig); // before the previous blend's rig is destroyed
            DestroyBlended();
            _blendedRig = rig;
            face.rig = rig;
            for (int r = 0; r < renderers.Length; r++)
            {
                if (meshes[r] == null || renderers[r] == null) continue;
                meshes[r].name = renderers[r].sharedMesh != null ? renderers[r].sharedMesh.name + " (blended)" : "blended";
                meshes[r].hideFlags = HideFlags.DontSave;
                renderers[r].sharedMesh = meshes[r];
                meshes[r].bindposes = BindPoses(renderers[r]);
                _blendedMeshes.Add(meshes[r]);
            }
            face.AutoBind();
            FaceRigSystem.Invalidate();
        }

        /// <summary>
        /// Moves the bound bones by the blended rig's neutral pose minus the neutral pose of
        /// the rig they were bound with, so the skeleton matches the blended mesh.
        /// </summary>
        static void MoveSkeletonToNeutral(AgesFaceRig face, FaceRigAsset before, FaceRigAsset after)
        {
            if (before == null || !before.IsCooked || face.joints == null) return;
            ulong beforeId = before.Register(), afterId = after.Register();
            uint count = (uint)Math.Min(before.jointNames.Length, after.jointNames.Length);
            if (count == 0) return;
            var from = AgesFacerigLibrary.Neutral(beforeId, count);
            var to = AgesFacerigLibrary.Neutral(afterId, count);
            for (int j = 0; j < count && j < face.joints.Length; j++)
            {
                var t = face.joints[j].target;
                if (t == null) continue;
                var dp = new Vector3(to[j].pos.x - from[j].pos.x, to[j].pos.y - from[j].pos.y, to[j].pos.z - from[j].pos.z);
                var qFrom = new Quaternion(from[j].rot.x, from[j].rot.y, from[j].rot.z, from[j].rot.w);
                var qTo = new Quaternion(to[j].rot.x, to[j].rot.y, to[j].rot.z, to[j].rot.w);
                t.localPosition = face.joints[j].position + dp;
                t.localRotation = (qTo * Quaternion.Inverse(qFrom)) * face.joints[j].rotation;
            }
        }

        /// <summary>Bind poses for a renderer whose mesh is in the bones' current pose.</summary>
        public static Matrix4x4[] BindPoses(SkinnedMeshRenderer renderer)
        {
            var bones = renderer.bones;
            var poses = new Matrix4x4[bones.Length];
            var meshToWorld = renderer.transform.localToWorldMatrix;
            for (int b = 0; b < bones.Length; b++)
                poses[b] = bones[b] != null ? bones[b].worldToLocalMatrix * meshToWorld : Matrix4x4.identity;
            return poses;
        }

        /// <summary>
        /// The weighted average of meshes with one topology: positions, normals, UVs of the
        /// first, its triangles and skin weights, and every blend shape's deltas. Throws
        /// when vertex or blend shape counts differ.
        /// </summary>
        public static Mesh BlendMeshes(Mesh[] sources, float[] weights)
        {
            if (sources == null || weights == null || sources.Length == 0 || sources.Length != weights.Length)
                throw new ArgumentException("one weight per mesh, at least one mesh");
            var first = sources[0];
            int v = first.vertexCount, shapes = first.blendShapeCount;
            foreach (var m in sources)
            {
                if (m.vertexCount != v) throw new ArgumentException($"{m.name} has {m.vertexCount} vertices, {first.name} has {v}");
                if (m.blendShapeCount != shapes) throw new ArgumentException($"{m.name} has {m.blendShapeCount} blend shapes, {first.name} has {shapes}");
            }
            var result = Instantiate(first);
            var pos = new Vector3[v];
            var nrm = new Vector3[v];
            for (int i = 0; i < sources.Length; i++)
            {
                var p = sources[i].vertices;
                var n = sources[i].normals;
                float w = weights[i];
                for (int k = 0; k < v; k++) pos[k] += p[k] * w;
                if (n.Length == v)
                    for (int k = 0; k < v; k++) nrm[k] += n[k] * w;
            }
            for (int k = 0; k < v; k++) nrm[k] = nrm[k].sqrMagnitude > 0f ? nrm[k].normalized : Vector3.up;
            result.vertices = pos;
            if (first.normals.Length == v) result.normals = nrm;
            if (first.tangents.Length == v) result.RecalculateTangents();

            if (shapes > 0)
            {
                result.ClearBlendShapes();
                var sum = new Vector3[v];
                var frame = new Vector3[v];
                for (int s = 0; s < shapes; s++)
                {
                    string shapeName = first.GetBlendShapeName(s);
                    int frames = first.GetBlendShapeFrameCount(s);
                    for (int f = 0; f < frames; f++)
                    {
                        Array.Clear(sum, 0, v);
                        for (int i = 0; i < sources.Length; i++)
                        {
                            int index = sources[i].GetBlendShapeIndex(shapeName);
                            if (index < 0) index = s;
                            if (f >= sources[i].GetBlendShapeFrameCount(index)) continue;
                            sources[i].GetBlendShapeFrameVertices(index, f, frame, null, null);
                            float w = weights[i];
                            for (int k = 0; k < v; k++) sum[k] += frame[k] * w;
                        }
                        result.AddBlendShapeFrame(shapeName, first.GetBlendShapeFrameWeight(s, f), sum, null, null);
                    }
                }
            }
            result.RecalculateBounds();
            return result;
        }
    }
}
