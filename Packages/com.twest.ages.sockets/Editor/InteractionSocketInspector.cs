// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Sockets.Editor
{
    /// <summary>Inspector of an interaction socket: type with suggestions, size, capacity, accepted items.</summary>
    [CustomEditor(typeof(InteractionSocket)), CanEditMultipleObjects]
    public sealed class InteractionSocketInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var type = Field("socketType");
            body.Add(type);
            var suggest = new DropdownField("Known types", SocketTypes.Known(), 0);
            suggest.tooltip = "Pick a type used by other sockets or announced by a package.";
            suggest.RegisterValueChangedCallback(e =>
            {
                foreach (var t in targets) AgesUndo.Modify(t, "Set socket type", () => ((InteractionSocket)t).socketType = e.newValue);
                serializedObject.Update();
            });
            body.Add(suggest);
            body.Add(Field("displayName"));
            body.Add(Field("size"));
            body.Add(Field("capacity"));
            body.Add(Field("acceptedItemTags"));
            body.Add(Field("snapItems"));
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var s = (InteractionSocket)target;
            if (string.IsNullOrWhiteSpace(s.socketType))
                yield return AgesIssue.Error("The socket has no type, so no item can find it.", s).At("socketType")
                    .WithFix("Set type to generic", () => AgesUndo.Modify(s, "Set socket type", () => s.socketType = "generic"));
            if (s.size.x <= 0f || s.size.y <= 0f)
                yield return AgesIssue.Warning("The socket size is zero.", s).At("size")
                    .WithFix("Set size to 0.5 m", () => AgesUndo.Modify(s, "Set socket size", () => s.size = new Vector2(0.5f, 0.5f)));
            if (s.transform.lossyScale.x * s.transform.lossyScale.y * s.transform.lossyScale.z < 0f)
                yield return AgesIssue.Warning("The object is mirrored, so the socket's outward direction is flipped.", s);
        }
    }
}
