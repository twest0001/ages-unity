// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gi
{
    /// <summary>
    /// Puts a MeshRenderer into the surface cache. Without a card set the cards are
    /// built from the mesh when first needed.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent, RequireComponent(typeof(MeshRenderer), typeof(MeshFilter))]
    [HelpURL("Packages/com.twest.ages.gi/Documentation~/index.md")]
    [AddComponentMenu("AGES/Dynamic Global Illumination/GI Object")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.gi/Editor/Icons/AgesGiComponent.png")]
    public sealed class AgesGIObject : MonoBehaviour
    {
        [Tooltip("Baked cards of this object's mesh. Empty: built at load from the mesh.")]
        public AgesGICardSet cardSet;
        [Tooltip("Capture both sides of the surfaces.")] public bool twoSided;

        static readonly HashSet<AgesGIObject> s_Enabled = new HashSet<AgesGIObject>();
        public static IReadOnlyCollection<AgesGIObject> Enabled => s_Enabled;

        MeshRenderer _renderer;
        MeshFilter _filter;

        public MeshRenderer Renderer => _renderer != null ? _renderer : _renderer = GetComponent<MeshRenderer>();
        public Mesh Mesh => (_filter != null ? _filter : _filter = GetComponent<MeshFilter>()).sharedMesh;

        void OnEnable() => s_Enabled.Add(this);
        void OnDisable() => s_Enabled.Remove(this);
    }
}
