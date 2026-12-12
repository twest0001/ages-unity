// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.EditorTools;
using UnityEngine;

namespace Ages.Water.Editor
{
    /// <summary>
    /// Edits a water body's spline: drag points; the selected point shows tangent,
    /// width, depth and velocity handles. Ctrl+click a segment's middle dot adds a
    /// point, Delete removes the selected one.
    /// </summary>
    [EditorTool("AGES Water Spline", typeof(AgesWaterVolume))]
    sealed class WaterSplineTool : EditorTool
    {
        int m_Selected;

        public override GUIContent toolbarIcon => new GUIContent("Water", "AGES water spline");

        public override void OnToolGUI(EditorWindow window)
        {
            if (!(target is AgesWaterVolume v) || v.points.Count == 0) return;
            var t = v.transform;
            bool river = v is AgesRiver;
            int n = v.points.Count;
            m_Selected = Mathf.Clamp(m_Selected, 0, n - 1);

            var e = Event.current;
            if (e.type == EventType.KeyDown && (e.keyCode == KeyCode.Delete || e.keyCode == KeyCode.Backspace) && n > v.MinPoints)
            {
                Change(v, "Delete water point", () => v.points.RemoveAt(m_Selected));
                e.Use();
                return;
            }

            int segments = river ? n - 1 : n;
            for (int i = 0; i < segments; ++i)
            {
                var a = v.points[i];
                var b = v.points[(i + 1) % n];
                Vector3 p0 = t.TransformPoint(a.position), p1 = t.TransformPoint(b.position);
                Vector3 m0, m1;
                if (v.autoTangents)
                {
                    m0 = AutoTangent(v, i, river);
                    m1 = AutoTangent(v, (i + 1) % n, river);
                }
                else
                {
                    m0 = t.TransformVector(a.leaveTangent);
                    m1 = t.TransformVector(b.arriveTangent);
                }
                Handles.DrawBezier(p0, p1, p0 + m0 / 3f, p1 - m1 / 3f, Color.cyan, null, 2f);

                var middle = (p0 + p1) * 0.5f + (m0 - m1) / 8f;
                float size = HandleUtility.GetHandleSize(middle) * 0.05f;
                if (Handles.Button(middle, Quaternion.identity, size, size * 1.5f, Handles.DotHandleCap) && e.control)
                {
                    int at = i + 1;
                    var added = new WaterPoint
                    {
                        position = t.InverseTransformPoint(middle),
                        arriveTangent = (a.leaveTangent + b.arriveTangent) * 0.25f,
                        leaveTangent = (a.leaveTangent + b.arriveTangent) * 0.25f,
                        width = (a.width + b.width) * 0.5f, depth = (a.depth + b.depth) * 0.5f,
                        velocity = (a.velocity + b.velocity) * 0.5f,
                    };
                    Change(v, "Add water point", () => v.points.Insert(at, added));
                    m_Selected = at;
                    return;
                }
            }

            for (int i = 0; i < n; ++i)
            {
                var point = v.points[i];
                var world = t.TransformPoint(point.position);
                float size = HandleUtility.GetHandleSize(world) * 0.1f;
                Handles.color = i == m_Selected ? Color.yellow : Color.white;
                if (Handles.Button(world, Quaternion.identity, size, size, Handles.SphereHandleCap)) m_Selected = i;
                if (point.velocity != 0f && n > 1)
                {
                    var along = AutoTangent(v, i, river).normalized;
                    Handles.ArrowHandleCap(0, world, Quaternion.LookRotation(along * Mathf.Sign(point.velocity)),
                        HandleUtility.GetHandleSize(world), EventType.Repaint);
                }
            }

            var selected = v.points[m_Selected];
            var position = t.TransformPoint(selected.position);
            var forward = AutoTangent(v, m_Selected, river);
            forward.y = 0f;
            forward = forward.sqrMagnitude > 1e-6f ? forward.normalized : t.forward;
            var side = Vector3.Cross(Vector3.up, forward);
            float handle = HandleUtility.GetHandleSize(position) * 0.08f;

            EditorGUI.BeginChangeCheck();
            var moved = Handles.PositionHandle(position, t.rotation);
            var edited = selected;
            edited.position = t.InverseTransformPoint(moved);

            if (!v.autoTangents)
            {
                var leave = position + t.TransformVector(selected.leaveTangent) / 3f;
                var arrive = position - t.TransformVector(selected.arriveTangent) / 3f;
                Handles.color = Color.magenta;
                Handles.DrawDottedLine(arrive, leave, 3f);
                var newLeave = Handles.FreeMoveHandle(leave, handle, Vector3.zero, Handles.CircleHandleCap);
                var newArrive = Handles.FreeMoveHandle(arrive, handle, Vector3.zero, Handles.CircleHandleCap);
                // The two stay in line: the one dragged mirrors onto the other.
                if (newLeave != leave) edited.leaveTangent = edited.arriveTangent = t.InverseTransformVector((newLeave - position) * 3f);
                else if (newArrive != arrive) edited.leaveTangent = edited.arriveTangent = t.InverseTransformVector((position - newArrive) * 3f);
            }
            if (river)
            {
                Handles.color = Color.green;
                var edge = position + side * (selected.width * 0.5f);
                Handles.DrawLine(position - side * (selected.width * 0.5f), edge);
                var newEdge = Handles.Slider(edge, side, handle, Handles.CubeHandleCap, 0f);
                if (newEdge != edge) edited.width = Mathf.Max(0f, 2f * Vector3.Dot(newEdge - position, side));
            }
            {
                Handles.color = Color.blue;
                var bottom = position - Vector3.up * selected.depth;
                Handles.DrawLine(position, bottom);
                var newBottom = Handles.Slider(bottom, Vector3.down, handle, Handles.CubeHandleCap, 0f);
                if (newBottom != bottom) edited.depth = Mathf.Max(0f, position.y - newBottom.y);

                Handles.color = Color.red;
                var tip = position + forward * (1f + selected.velocity);
                var newTip = Handles.Slider(tip, forward, handle, Handles.ConeHandleCap, 0f);
                if (newTip != tip) edited.velocity = Vector3.Dot(newTip - position, forward) - 1f;
            }
            Handles.Label(position + Vector3.up * handle * 4f,
                $"{(river ? $"width {selected.width:0.#} m, " : "")}depth {selected.depth:0.#} m, flow {selected.velocity:0.#} m/s");
            if (EditorGUI.EndChangeCheck())
                Change(v, "Edit water point", () => v.points[m_Selected] = edited);
        }

        static Vector3 AutoTangent(AgesWaterVolume v, int i, bool river)
        {
            int n = v.points.Count;
            int prev = river ? Mathf.Max(i - 1, 0) : (i + n - 1) % n;
            int next = river ? Mathf.Min(i + 1, n - 1) : (i + 1) % n;
            var d = v.transform.TransformVector(v.points[next].position - v.points[prev].position);
            return river && (prev == i || next == i) ? d : d * 0.5f;
        }

        static void Change(AgesWaterVolume v, string name, System.Action action)
        {
            Undo.RecordObject(v, name);
            action();
            v.MarkDirty();
            EditorUtility.SetDirty(v);
        }
    }
}
