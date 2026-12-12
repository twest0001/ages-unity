// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Destruct.Editor
{
    /// <summary>A destructible object built from a fractured collection.</summary>
    [CustomEditor(typeof(AgesDestructible)), CanEditMultipleObjects]
    public sealed class AgesDestructibleInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var d = (AgesDestructible)target;
            if (!d.collection) yield return AgesIssue.Error("No collection assigned: choose a Destruct Collection asset.", d).WithAssignOrCreateAsset<DestructCollectionAsset>(d, "collection");
            else if (!d.collection.IsBuilt) yield return AgesIssue.Error("The collection is not built: press Fracture on the collection.", d).At("collection")
                .WithFix("Fracture the collection", () => CollectionBuilder.Build(d.collection));
        }
    }

    /// <summary>The destruction world that steps every destructible; one per scene.</summary>
    [CustomEditor(typeof(AgesDestructionWorld)), CanEditMultipleObjects]
    public sealed class AgesDestructionWorldInspector : AgesInspector { }
}
