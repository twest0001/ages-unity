// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Stream.Editor
{
    /// <summary>What the last split did with an object of a source scene (from the split manifests).</summary>
    internal static class SplitInfo
    {
        public static SplitManifest ForScene(string scenePath, out string manifestPath)
        {
            manifestPath = null;
            string guid = AssetDatabase.AssetPathToGUID(scenePath);
            if (string.IsNullOrEmpty(guid)) return null;
            foreach (string id in AssetDatabase.FindAssets("_split t:TextAsset"))
            {
                string path = AssetDatabase.GUIDToAssetPath(id);
                if (!path.EndsWith("_split.json")) continue;
                var manifest = SplitManifest.Load(path);
                if (manifest.source != guid) continue;
                manifestPath = path;
                return manifest;
            }
            return null;
        }

        /// <summary>A line like "Cell 3f09…, grid Main, level 0" with a button that opens the cell.</summary>
        public static VisualElement CellRow(GameObject go)
        {
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.AddToClassList("ages-wrap");
            var label = new Label();
            label.AddToClassList("ages-muted");
            label.AddToClassList("ages-grow");
            row.Add(label);

            if (go == null || EditorUtility.IsPersistent(go) || string.IsNullOrEmpty(go.scene.path))
            {
                label.text = "Cell: shown for objects in a saved source scene.";
                return row;
            }
            var manifest = ForScene(go.scene.path, out string manifestPath);
            string unitPath = ScenePaths.Of(go);
            // The unit is the object itself, or the closest ancestor that was one.
            var unit = manifest?.units.Where(u => unitPath == u.path || unitPath.StartsWith(u.path + "/"))
                .OrderByDescending(u => u.path.Length).Select(u => (SplitManifest.UnitCell?)u).FirstOrDefault();
            if (unit == null)
            {
                label.text = "Cell: not split yet.";
                return row;
            }
            if (unit.Value.cell.Length == 0)
            {
                label.text = "Last split: stays in the persistent scene (always loaded).";
                return row;
            }
            var layout = AssetDatabase.LoadAssetAtPath<StreamingLayout>(manifestPath.Replace("_split.json", "_Layout.asset"));
            var cell = layout != null ? layout.cells.FirstOrDefault(c => c.key.ToString("x16") == unit.Value.cell) : null;
            if (cell == null)
            {
                label.text = $"Last split: cell {unit.Value.cell}.";
                return row;
            }
            string grid = cell.grid < layout.grids.Count ? layout.grids[cell.grid].name : cell.grid.ToString();
            label.text = $"Last split: cell {unit.Value.cell}, grid {grid}, level {cell.level}.";
            row.Add(new Button(() => EditorGUIUtility.PingObject(AssetDatabase.LoadAssetAtPath<SceneAsset>(cell.scenePath))) { text = "Show cell" });
            return row;
        }
    }
}
