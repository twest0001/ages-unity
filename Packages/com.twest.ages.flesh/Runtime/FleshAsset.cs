// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Flesh
{
    /// <summary>One muscle: where it starts and ends on the tet mesh, and how it contracts.</summary>
    [Serializable]
    public sealed class FleshMuscle
    {
        [Tooltip("Name of the muscle, shown in the muscle list.")]
        public string name = "Muscle";
        [Tooltip("Tet-mesh vertices where the muscle starts.")]
        public int[] originVertices = Array.Empty<int>();
        [Tooltip("Tet-mesh vertices where the muscle ends.")]
        public int[] insertionVertices = Array.Empty<int>();
        [Tooltip("Tetrahedra that make up the muscle.")]
        public int[] tets = Array.Empty<int>();
        [Range(0.05f, 1f), Tooltip("Fiber length at full activation, as a share of the rest length.")]
        public float fiberLengthRatioAtMax = 0.5f;
        [Range(0f, 0.99f), Tooltip("Length-based activation reaches 1 at this share of the rest length.")]
        public float lengthRatioThreshold = 0.75f;
        [Min(0f), Tooltip("Target volume scale while contracting.")]
        public float contractionVolumeScale = 1f;
        [Min(0f), Tooltip("Target volume scale while inflating.")]
        public float inflationVolumeScale = 1f;
    }

    /// <summary>A spring from a tet-mesh vertex to a bone.</summary>
    [Serializable]
    public struct FleshAttachment
    {
        [Tooltip("Index of the tet-mesh vertex that the spring is attached to.")]
        public int vertex;
        [Tooltip("Index of the bone that the spring is attached to.")]
        public int bone;
        [Tooltip("N/m")] public float stiffness;
        [Tooltip("Damping of the spring; higher settles motion faster.")]
        public float damping;
    }

    /// <summary>
    /// A cooked soft body: a tetrahedral mesh in the renderer's bind space, which vertices the
    /// bones drive, muscles, material, and the native blobs (FLSH asset and FBND render binding).
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Flesh/Flesh Asset", fileName = "FleshAsset")]
    [HelpURL("Packages/com.twest.ages.flesh/Documentation~/index.md")]
    [UnityEngine.Icon("Packages/com.twest.ages.flesh/Editor/Icons/AgesFleshAsset.png")]
    public sealed class FleshAsset : ScriptableObject
    {
        [Tooltip("The mesh drawn on screen. Its bind space is the space of the tet mesh.")]
        public Mesh renderMesh;

        [Header("Tet mesh (meters, bind pose)")]
        [Tooltip("Vertex positions of the tetrahedral mesh in meters, in the bind pose.")]
        public Vector3[] positions = Array.Empty<Vector3>();
        [Tooltip("Four vertex indices per tetrahedron.")]
        public int[] tets = Array.Empty<int>();
        [Tooltip("Per vertex: 1 = driven by the bones, 0 = simulated.")]
        public float[] kinematic = Array.Empty<float>();
        [Tooltip("Per vertex: up to four bone influences.")]
        public BoneWeight[] weights = Array.Empty<BoneWeight>();
        [Tooltip("Optional per tetrahedron stiffness multiplier.")]
        public float[] stiffnessMap = Array.Empty<float>();

        [Header("Skeleton")]
        [Tooltip("Names of the bones that drive the kinematic part of the mesh.")]
        public string[] boneNames = Array.Empty<string>();
        [Tooltip("Component-space transform of each bone at the bind pose.")]
        public Matrix4x4[] bindPoses = Array.Empty<Matrix4x4>();

        [Header("Material")]
        [Min(1f), Tooltip("Young's modulus, pascals.")] public float youngsModulus = 1e5f;
        [Range(0f, 0.499f)] public float poissonRatio = 0.45f;
        [Min(1f), Tooltip("kg/m3")] public float density = 1000f;

        [Tooltip("Muscles that can contract the soft body.")]
        public List<FleshMuscle> muscles = new List<FleshMuscle>();
        [Tooltip("Springs that tie tet-mesh vertices to bones.")]
        public List<FleshAttachment> attachments = new List<FleshAttachment>();

        [SerializeField, HideInInspector] byte[] cooked = Array.Empty<byte>();
        [SerializeField, HideInInspector] byte[] binding = Array.Empty<byte>();
        [SerializeField, HideInInspector] string cookError = "";

        public byte[] Cooked => cooked;
        public byte[] Binding => binding;
        public string CookError => cookError;
        public bool IsCooked => cooked.Length > 0 && string.IsNullOrEmpty(cookError);
        public int VertexCount => positions.Length;
        public int TetCount => tets.Length / 4;

        /// <summary>Runs the native cook. On failure the old blobs are dropped and the reason is kept.</summary>
        public bool Cook()
        {
            try
            {
                var blob = FleshCook.CookAsset(this);
                binding = renderMesh ? FleshCook.CookBinding(blob, renderMesh) : Array.Empty<byte>();
                cooked = blob;
                cookError = "";
                return true;
            }
            catch (Exception e) // a bad mesh or a missing library: the inspector shows it
            {
                cooked = Array.Empty<byte>();
                binding = Array.Empty<byte>();
                cookError = e.Message;
                return false;
            }
        }
    }
}
