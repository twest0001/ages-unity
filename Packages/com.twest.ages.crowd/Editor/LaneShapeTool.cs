// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.EditorTools;
using UnityEngine;

namespace Ages.Crowd.EditorTools
{
    /// <summary>Scene view editing of a Lane Shape's points and handles, with Undo.</summary>
    [EditorTool("Edit Lane Shape", typeof(LaneShape))]
    public sealed class LaneShapeTool : EditorTool
    {
        public override void OnToolGUI(EditorWindow window)
        {
            var shape = (LaneShape)target;
            var t = shape.transform;
            for (int i = 0; i < shape.points.Count; i++)
            {
                var p = shape.points[i];
                Vector3 world = t.TransformPoint(p.position);
                EditorGUI.BeginChangeCheck();
                Vector3 moved = Handles.PositionHandle(world, t.rotation);
                Vector3 inWorld = default, outWorld = default;
                if (p.smooth)
                {
                    inWorld = t.TransformPoint(p.position + p.inHandle);
                    outWorld = t.TransformPoint(p.position + p.outHandle);
                    float size = HandleUtility.GetHandleSize(world) * 0.08f;
                    Handles.DrawDottedLine(world, inWorld, 3);
                    Handles.DrawDottedLine(world, outWorld, 3);
                    inWorld = Handles.FreeMoveHandle(inWorld, size, Vector3.zero, Handles.DotHandleCap);
                    outWorld = Handles.FreeMoveHandle(outWorld, size, Vector3.zero, Handles.DotHandleCap);
                }
                if (!EditorGUI.EndChangeCheck()) continue;
                Undo.RecordObject(shape, "Edit lane shape");
                if (p.smooth)
                {
                    p.inHandle = t.InverseTransformPoint(inWorld) - p.position;
                    p.outHandle = t.InverseTransformPoint(outWorld) - p.position;
                }
                p.position = t.InverseTransformPoint(moved);
                shape.points[i] = p;
                PrefabUtility.RecordPrefabInstancePropertyModifications(shape);
            }
        }
    }
}
