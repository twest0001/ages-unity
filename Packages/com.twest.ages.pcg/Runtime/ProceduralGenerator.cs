// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>A generator's value for one graph parameter.</summary>
    [Serializable]
    public sealed class ParameterOverride
    {
        [Tooltip("Name of the graph parameter this value overrides.")]
        public string name;
        [Tooltip("AGES_PCG_ATTR_*")]
        public int type;
        [Tooltip("Turn the override off to use the graph's own value.")]
        public bool enabled = true;
        [Tooltip("Value used for number, vector, and bool parameters; x is used for single numbers.")]
        public Vector4 number;
        [Tooltip("Value used for text parameters.")]
        public string text;
    }

    /// <summary>
    /// Runs a procedural graph over a box. Generated output is never saved into
    /// the scene: it is generated again, identically, on load.
    /// </summary>
    [ExecuteAlways]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Procedural Graph/Generator")]
    [UnityEngine.Icon("Packages/com.twest.ages.pcg/Editor/Icons/ProceduralGenerator.png")]
    public sealed class ProceduralGenerator : MonoBehaviour
    {
        [Tooltip("Procedural graph this generator runs.")]
        public ProceduralGraphAsset graph;
        [AgesUnit("m")] public Vector3 size = new Vector3(100, 100, 100);
        [Tooltip("Combined with every node's seed.")]
        public int seed = 42;

        [Header("Cells")]
        [Tooltip("Split into world-anchored cells, so edits and runtime generation only touch some of them.")]
        public bool partitioned;
        [AgesUnit("m"), Tooltip("Cell size in meters (a power of two); 0 uses the graph's default.")]
        public int gridSize;
        [Tooltip("Cells are also split along the up axis.")]
        public bool grid3D;

        [Header("Generation")]
        [Tooltip("Generate as soon as the scene loads.")]
        public bool generateOnLoad = true;
        [Tooltip("Regenerate the cells an edit touches.")]
        public bool autoRefresh = true;
        [Tooltip("Create and clean cells around generation sources (cameras, players).")]
        public bool runtimeGeneration;
        [Min(0.01f)] public float generationRadiusScale = 1;
        [Min(0.01f)] public float cleanupRadiusScale = 1;

        [Header("Graph parameters")]
        [Tooltip("Graph parameter values that replace the graph's defaults for this generator.")]
        public List<ParameterOverride> overrides = new List<ParameterOverride>();

        [SerializeField, HideInInspector] ulong _id;

        /// <summary>Saved with the scene; generators are created in id order, so results repeat.</summary>
        public ulong Id
        {
            get
            {
                if (_id == 0) _id = BitConverter.ToUInt64(Guid.NewGuid().ToByteArray(), 0) | 1ul;
                return _id;
            }
        }

        public void ReassignId() => _id = 0;

        public ProceduralWorld World => ProceduralWorld.For(gameObject.scene);

        void OnEnable()
        {
            _ = Id;
            ProceduralRegistry.Generators.Add(this);
            ProceduralWorld.Require(gameObject.scene);
        }

        void OnDisable() => ProceduralRegistry.Generators.Remove(this);

        /// <summary>Generates missing cells.</summary>
        [ContextMenu("Generate")] public void Generate() => Request(AgesPcgH.AGES_PCG_REQUEST_GENERATE);
        /// <summary>Removes all output.</summary>
        [ContextMenu("Cleanup")] public void Cleanup() => Request(AgesPcgH.AGES_PCG_REQUEST_CLEANUP);
        /// <summary>Regenerates cells that edits have touched.</summary>
        [ContextMenu("Refresh")] public void Refresh() => Request(AgesPcgH.AGES_PCG_REQUEST_REFRESH);
        /// <summary>Regenerates everything, ignoring the result cache.</summary>
        [ContextMenu("Regenerate")] public void Regenerate() => Request(AgesPcgH.AGES_PCG_REQUEST_REGENERATE);

        void Request(int request)
        {
            ProceduralWorld.Require(gameObject.scene);
            var world = World;
            if (world != null) world.Request(this, request);
        }

        /// <summary>State, cell and instance counts from the library.</summary>
        public bool TryGetInfo(out AgesPcgGeneratorInfo info)
        {
            info = default;
            var world = World;
            return world != null && world.TryGetInfo(this, out info);
        }

        void OnDrawGizmos() => DrawBox(0.35f);
        void OnDrawGizmosSelected() => DrawBox(1f);

        void DrawBox(float alpha)
        {
            Gizmos.color = new Color(0.35f, 0.8f, 0.55f, alpha);
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.DrawWireCube(Vector3.zero, size);
        }
    }
}
