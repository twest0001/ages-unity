// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Gi.Editor
{
    /// <summary>Draws the capture boxes of a selected object's baked card set.</summary>
    static class AgesGiGizmos
    {
        static readonly Color CardColor = new Color(0.35f, 0.8f, 1f, 0.8f);

        [DrawGizmo(GizmoType.Selected)]
        static void Cards(AgesGIObject obj, GizmoType type)
        {
            if (obj.cardSet == null) return;
            Matrix4x4 matrix = Gizmos.matrix;
            Color color = Gizmos.color;
            Gizmos.matrix = obj.transform.localToWorldMatrix; // card records are in mesh space
            Gizmos.color = CardColor;
            foreach (var card in obj.cardSet.Cards())
                Gizmos.DrawWireCube(new Vector3(card.center.x, card.center.y, card.center.z),
                                    new Vector3(card.extent.x, card.extent.y, card.extent.z) * 2);
            Gizmos.matrix = matrix;
            Gizmos.color = color;
        }
    }
}
