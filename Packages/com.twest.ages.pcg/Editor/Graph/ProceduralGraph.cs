// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.GraphToolkit.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Pcg.Editor
{
    /// <summary>A procedural graph (*.procgraph), edited in Graph Toolkit and cooked on import.</summary>
    [Graph(AssetExtension, GraphOptions.SupportsSubgraphs)]
    [Serializable]
    internal sealed class ProceduralGraph : Graph
    {
        public const string AssetExtension = "procgraph";
        const string CreatePath = "Assets/Create/AGES/Procedural/Procedural Graph";

        /// <summary>Node ids seen by the last change, to notice removed nodes.</summary>
        [NonSerialized] HashSet<Hash128> _ids;

        [MenuItem(CreatePath, priority = 80)]
        static void CreateAsset() => GraphDatabase.PromptInProjectBrowserToCreateNewAsset<ProceduralGraph>("New Procedural Graph");

        public override bool IsConnectionAllowed(IPort output, IPort input)
        {
            uint from = PortTypes.MaskOf(output.DataType), to = PortTypes.MaskOf(input.DataType);
            if (from == 0 || to == 0) return base.IsConnectionAllowed(output, input);
            if (PortTypes.IsValueType(input.DataType)) return output.DataType == input.DataType;
            return (from & to) != 0;
        }

        protected override IEnumerable<Type> BuildAvailableVariableTypes(IReadOnlyCollection<Type> baseSupportedTypes) =>
            new[]
            {
                typeof(float), typeof(int), typeof(bool), typeof(Vector3), typeof(string),
                // Subgraph inputs and outputs.
                typeof(AnyData), typeof(PointData), typeof(SpatialData), typeof(SplineData), typeof(SurfaceData),
                typeof(VolumeData),
            };

        public override void OnGraphChanged(GraphLogger logger)
        {
            var now = new HashSet<Hash128>();
            foreach (var node in GetNodes()) now.Add(node.ID);
            bool removed = _ids != null && !now.IsSupersetOf(_ids);
            _ids = now;
            GraphChecks.Run(this, logger, removed);
        }
    }

    [DataTypeStyleMapper(typeof(ProceduralGraph))]
    internal sealed class ProceduralPortStyles : DataTypeStyleMapper
    {
        public ProceduralPortStyles()
        {
            foreach (var (type, color) in PortTypes.Colors) Register(type, color);
        }
    }
}
