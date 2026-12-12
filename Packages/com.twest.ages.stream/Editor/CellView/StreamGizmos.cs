// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Stream.Editor
{
    /// <summary>Load and unload ranges of a selected source, and the bounds of proxies.</summary>
    internal static class StreamGizmos
    {
        [DrawGizmo(GizmoType.Selected, typeof(StreamingSource))]
        static void Source(StreamingSource source, GizmoType type)
        {
            var position = source.transform.position;
            Handles.Label(position, $"{source.targetState}, priority {source.priority}");
            var layout = CellViewState.CurrentLayout(out var world);
            if (layout == null) return;
            var config = world != null ? world.config : null;
            float scale = config != null ? config.unloadRangeScale : 1f;
            for (int g = 0; g < layout.grids.Count; g++)
            {
                var grid = layout.grids[g];
                if (grid.isProxyGrid) continue;
                if (source.includeGrids.Count > 0 && !source.includeGrids.Contains(grid.name)) continue;
                if (source.excludeGrids.Contains(grid.name)) continue;
                float range = grid.loadingRange;
                foreach (var s in source.shapes)
                    if (s.useGridRange) { range = grid.loadingRange * s.rangeScale; break; }
                range += source.extraRadius;
                Handles.color = CellColors.Ok;
                Handles.DrawWireDisc(position, Vector3.up, range);
                Handles.Label(position + Vector3.forward * range, $"{grid.name} load {range:0} m");
                Handles.color = CellColors.Warn;
                float unload = range * Mathf.Max(1, scale) + grid.cellSize;
                Handles.DrawDottedLine(position + Vector3.forward * range, position + Vector3.forward * unload, 4);
                Handles.DrawWireDisc(position, Vector3.up, unload);
            }
        }

        [DrawGizmo(GizmoType.Selected | GizmoType.Active, typeof(StreamProxy))]
        static void Proxy(StreamProxy proxy, GizmoType type)
        {
            if (!proxy.TryGetComponent<Renderer>(out var r)) return;
            Gizmos.color = CellColors.Proxy;
            Gizmos.DrawWireCube(r.bounds.center, r.bounds.size);
        }
    }
}
