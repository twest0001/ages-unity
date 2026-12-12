// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>
    /// Keeps an editable AgesMesh in step with this object's MeshFilter. Change the mesh
    /// with operations, then Apply() to show the result (and update the collider). The
    /// source asset is never modified.
    /// </summary>
    [AddComponentMenu("AGES/Geometry Processing/Mesh Source")]
    [Icon("Packages/com.twest.ages.geom/Editor/Icons/AgesMeshSource.png")]
    [HelpURL(GeometryDocs.Url)]
    [RequireComponent(typeof(MeshFilter))]
    [DisallowMultipleComponent]
    public sealed class AgesMeshSource : MonoBehaviour
    {
        [SerializeField, Tooltip("The mesh to start from. Empty: the MeshFilter's mesh.")]
        Mesh source;
        [SerializeField, Tooltip("Give the MeshCollider the result after each change.")]
        bool updateCollider = true;
        [Tooltip("Options for how the source mesh is read into the editable mesh, such as welding.")]
        [SerializeField] ImportOptions importOptions;

        MeshFilter _filter;
        AgesMesh _mesh;
        Mesh _runtime, _imported;
        bool _showingRuntime;

        /// <summary>The editable mesh; imported on first use.</summary>
        public AgesMesh Mesh
        {
            get
            {
                if (_mesh == null || !_mesh.IsValid) Reimport();
                return _mesh;
            }
        }

        /// <summary>The Unity mesh that shows the editable mesh's contents.</summary>
        public Mesh RuntimeMesh => _runtime;
        public Mesh SourceMesh => source;
        public bool UpdateCollider { get => updateCollider; set => updateCollider = value; }

        /// <summary>Raised after Apply().</summary>
        public event Action<AgesMeshSource> Changed;

        MeshFilter Filter => _filter != null ? _filter : (_filter = GetComponent<MeshFilter>());

        /// <summary>Uses another source mesh and imports it.</summary>
        public void SetSource(Mesh mesh)
        {
            source = mesh;
            if (isActiveAndEnabled) Reimport();
        }

        /// <summary>
        /// Takes over a mesh made by an operation (e.g. the second half of a slice). The
        /// component disposes it. Call before the object is first activated or at any time.
        /// </summary>
        public void Adopt(AgesMesh mesh)
        {
            _mesh?.Dispose();
            _mesh = mesh;
            _imported = null;
            if (isActiveAndEnabled) Apply();
        }

        /// <summary>Discards the editable mesh and imports the source again.</summary>
        public void Reimport()
        {
            if (source == null && Filter.sharedMesh != _runtime) source = Filter.sharedMesh;
            _mesh?.Dispose();
            _mesh = new AgesMesh();
            _imported = source;
            if (source != null) _mesh.SetMesh(source, importOptions).Log(this);
        }

        /// <summary>Writes the editable mesh to the MeshFilter (and collider). Waits for its operations.</summary>
        public void Apply()
        {
            if (_mesh == null || !_mesh.IsValid) return;
            if (_runtime == null)
            {
                _runtime = new Mesh { name = (source != null ? source.name : name) + " (AGES)" };
                _runtime.MarkDynamic();
            }
            _mesh.ToMesh(_runtime);
            Filter.sharedMesh = _runtime;
            _showingRuntime = true;
            if (updateCollider && TryGetComponent<MeshCollider>(out var collider))
            {
                collider.sharedMesh = null; // a collider only re-cooks when the reference changes
                if (_runtime.vertexCount > 0) collider.sharedMesh = _runtime;
            }
            Changed?.Invoke(this);
        }

        void OnEnable()
        {
            // After a disable (or a script reload) the editable mesh is gone: make it again.
            if (_mesh == null || !_mesh.IsValid)
            {
                if (source == null) source = Filter.sharedMesh;
                if (source != null) Reimport();
            }
            else if (_imported == null) Apply(); // adopted
        }

        void Update()
        {
            // Someone else put a different mesh on the filter: that is the new source.
            var shown = Filter.sharedMesh;
            if (shown != null && shown != _runtime && shown != source) SetSource(shown);
            else if (source != _imported && source != null && _imported != null) Reimport();
        }

        void OnDisable()
        {
            if (_showingRuntime && Filter != null && source != null)
            {
                Filter.sharedMesh = source;
                if (updateCollider && TryGetComponent<MeshCollider>(out var collider)) collider.sharedMesh = source;
            }
            if (source != null)
            {
                _showingRuntime = false;
                _mesh?.Dispose();
                _mesh = null;
            }
        }

        void OnDestroy()
        {
            _mesh?.Dispose();
            _mesh = null;
            if (_runtime == null) return;
            if (Application.isPlaying) Destroy(_runtime);
            else DestroyImmediate(_runtime);
        }
    }

    /// <summary>Where the package's documentation is.</summary>
    public static class GeometryDocs
    {
        public const string Url = "Packages/com.twest.ages.geom/Documentation~/geometry.md";
    }
}
