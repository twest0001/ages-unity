// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.IMGUI.Controls;
using UnityEngine;

namespace Ages.Cloth.EditorTools
{
    /// <summary>Shape handles, capsule fitting to a skeleton and conversion of PhysX colliders.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // reusable IMGUI handles
    public static class ClothShapeTools
    {
        public struct CapsuleFit
        {
            /// <summary>Centre and axis in the bone's frame.</summary>
            public Vector3 center, axis;
            public float length, radius;
        }

        /// <summary>
        /// A capsule around the points (bone frame): its axis is the line to the child bone, or the
        /// longest side of their bounds, and the radius is the 90th percentile distance from it.
        /// </summary>
        public static bool TryFit(IReadOnlyList<Vector3> points, Vector3 axisHint, out CapsuleFit fit)
        {
            fit = default;
            if (points.Count < 4) return false;
            var bounds = new Bounds(points[0], Vector3.zero);
            foreach (var p in points) bounds.Encapsulate(p);
            var axis = axisHint;
            if (axis.sqrMagnitude < 1e-10f)
            {
                var size = bounds.size;
                axis = size.x >= size.y && size.x >= size.z ? Vector3.right : size.y >= size.z ? Vector3.up : Vector3.forward;
            }
            axis.Normalize();
            var origin = bounds.center;
            float low = float.MaxValue, high = float.MinValue;
            var radii = new List<float>(points.Count);
            foreach (var p in points)
            {
                var d = p - origin;
                float along = Vector3.Dot(d, axis);
                low = Mathf.Min(low, along);
                high = Mathf.Max(high, along);
                radii.Add((d - axis * along).magnitude);
            }
            radii.Sort();
            fit.radius = Mathf.Max(0.001f, radii[(int)((radii.Count - 1) * 0.9f)]);
            fit.axis = axis;
            fit.center = origin + axis * ((low + high) * 0.5f);
            fit.length = Mathf.Max(0, high - low - 2 * fit.radius);
            return true;
        }

        /// <summary>
        /// Adds a capsule shape to every bone that moves enough of the mesh. Each vertex counts for
        /// its strongest bone. Returns the shapes made or updated.
        /// </summary>
        public static List<AgesClothShape> FitCapsules(SkinnedMeshRenderer body, int minVertices = 16)
        {
            var result = new List<AgesClothShape>();
            var mesh = body ? body.sharedMesh : null;
            if (!mesh) return result;
            var bones = body.bones;
            var bind = mesh.bindposes;
            var vertices = mesh.vertices;
            var counts = mesh.GetBonesPerVertex();
            var weights = mesh.GetAllBoneWeights();
            if (counts.Length != vertices.Length) return result;

            var perBone = new List<Vector3>[bones.Length];
            int at = 0;
            for (int v = 0; v < vertices.Length; v++)
            {
                // Weights come largest first.
                if (counts[v] > 0)
                {
                    int b = weights[at].boneIndex;
                    if (b >= 0 && b < bones.Length && b < bind.Length && bones[b])
                        (perBone[b] ?? (perBone[b] = new List<Vector3>())).Add(bind[b].MultiplyPoint3x4(vertices[v]));
                }
                at += counts[v];
            }

            using (AgesUndo.Group("Fit cloth capsules"))
                for (int b = 0; b < bones.Length; b++)
                {
                    if (perBone[b] == null || perBone[b].Count < minVertices) continue;
                    var bone = bones[b];
                    var hint = Vector3.zero;
                    foreach (Transform child in bone)
                        if (System.Array.IndexOf(bones, child) >= 0)
                        {
                            hint = child.localPosition;
                            break;
                        }
                    if (!TryFit(perBone[b], hint, out var fit)) continue;
                    var shape = bone.GetComponent<AgesClothShape>();
                    if (!shape) shape = Undo.AddComponent<AgesClothShape>(bone.gameObject);
                    else Undo.RecordObject(shape, "Fit cloth capsules");
                    shape.type = ClothShapeType.Capsule;
                    shape.center = fit.center;
                    shape.rotation = Quaternion.FromToRotation(Vector3.up, fit.axis).eulerAngles;
                    shape.length = fit.length;
                    shape.radius = fit.radius;
                    shape.MarkChanged();
                    result.Add(shape);
                }
            return result;
        }

