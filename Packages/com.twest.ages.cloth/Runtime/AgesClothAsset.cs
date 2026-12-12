// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>One painted weight map of a sim LOD.</summary>
    [Serializable]
    public sealed class ClothWeightMap
    {
        /// <summary>AGES_CLOTH_MAP_*.</summary>
        [Tooltip("Which kind of per-vertex data this map holds, such as maximum distance.")]
        public int target;
        /// <summary>One value per sim vertex: metres (component units) for the distance maps, [0, 1] otherwise.</summary>
        [Tooltip("One value per sim vertex: meters (component units) for the distance maps, [0, 1] otherwise.")]
        public float[] values = Array.Empty<float>();
    }

    /// <summary>One simulation mesh LOD in component space at the reference pose.</summary>
    [Serializable]
    public sealed class ClothSimLod
    {
        [Tooltip("Simulation vertex positions in component space at the reference pose.")]
        public Vector3[] positions = Array.Empty<Vector3>();
        [Tooltip("Simulation vertex normals in component space.")]
        public Vector3[] normals = Array.Empty<Vector3>();
        [Tooltip("Triangle corner indexes into the simulation vertices, three per triangle.")]
        public int[] triangles = Array.Empty<int>();
        [Tooltip("Number of bone influences for each simulation vertex.")]
        public byte[] influenceCounts = Array.Empty<byte>();
        /// <summary>Flat: influenceCounts[v] entries per vertex, indices into the asset's bones.</summary>
        [Tooltip("Flat: influenceCounts[v] entries per vertex, indices into the asset's bones.")]
        public ushort[] influenceBones = Array.Empty<ushort>();
        [Tooltip("Weight of each bone influence, in the same order as the bone indexes.")]
        public float[] influenceWeights = Array.Empty<float>();
        [Tooltip("Painted weight maps of this simulation LOD.")]
        public List<ClothWeightMap> maps = new List<ClothWeightMap>();
        /// <summary>Vertices taking part in self-collision; empty = every vertex.</summary>
        [Tooltip("Vertices taking part in self-collision; empty = every vertex.")]
        public int[] selfCollisionVertices = Array.Empty<int>();

        public int VertexCount => positions.Length;
        public int TriangleCount => triangles.Length / 3;

        public ClothWeightMap FindMap(int target)
        {
            foreach (var m in maps)
                if (m.target == target) return m;
            return null;
        }

        /// <summary>The map for a target, created with every value at <paramref name="fill"/> if missing.</summary>
        public ClothWeightMap GetOrAddMap(int target, float fill)
        {
            var map = FindMap(target);
            if (map == null)
            {
                map = new ClothWeightMap { target = target };
                maps.Add(map);
            }
            if (map.values.Length != VertexCount)
            {
                var old = map.values;
                map.values = new float[VertexCount];
                for (int i = 0; i < map.values.Length; i++) map.values[i] = i < old.Length ? old[i] : fill;
            }
            return map;
        }
    }

    /// <summary>The static part of the render copy: what deform_range moves, plus what never changes.</summary>
    [Serializable]
    public sealed class ClothRenderData
    {
        [Serializable]
        public sealed class Part
        {
            [Tooltip("Index of the source mesh submesh this part draws.")]
            public int sourceSubmesh;
            [Tooltip("Triangle corner indexes of this part into the render vertices.")]
            public int[] indices = Array.Empty<int>();
        }

        /// <summary>Source mesh vertex of each render vertex.</summary>
        [Tooltip("Source mesh vertex of each render vertex.")]
        public int[] vertexMap = Array.Empty<int>();
        [Tooltip("Render vertex positions at the reference pose.")]
        public Vector3[] positions = Array.Empty<Vector3>();
        [Tooltip("Render vertex normals at the reference pose.")]
        public Vector3[] normals = Array.Empty<Vector3>();
        [Tooltip("Render vertex tangents at the reference pose.")]
        public Vector4[] tangents = Array.Empty<Vector4>();
        [Tooltip("First UV set of the render vertices.")]
        public Vector4[] uv0 = Array.Empty<Vector4>();
        [Tooltip("Second UV set of the render vertices.")]
        public Vector4[] uv1 = Array.Empty<Vector4>();
        [Tooltip("Vertex colors of the render vertices.")]
        public Color32[] colors = Array.Empty<Color32>();
        [Tooltip("Number of bone influences for each render vertex.")]
        public byte[] influenceCounts = Array.Empty<byte>();
        [Tooltip("Bone indexes of the render vertex influences.")]
        public ushort[] influenceBones = Array.Empty<ushort>();
        [Tooltip("Weight of each render vertex bone influence.")]
        public float[] influenceWeights = Array.Empty<float>();
        [Tooltip("Submesh parts of the render copy.")]
        public List<Part> parts = new List<Part>();
        /// <summary>The source mesh has submeshes that are not cloth: the skinned renderer keeps drawing those.</summary>
        [Tooltip("The source mesh has submeshes that are not cloth: the skinned renderer keeps drawing those.")]
        public bool partial;

        public int VertexCount => vertexMap.Length;
    }

    /// <summary>
    /// A cooked cloth: simulation LODs with painted weight maps, the bones they follow,
    /// the render data and the native blobs (CLTH asset and one CRBD binding per LOD).
    /// Make one with Window &gt; AGES &gt; Cloth &gt; Create Cloth Asset.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Cloth/Cloth Asset", fileName = "ClothAsset")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesClothAsset.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesClothAsset : ScriptableObject
    {
        [Tooltip("The skinned mesh this cloth was made from.")]
        public Mesh sourceMesh;
        [Tooltip("Default simulation settings stored in the cooked asset. Instances may override them.")]
        public AgesClothSettings defaultSettings;
        [Tooltip("Build the embeddings that carry the cloth shape across a LOD switch. Off: a LOD switch restarts from the animation pose.")]
        public bool lodTransitions = true;
        [Tooltip("Blend smoothly between fixed and simulated vertices in the LOD embeddings.")]
        public bool smoothLodTransitions = true;
        [Tooltip("Use several sim triangles per vertex in the LOD embeddings.")]
        public bool multipleInfluenceLodTransitions;
        [Tooltip("Render vertices follow several sim triangles (smoother, slightly slower).")]
        public bool multipleInfluences = true;
        [Tooltip("Blend smoothly between fixed and simulated render vertices.")]
        public bool smoothTransitions = true;
        [Min(0.001f), AgesUnit("m"), Tooltip("Radius of the multiple-influence blend (component units).")]
        public float kernelMaxDistance = 1f;

        [Tooltip("Bone names, in the order the influences index them.")]
        public string[] boneNames = Array.Empty<string>();
        [Tooltip("Component-space transform of each bone at the reference pose.")]
        public Matrix4x4[] bindPoses = Array.Empty<Matrix4x4>();
        [Tooltip("Bone whose motion defines the reference space for inertia and teleports.")]
        public int referenceBone;

        [Tooltip("Simulation mesh levels of detail, finest first.")]
        public List<ClothSimLod> lods = new List<ClothSimLod>();
        [Tooltip("Render copy of the source mesh that the simulation deforms.")]
        public ClothRenderData render = new ClothRenderData();

        [SerializeField, HideInInspector] byte[] cooked = Array.Empty<byte>();
        [SerializeField, HideInInspector] List<CookedBinding> bindings = new List<CookedBinding>();
        [SerializeField, HideInInspector] string cookedInputHash = "";
        [SerializeField, HideInInspector] string cookError = "";
        [SerializeField, HideInInspector] long cookedTicks;

        [Serializable]
        class CookedBinding
        {
            [Tooltip("Cooked binding data for one simulation LOD.")]
            public byte[] bytes = Array.Empty<byte>();
        }

        public byte[] Cooked => cooked;
        public int BindingCount => bindings.Count;
        public byte[] Binding(int lod) => bindings.Count == 0 ? null : bindings[Mathf.Clamp(lod, 0, bindings.Count - 1)].bytes;
        public string CookError => cookError;
        public DateTime? CookedUtc => cookedTicks == 0 ? (DateTime?)null : new DateTime(cookedTicks, DateTimeKind.Utc);
        public bool IsCooked => cooked.Length > 0 && string.IsNullOrEmpty(cookError);
        public bool IsStale => !IsCooked || cookedInputHash != InputHash();

        public long CookedBytes
        {
            get
            {
                long total = cooked.Length;
                foreach (var b in bindings) total += b.bytes.Length;
                return total;
            }
        }

        /// <summary>
        /// Cooks the asset and one render binding per LOD with the native library. Returns false
        /// (and keeps the message in CookError) if the inputs are rejected.
        /// </summary>
        public bool Cook()
        {
            cookError = "";
            try
            {
                string hash = InputHash();
                var blob = ClothCook.Asset(this);
                var list = new List<CookedBinding>();
                if (render.VertexCount > 0)
                    for (int lod = 0; lod < lods.Count; lod++)
                        list.Add(new CookedBinding { bytes = ClothCook.Binding(this, blob, lod) });
                cooked = blob;
                bindings = list;
                cookedInputHash = hash;
                cookedTicks = DateTime.UtcNow.Ticks;
                return true;
            }
            catch (Exception e) when (e is AgesException || e is ArgumentException || e is InvalidOperationException)
            {
                cookError = e.Message;
                cooked = Array.Empty<byte>();
                bindings = new List<CookedBinding>();
                return false;
            }
        }

        /// <summary>A hash of everything the cooker reads.</summary>
        public string InputHash()
        {
            var h = new Hash128();
            var settings = defaultSettings ? JsonUtility.ToJson(defaultSettings) : "";
            h.Append(settings);
            h.Append(string.Join("\n", boneNames));
            h.Append(bindPoses);
            h.Append(referenceBone);
            h.Append((lodTransitions ? 1 : 0) | (smoothLodTransitions ? 2 : 0) | (multipleInfluenceLodTransitions ? 4 : 0) |
                     (multipleInfluences ? 8 : 0) | (smoothTransitions ? 16 : 0));
            h.Append(kernelMaxDistance);
            h.Append(lods.Count);
            foreach (var lod in lods)
            {
                h.Append(lod.positions);
                h.Append(lod.normals);
                h.Append(lod.triangles);
                h.Append(lod.influenceCounts);
                h.Append(lod.influenceBones);
                h.Append(lod.influenceWeights);
                h.Append(lod.selfCollisionVertices);
                h.Append(lod.maps.Count);
                foreach (var m in lod.maps)
                {
                    h.Append(m.target);
                    h.Append(m.values);
                }
            }
            h.Append(render.positions);
            h.Append(render.normals);
            h.Append(render.tangents);
            h.Append(render.influenceCounts);
            h.Append(render.influenceBones);
            h.Append(render.influenceWeights);
            foreach (var part in render.parts) h.Append(part.indices);
            return h.ToString();
        }
    }
}
