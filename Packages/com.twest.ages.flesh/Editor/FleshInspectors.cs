// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Flesh.Editor
{
    [CustomEditor(typeof(FleshAsset))]
    sealed class FleshAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var asset = (FleshAsset)target;
            var summary = new Label();
            summary.AddToClassList("ages-muted");
            void Refresh() => summary.text = $"{asset.VertexCount} vertices, {asset.TetCount} tetrahedra, " +
                (asset.IsCooked ? $"cooked ({(asset.Cooked.Length + asset.Binding.Length) / 1024} KiB)" : "not cooked");
            Refresh();
            body.Add(summary);
            body.Add(new Button(() =>
            {
                FleshAssetEditing.Cook(asset);
                Refresh();
                Revalidate();
            }) { text = "Cook", tooltip = "Rebuild the native blobs from the data below" });
            AddFields(body, "positions", "tets", "kinematic", "weights", "stiffnessMap", "bindPoses");
        }

        protected override IEnumerable<AgesIssue> Validate(Object o) => FleshAssetEditing.Issues((FleshAsset)o);
    }

    static class FleshAssetEditing
    {
        public static void Cook(FleshAsset asset)
        {
            AgesUndo.Record(asset, "Cook flesh asset");
            asset.Cook();
            AgesUndo.Changed(asset);
        }

        public static IEnumerable<AgesIssue> Issues(FleshAsset a)
        {
            if (a.TetCount == 0)
                yield return AgesIssue.Error("No tet mesh. Build one with Window > AGES > Flesh > Flesh Builder.", a);
            else if (!a.IsCooked)
                yield return AgesIssue.Error(string.IsNullOrEmpty(a.CookError) ? "Not cooked: press Cook on the flesh asset." : a.CookError, a)
                    .WithFix("Cook", () => Cook(a));
            bool driven = false;
            foreach (float k in a.kinematic) driven |= k >= 1;
            if (a.TetCount > 0 && !driven && a.attachments.Count == 0)
                yield return AgesIssue.Warning("Nothing ties the body to the bones: no kinematic vertex and no attachment. Add an attachment, or mark vertices as kinematic in the Flesh Builder.", a);
        }
    }

    [CustomEditor(typeof(FleshBody))]
    [CanEditMultipleObjects]
    sealed class FleshBodyInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object o)
        {
            var body = (FleshBody)o;
            if (!body.asset) yield return AgesIssue.Error("Assign a flesh asset: build one with Window > AGES > Flesh > Flesh Builder.", body).WithAssignOrCreateAsset<FleshAsset>(body, "asset");
            else
                foreach (var issue in FleshAssetEditing.Issues(body.asset))
                    yield return issue;
            if (body.Error != null) yield return AgesIssue.Error(body.Error, body);
        }
    }
}
