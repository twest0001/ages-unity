// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Credits.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Inspector for <see cref="AgesAssetInfo"/>: the facts, and a warning when the licence record is missing.</summary>
    [CustomEditor(typeof(AgesAssetInfo))]
    [CanEditMultipleObjects]
    public sealed class AssetInfoEditor : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            var info = (AgesAssetInfo)target;
            if (targets.Length != 1 || string.IsNullOrEmpty(PrefabPath(info))) return;
            var section = new AgesSection("Scale", "Ages.AssetFetch.Scale");
            string note = string.IsNullOrEmpty(info.scaleNote) ? "No scale note was saved. Set up the asset again to get one." : info.scaleNote;
            var why = new Label(info.fileSizeMeters.sqrMagnitude > 0f ? $"File size {Fmt(info.fileSizeMeters)} m, now {Fmt(info.sizeMeters)} m (scale ×{info.importScale:0.####}). {note}" : note);
            why.style.whiteSpace = WhiteSpace.Normal;
            section.Add(why);
            var row = new VisualElement();
            row.style.flexDirection = FlexDirection.Row;
            row.style.flexWrap = Wrap.Wrap;
            foreach (var (label, k, tip) in new[] { ("×100", 100f, "Make it 100 times larger."), ("×10", 10f, "Make it 10 times larger."), ("÷10", 0.1f, "Make it 10 times smaller."), ("÷100", 0.01f, "Make it 100 times smaller.") })
            {
                var b = new Button(() => Apply(info, Mathf.Max(info.sizeMeters.x, info.sizeMeters.y, info.sizeMeters.z) * k)) { text = label, tooltip = tip };
                row.Add(b);
            }
            row.Add(new Button(() => Apply(info, 0f)) { text = "Automatic", tooltip = "Work the scale out again from the unit hints and the plausible size for this kind of thing." });
            section.Add(row);
            // An explicit size wins over every check: for things whose name or category suggests another size (a 3.9 m street lamp).
            var sizeRow = new VisualElement();
            sizeRow.style.flexDirection = FlexDirection.Row;
            var size = new FloatField("Largest side (m)")
            {
                value = info.statedSizeMeters > 0f ? info.statedSizeMeters : Mathf.Max(info.sizeMeters.x, info.sizeMeters.y, info.sizeMeters.z),
                tooltip = "The real size of the asset's largest side. Set makes the asset up again at exactly this size.",
            };
            size.style.flexGrow = 1f;
            sizeRow.Add(size);
            sizeRow.Add(new Button(() => { if (size.value > 0f) Apply(info, size.value); }) { text = "Set", tooltip = "Set the asset up again with this largest side." });
            section.Add(sizeRow);
            body.Add(section);
        }

        static string Fmt(Vector3 v) => $"{v.x:0.##} × {v.y:0.##} × {v.z:0.##}";

        static string PrefabPath(AgesAssetInfo info)
        {
            string path = AssetDatabase.GetAssetPath(info);
            if (string.IsNullOrEmpty(path)) path = AssetDatabase.GetAssetPath(PrefabUtility.GetCorrespondingObjectFromOriginalSource(info.gameObject));
            return path != null && path.EndsWith(".prefab") ? path : "";
        }

        static void Apply(AgesAssetInfo info, float largestSide)
        {
            string path = PrefabPath(info);
            if (path.Length == 0) return;
            var res = AssetAutoSetup.Rescale(path, info, largestSide);
            if (!res.Ok) Debug.LogWarning("Asset Fetch: the scale could not be changed. " + res.Error);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var info = (AgesAssetInfo)target;
            if (string.IsNullOrEmpty(info.licenceRecordId))
                yield return AgesIssue.Info("No license record is linked. Window > AGES > Credits > Licenses lists every record.", info);
            else if (LicenceStore.Load().Find(info.licenceRecordId) == null)
                yield return AgesIssue.Warning("The linked license record no longer exists.", info);
        }
    }
}
