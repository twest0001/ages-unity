// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Mathematics;
using UnityEditor;
using UnityEditor.Overlays;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    /// <summary>What the Scene view draws for AGES physics (shared by gizmos, overlay and debugger).</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class PhysicsDraw
    {
        static bool Get(string key, bool fallback) => EditorPrefs.GetBool("Ages.Physics.Draw." + key, fallback);
        static void Set(string key, bool value)
        {
            EditorPrefs.SetBool("Ages.Physics.Draw." + key, value);
            SceneView.RepaintAll();
        }

        public static bool AllShapes { get => Get("AllShapes", false); set => Set("AllShapes", value); }
        public static bool CentreOfMass { get => Get("CoM", true); set => Set("CoM", value); }
        public static bool Joints { get => Get("Joints", true); set => Set("Joints", value); }
        public static bool Contacts { get => Get("Contacts", false); set => Set("Contacts", value); }
        public static bool Islands { get => Get("Islands", false); set => Set("Islands", value); }

        public static readonly Color Shape = new Color(1f, 0.631f, 0.149f, 0.55f);
        public static readonly Color Selected = new Color(1f, 0.78f, 0.3f, 1f);
        public static readonly Color Probe = new Color(0.4f, 0.85f, 1f, 0.8f);
        public static readonly Color Limit = new Color(1f, 0.631f, 0.149f, 0.12f);

        static readonly Dictionary<ulong, Vector3[]> s_Lines = new Dictionary<ulong, Vector3[]>();

        /// <summary>Wire edges of a cooked geometry (pairs of points), or null when it can't be shown.</summary>
        static Vector3[] Lines(AgesGeometryAsset asset)
        {
            if (asset == null || !asset.IsCooked) return null;
            ulong id = asset.GeometryId;
            if (s_Lines.TryGetValue(id, out var lines)) return lines;
            if (!PhysicsCooking.TryInfo(asset, out _)) return null;
            var (points, indices) = PhysSystem.GeometryTriangles(id);
            var edges = new HashSet<long>();
            var result = new List<Vector3>();
            for (int i = 0; i + 2 < indices.Length && result.Count < 60000; i += 3)
                for (int e = 0; e < 3; e++)
                {
                    int a = indices[i + e], b = indices[i + (e + 1) % 3];
                    if (edges.Add(((long)math.min(a, b) << 32) | (uint)math.max(a, b)))
                    {
                        result.Add(points[a]);
                        result.Add(points[b]);
                    }
                }
            return s_Lines[id] = result.ToArray();
        }

        public static void Collider(AgesCollider collider, bool selected)
        {
            var color = collider.isTrigger ? Probe : selected ? Selected : Shape;
            var t = collider.transform;
            var s = t.lossyScale;
            var centre = t.TransformPoint(collider.center);
            using (new Handles.DrawingScope(color))
            {
                switch (collider)
                {
                    case AgesBoxCollider box:
                        using (new Handles.DrawingScope(color, Matrix4x4.TRS(centre, t.rotation, Vector3.one)))
                            Handles.DrawWireCube(Vector3.zero, Vector3.Scale(box.size, s).Abs());
                        break;
                    case AgesSphereCollider sphere:
                        float r = sphere.WorldRadius;
                        Handles.DrawWireDisc(centre, t.right, r);
                        Handles.DrawWireDisc(centre, t.up, r);
                        Handles.DrawWireDisc(centre, t.forward, r);
                        break;
                    case AgesCapsuleCollider capsule:
                        capsule.WorldSize(out float radius, out float half);
                        Capsule(centre, t.rotation * capsule.AxisVector, radius, half);
                        break;
                    case AgesConvexCollider convex:
                        Geometry(Lines(convex.cooked), convex.mesh, centre, t);
                        break;
                    case AgesMeshCollider mesh:
                        Geometry(Lines(mesh.cooked), mesh.mesh, centre, t);
                        break;
                    case AgesTerrainCollider terrain when terrain.terrain != null:
                        var size = terrain.terrain.size;
                        Handles.DrawWireCube(t.position + size * 0.5f, size);
                        break;
                }
            }
        }

        static void Geometry(Vector3[] lines, Mesh source, Vector3 centre, Transform t)
        {
            using (new Handles.DrawingScope(Handles.color, Matrix4x4.TRS(centre, t.rotation, t.lossyScale)))
            {
                if (lines != null) Handles.DrawLines(lines);
                else if (source != null) Handles.DrawWireCube(source.bounds.center, source.bounds.size);
            }
        }

        static void Capsule(Vector3 centre, Vector3 axis, float radius, float half)
        {
            var side = Vector3.Cross(axis, math.abs(axis.y) < 0.9f ? Vector3.up : Vector3.right).normalized;
            var other = Vector3.Cross(axis, side);
            Vector3 top = centre + axis * half, bottom = centre - axis * half;
            Handles.DrawWireDisc(top, axis, radius);
            Handles.DrawWireDisc(bottom, axis, radius);
            foreach (var d in new[] { side, other, -side, -other }) Handles.DrawLine(top + d * radius, bottom + d * radius);
            Handles.DrawWireArc(top, other, side, 180, radius);
            Handles.DrawWireArc(top, side, other, -180, radius);
            Handles.DrawWireArc(bottom, other, side, -180, radius);
            Handles.DrawWireArc(bottom, side, other, 180, radius);
        }

        public static void Joint(AgesJoint joint, bool selected)
        {
            joint.ComputeFrames(out var child, out var parent);
            var t = joint.transform;
            var anchor = t.position + t.rotation * child.position;
            var childRotation = t.rotation * child.rotation;
            var parentRotation = joint.connectedBody != null ? joint.connectedBody.transform.rotation * parent.rotation : parent.rotation;
            var other = joint.connectedBody != null
                ? joint.connectedBody.transform.position + joint.connectedBody.transform.rotation * parent.position
                : parent.position;
            float size = HandleUtility.GetHandleSize(anchor) * (selected ? 0.9f : 0.45f);

            Handles.color = joint.IsBroken ? Color.red : Selected;
            Handles.SphereHandleCap(0, anchor, Quaternion.identity, size * 0.15f, EventType.Repaint);
            if ((other - anchor).sqrMagnitude > 1e-6f) Handles.DrawDottedLine(anchor, other, 4);
            Handles.color = new Color(0.9f, 0.3f, 0.3f);
            Handles.DrawLine(anchor, anchor + childRotation * Vector3.right * size);
            Handles.color = new Color(0.4f, 0.8f, 0.3f);
            Handles.DrawLine(anchor, anchor + childRotation * Vector3.up * size);
            Handles.color = new Color(0.3f, 0.5f, 0.95f);
            Handles.DrawLine(anchor, anchor + childRotation * Vector3.forward * size);

            joint.Motions(out var x, out var y, out var z, out var twist, out var swing1, out var swing2);
            var pr = parentRotation;
            Arc(twist, anchor, pr * Vector3.right, pr * Vector3.up, joint.twistLimit, size);
            Arc(swing2, anchor, pr * Vector3.up, pr * Vector3.right, joint.swing2Limit, size);
            Arc(swing1, anchor, pr * Vector3.forward, pr * Vector3.right, joint.swing1Limit, size);
            Slide(x, anchor, pr * Vector3.right, joint.linearLimit);
            Slide(y, anchor, pr * Vector3.up, joint.linearLimit);
            Slide(z, anchor, pr * Vector3.forward, joint.linearLimit);
        }

        static void Arc(AgesJointMotion motion, Vector3 at, Vector3 axis, Vector3 from, float limit, float size)
        {
            if (motion == AgesJointMotion.Locked) return;
            if (motion == AgesJointMotion.Free)
            {
                Handles.color = Shape;
                Handles.DrawWireDisc(at, axis, size * 0.7f);
                return;
            }
            var start = Quaternion.AngleAxis(-limit, axis) * from;
            Handles.color = Limit;
            Handles.DrawSolidArc(at, axis, start, limit * 2, size * 0.7f);
            Handles.color = Shape;
            Handles.DrawWireArc(at, axis, start, limit * 2, size * 0.7f);
        }

        static void Slide(AgesJointMotion motion, Vector3 at, Vector3 axis, float limit)
        {
            if (motion == AgesJointMotion.Locked) return;
            Handles.color = Selected;
            float length = motion == AgesJointMotion.Limited ? limit : 1000;
            Handles.DrawLine(at - axis * length, at + axis * length);
            if (motion != AgesJointMotion.Limited) return;
            Handles.DrawWireDisc(at - axis * length, axis, 0.05f);
            Handles.DrawWireDisc(at + axis * length, axis, 0.05f);
        }

        // ---- gizmo hooks ----------------------------------------------------------

        [DrawGizmo(GizmoType.Selected | GizmoType.InSelectionHierarchy | GizmoType.NonSelected)]
        static void Draw(AgesCollider collider, GizmoType type)
        {
            bool selected = (type & (GizmoType.Selected | GizmoType.InSelectionHierarchy)) != 0;
            if (selected || AllShapes) Collider(collider, selected);
        }

        [DrawGizmo(GizmoType.Selected | GizmoType.InSelectionHierarchy)]
        static void Draw(AgesBody body, GizmoType type)
        {
            if (!CentreOfMass) return;
            Vector3 com;
            if (body.TryGetInfo(out var info)) com = body.transform.position + body.transform.rotation * info.center_of_mass.ToUnity();
            else if (body.overrideCenterOfMass) com = body.transform.TransformPoint(body.centerOfMass);
            else return;
            float s = HandleUtility.GetHandleSize(com) * 0.12f;
            Handles.color = Color.white;
            Handles.DrawWireDisc(com, Camera.current.transform.forward, s);
            Handles.color = Selected;
            Handles.DrawLine(com - Vector3.right * s * 2, com + Vector3.right * s * 2);
            Handles.DrawLine(com - Vector3.up * s * 2, com + Vector3.up * s * 2);
            Handles.DrawLine(com - Vector3.forward * s * 2, com + Vector3.forward * s * 2);
        }

        [DrawGizmo(GizmoType.Selected | GizmoType.InSelectionHierarchy | GizmoType.NonSelected)]
        static void Draw(AgesJoint joint, GizmoType type)
        {
            bool selected = (type & (GizmoType.Selected | GizmoType.InSelectionHierarchy)) != 0;
            if (Joints && (selected || AllShapes)) Joint(joint, selected);
        }

        // ---- live overlays --------------------------------------------------------

        [InitializeOnLoadMethod]
        static void Hook() => SceneView.duringSceneGui += Live;

        static void Live(SceneView view)
        {
            if (Event.current.type != EventType.Repaint || !(Contacts || Islands)) return;
            foreach (var world in AgesPhysicsWorld.Worlds)
            {
                if (world == null || !world.IsBuilt) continue;
                if (Contacts)
                    foreach (var c in world.Contacts())
                    {
                        var p = c.position.ToUnity();
                        Handles.color = c.separation < -0.01f ? Color.red : Selected;
                        float s = HandleUtility.GetHandleSize(p) * 0.04f;
                        Handles.DotHandleCap(0, p, Quaternion.identity, s * 0.5f, EventType.Repaint);
                        Handles.DrawLine(p, p + c.normal.ToUnity() * s * 6);
                    }
                if (Islands)
                    foreach (var record in world.Records)
                    {
                        if (record.Body == null || !record.Body.TryGetState(out var state) || state.island == uint.MaxValue) continue;
                        bool asleep = (state.flags & AgesPhysH.AGES_PHYS_STATE_SLEEPING) != 0;
                        var colour = Color.HSVToRGB(state.island * 0.61803f % 1f, 0.75f, asleep ? 0.45f : 1f);
                        Handles.color = colour;
                        var p = state.transform.pos.ToUnity();
                        Handles.SphereHandleCap(0, p, Quaternion.identity, HandleUtility.GetHandleSize(p) * 0.15f, EventType.Repaint);
                    }
            }
        }
    }

    [Overlay(typeof(SceneView), "ages-physics-overlay", "AGES Physics", defaultDisplay = false)]
    sealed class PhysicsOverlay : Overlay
    {
        public override VisualElement CreatePanelContent()
        {
            var root = new VisualElement();
            root.Add(Toggle("All shapes", PhysicsDraw.AllShapes, v => PhysicsDraw.AllShapes = v));
            root.Add(Toggle("Center of mass", PhysicsDraw.CentreOfMass, v => PhysicsDraw.CentreOfMass = v));
            root.Add(Toggle("Joints", PhysicsDraw.Joints, v => PhysicsDraw.Joints = v));
            root.Add(Toggle("Contacts", PhysicsDraw.Contacts, v => PhysicsDraw.Contacts = v));
            root.Add(Toggle("Islands", PhysicsDraw.Islands, v => PhysicsDraw.Islands = v));
            return root;
        }

        static Toggle Toggle(string label, bool value, System.Action<bool> changed)
        {
            var toggle = new Toggle(label) { value = value };
            toggle.RegisterValueChangedCallback(e => changed(e.newValue));
            return toggle;
        }
    }

    /// <summary>Marks Hierarchy rows that live in the AGES physics world.</summary>
    static class PhysicsHierarchyBadge
    {
        [InitializeOnLoadMethod]
        static void Hook() => EditorApplication.hierarchyWindowItemByEntityIdOnGUI += Draw;

        static void Draw(EntityId id, Rect row)
        {
            var go = EditorUtility.EntityIdToObject(id) as GameObject;
            if (go == null) return;
            string text = null, tip = null;
            if (go.TryGetComponent<AgesBody>(out var body))
            {
                text = body.Type == AgesBodyType.Dynamic ? "AGES D" : body.Type == AgesBodyType.Kinematic ? "AGES K" : "AGES S";
                tip = $"AGES physics body ({body.Type}). Unity PhysX does not see it.";
            }
            else if (go.TryGetComponent<AgesCollider>(out _))
            {
                text = "AGES";
                tip = "AGES physics collider. Unity PhysX does not see it.";
            }
            else if (go.TryGetComponent<AgesPhysicsWorld>(out _))
            {
                text = "AGES world";
                tip = "The AGES physics world.";
            }
            if (text == null) return;
            var style = EditorStyles.miniLabel;
            var content = new GUIContent(text, tip);
            float width = style.CalcSize(content).x + 2;
            var old = GUI.contentColor;
            GUI.contentColor = EditorGUIUtility.isProSkin ? PhysicsDraw.Selected : new Color(0.6f, 0.35f, 0f);
            GUI.Label(new Rect(row.xMax - width, row.y, width, row.height), content, style);
            GUI.contentColor = old;
        }
    }
}