        /// <summary>Copies every sphere, capsule, box and convex mesh collider under a root into shapes.</summary>
        public static List<AgesClothShape> FromColliders(Transform root)
        {
            var result = new List<AgesClothShape>();
            if (!root) return result;
            using (AgesUndo.Group("Cloth shapes from colliders"))
                foreach (var collider in root.GetComponentsInChildren<Collider>())
                {
                    if (collider.isTrigger || collider is MeshCollider m && !m.convex) continue;
                    if (!(collider is SphereCollider || collider is CapsuleCollider || collider is BoxCollider || collider is MeshCollider))
                        continue;
                    // One shape per transform.
                    if (collider.GetComponent<AgesClothShape>()) continue;
                    var shape = Undo.AddComponent<AgesClothShape>(collider.gameObject);
                    if (shape.CopyFrom(collider)) result.Add(shape);
                    else Undo.DestroyObjectImmediate(shape);
                }
            return result;
        }

        [MenuItem("CONTEXT/SkinnedMeshRenderer/AGES/Fit Cloth Capsule Shapes To Bones")]
        static void FitMenu(MenuCommand command) => FitCapsules((SkinnedMeshRenderer)command.context);

        [MenuItem("CONTEXT/Transform/AGES/Cloth Shapes From PhysX Colliders")]
        static void CollidersMenu(MenuCommand command) => FromColliders((Transform)command.context);

        static readonly SphereBoundsHandle s_Sphere = new SphereBoundsHandle();
        static readonly CapsuleBoundsHandle s_Capsule = new CapsuleBoundsHandle();
        static readonly BoxBoundsHandle s_Box = new BoxBoundsHandle();

        /// <summary>SceneView size handles of one shape.</summary>
        public static void Handles(AgesClothShape shape)
        {
            if (!shape || shape.type == ClothShapeType.Convex) return;
            var matrix = shape.transform.localToWorldMatrix * Matrix4x4.TRS(shape.center, shape.LocalRotation, Vector3.one);
            using (new UnityEditor.Handles.DrawingScope(new Color(0.35f, 0.8f, 1f), matrix))
            {
                EditorGUI.BeginChangeCheck();
                float radius = shape.radius, end = shape.endRadius, length = shape.length;
                var half = shape.halfExtents;
                switch (shape.type)
                {
                    case ClothShapeType.Sphere:
                        s_Sphere.center = Vector3.zero;
                        s_Sphere.radius = radius;
                        s_Sphere.DrawHandle();
                        radius = s_Sphere.radius;
                        break;
                    case ClothShapeType.Capsule:
                        s_Capsule.center = Vector3.zero;
                        s_Capsule.radius = radius;
                        s_Capsule.height = length + 2 * radius;
                        s_Capsule.DrawHandle();
                        radius = s_Capsule.radius;
                        length = Mathf.Max(0, s_Capsule.height - 2 * radius);
                        break;
                    case ClothShapeType.TaperedCapsule:
                    {
                        var a = Vector3.down * (length * 0.5f);
                        var b = Vector3.up * (length * 0.5f);
                        radius = UnityEditor.Handles.RadiusHandle(Quaternion.identity, a, radius);
                        end = UnityEditor.Handles.RadiusHandle(Quaternion.identity, b, end);
                        break;
                    }
                    case ClothShapeType.Box:
                        s_Box.center = Vector3.zero;
                        s_Box.size = half * 2;
                        s_Box.DrawHandle();
                        half = s_Box.size * 0.5f;
                        break;
                }
                if (!EditorGUI.EndChangeCheck()) return;
                Undo.RecordObject(shape, "Resize cloth shape");
                shape.radius = Mathf.Max(0.001f, radius);
                shape.endRadius = Mathf.Max(0.001f, end);
                shape.length = length;
                shape.halfExtents = half;
                shape.MarkChanged();
                EditorUtility.SetDirty(shape);
            }
        }
    }
}
