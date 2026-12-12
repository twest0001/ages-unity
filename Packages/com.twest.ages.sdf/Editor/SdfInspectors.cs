// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Sdf.Editor
{
    [CustomEditor(typeof(SdfMeshAsset))]
    [CanEditMultipleObjects]
    sealed class SdfMeshAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.Add(new Button(() =>
            {
                foreach (var t in targets) SdfBaker.Enqueue((SdfMeshAsset)t);
            }) { text = "Bake" });

            var info = new Label();
            info.AddToClassList("ages-muted");
            info.style.whiteSpace = WhiteSpace.Normal;
            body.Add(info);
            void Show()
            {
                var asset = target as SdfMeshAsset;
                if (asset == null || !asset.HasData) { info.text = "Not baked."; return; }
                var text = $"Bounds {asset.Bounds.size} m, {asset.Blob.Length / 1024.0:F0} KiB";
                for (int mip = 0; mip < AgesSdfH.AGES_SDF_NUM_MIPS; ++mip)
                    text += $"\nMip {mip}: {asset.MipDimensions(mip)} bricks, {asset.MipBrickBytes(mip) / 1024.0:F0} KiB stored";
                info.text = text;
            }
            Show();
            body.schedule.Execute(Show).Every(500);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (SdfMeshAsset)target;
            if (asset.SourceMesh == null)
                yield return AgesIssue.Error("No source mesh: drag the mesh to bake into Source Mesh.", asset).At("sourceMesh");
            else if (SdfBaker.IsStale(asset))
                yield return AgesIssue.Warning(asset.HasData ? "The bake is out of date." : "Not baked.", asset)
                    .WithFix("Bake", () => SdfBaker.Enqueue(asset));
        }
    }

    [CustomEditor(typeof(SdfOccluder))]
    [CanEditMultipleObjects]
    sealed class SdfOccluderInspector : AgesInspector
    {
        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var o = (SdfOccluder)target;
            if (o.Asset == null)
            {
                var mesh = o.GetComponent<MeshFilter>() != null ? o.GetComponent<MeshFilter>().sharedMesh : null;
                var issue = AgesIssue.Error("No distance field asset.", o).At("asset");
                if (mesh != null) issue.WithFix("Create and bake", () => AgesFixes.Assign(o, "asset", SdfMenus.AssetFor(mesh)));
                yield return issue;
            }
            else if (!o.Asset.HasData)
                yield return AgesIssue.Error("The asset is not baked.", o).WithFix("Bake", () => SdfBaker.Enqueue(o.Asset));
            var s = o.transform.lossyScale;
            if (Mathf.Abs(s.x * s.y * s.z) < 1e-12f)
                yield return AgesIssue.Warning("Zero scale: this occluder is ignored.", o)
                .WithFix("Reset the scale to 1", () => { Undo.RecordObject(o.transform, "Reset scale"); o.transform.localScale = Vector3.one; });
            if (Object.FindAnyObjectByType<SdfWorld>() == null)
                yield return AgesIssue.Warning("No Distance Field World in the scene.", o)
                    .WithFix("Create", () => EditorApplication.ExecuteMenuItem(SdfMenus.WorldMenu));
        }
    }
}
