// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using UnityEditor;
using UnityEngine;

namespace Ages.PhysAnim.EditorTools
{
    /// <summary>Draws a selected ragdoll's body shapes on its bones.</summary>
    internal static class RagdollGizmos
    {
        static readonly Color Simulated = new Color(1f, 0.631f, 0.149f, 0.8f);
        static readonly Color Kinematic = new Color(0.4f, 0.85f, 1f, 0.8f);

        [DrawGizmo(GizmoType.Selected | GizmoType.InSelectionHierarchy)]
        static void Draw(AgesRagdoll ragdoll, GizmoType type)
        {
            var asset = ragdoll.asset;
            if (asset == null || asset.skeleton == null) return;
            var bones = asset.skeleton.Bind(ragdoll.Root);
            float scale = Mathf.Abs(ragdoll.Root.lossyScale.x);
            var before = Gizmos.matrix;
            foreach (var body in asset.bodies)
            {
                int bone = asset.skeleton.FindBone(body.bone);
                if (bone < 0 || bones[bone] == null) continue;
                bones[bone].GetPositionAndRotation(out var position, out var rotation);
                Gizmos.color = body.kinematic ? Kinematic : Simulated;
                foreach (var shape in body.shapes)
                {
                    // Shapes are in model units in the bone's axes; the character's scale applies.
                    Gizmos.matrix = Matrix4x4.TRS(position + rotation * (shape.center * scale),
                                                  rotation * Quaternion.Euler(shape.rotation), Vector3.one * scale);
                    Shape(shape);
                }
            }
            Gizmos.matrix = before;
        }

        static void Shape(RagdollShape shape)
        {
            switch (shape.kind)
            {
                case RagdollShapeKind.Sphere:
                    Gizmos.DrawWireSphere(Vector3.zero, shape.radius);
                    break;
                case RagdollShapeKind.Box:
                    Gizmos.DrawWireCube(Vector3.zero, shape.halfExtents * 2f);
                    break;
                default:
                    var end = new Vector3(0f, shape.halfHeight, 0f);
                    Gizmos.DrawWireSphere(end, shape.radius);
                    Gizmos.DrawWireSphere(-end, shape.radius);
                    for (int i = 0; i < 4; i++)
                    {
                        var side = Quaternion.Euler(0f, 90f * i, 0f) * new Vector3(shape.radius, 0f, 0f);
                        Gizmos.DrawLine(side + end, side - end);
                    }
                    break;
            }
        }
    }
}
