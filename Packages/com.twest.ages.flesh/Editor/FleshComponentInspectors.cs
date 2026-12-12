// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Flesh.Editor
{
    /// <summary>A collision shape for flesh bodies; shows only the fields of the chosen shape, and draws it.</summary>
    [CustomEditor(typeof(FleshCollider)), CanEditMultipleObjects]
    public sealed class FleshColliderInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(Field("type"));
            body.Add(Field("center"));
            var radius = Field("radius");
            var height = Field("height");
            var size = Field("size");
            body.Add(radius);
            body.Add(height);
            body.Add(size);
            void Refresh()
            {
                var t = ((FleshCollider)target).type;
                radius.style.display = t == FleshColliderType.Box ? DisplayStyle.None : DisplayStyle.Flex;
                height.style.display = t == FleshColliderType.Capsule ? DisplayStyle.Flex : DisplayStyle.None;
                size.style.display = t == FleshColliderType.Box ? DisplayStyle.Flex : DisplayStyle.None;
            }
            Refresh();
            body.TrackSerializedObjectValue(serializedObject, _ => Refresh());
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var c = (FleshCollider)target;
            if (c.type != FleshColliderType.Box && c.type != FleshColliderType.Plane && c.radius <= 0f)
                yield return AgesIssue.Error("Radius must be above zero.", c).At("radius")
                    .WithFix("Set 0.1 m", () => AgesUndo.Modify(c, "Set collider radius", () => c.radius = 0.1f));
            if (c.type == FleshColliderType.Box && (c.size.x <= 0f || c.size.y <= 0f || c.size.z <= 0f))
                yield return AgesIssue.Error("Every box size component must be above zero.", c).At("size")
                    .WithFix("Set the box to 0.2 m", () => AgesUndo.Modify(c, "Set box size", () => c.size = new Vector3(0.2f, 0.2f, 0.2f)));
        }

        void OnSceneGUI()
        {
            var c = target as FleshCollider;
            if (!c) return;
            Handles.color = new Color(1f, 0.45f, 0.4f, 0.9f);
            using (new Handles.DrawingScope(c.transform.localToWorldMatrix))
            {
                switch (c.type)
                {
                    case FleshColliderType.Sphere: Handles.DrawWireDisc(c.center, Vector3.up, c.radius); Handles.DrawWireDisc(c.center, Vector3.right, c.radius); break;
                    case FleshColliderType.Capsule:
                        c.Segment(out var a, out var b);
                        Handles.DrawWireDisc(a, Vector3.up, c.radius); Handles.DrawWireDisc(b, Vector3.up, c.radius);
                        Handles.DrawLine(a + Vector3.right * c.radius, b + Vector3.right * c.radius);
                        Handles.DrawLine(a - Vector3.right * c.radius, b - Vector3.right * c.radius);
                        break;
                    case FleshColliderType.Box: Handles.DrawWireCube(c.center, c.size); break;
                    default: Handles.DrawLine(c.center - Vector3.right, c.center + Vector3.right); break;
                }
            }
        }
    }

    /// <summary>The play-mode driver that steps every flesh body; made on first use and hidden, so this is a status view.</summary>
    [CustomEditor(typeof(FleshWorld))]
    public sealed class FleshWorldInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            body.Add(new Label("Steps all flesh bodies after animation, in LateUpdate. It is created on demand and has no settings."));
            body[0].AddToClassList("ages-muted");
        }
    }
}
