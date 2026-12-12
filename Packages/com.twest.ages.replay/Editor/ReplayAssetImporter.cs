// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Replay.Editor
{
    /// <summary>Imports a .agrp replay as a ReplayAsset. Without the native library the asset keeps the bytes and says so.</summary>
    [ScriptedImporter(1, "agrp")]
    public sealed class ReplayAssetImporter : ScriptedImporter
    {
        public override void OnImportAsset(AssetImportContext ctx)
        {
            var data = File.ReadAllBytes(ctx.assetPath);
            ReplayDescription description = null;
            string error = null;
            try
            {
                if (!ReplayEditorCommon.SupportedPlatform) error = "The native replay library runs on Linux and Windows only.";
                else if (!ReplaySystem.TryOpen(out var why)) error = "Native library missing: " + why;
                else description = ReplayFile.Describe(data);
            }
            catch (Exception e)
            {
                error = e.Message;
            }
            var asset = ScriptableObject.CreateInstance<ReplayAsset>();
            asset.Initialize(data, description, error);
            ctx.AddObjectToAsset("replay", asset);
            ctx.SetMainObject(asset);
        }
    }

    [CustomEditor(typeof(ReplayAsset))]
    [CanEditMultipleObjects]
    public sealed class ReplayAssetInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            var asset = (ReplayAsset)target;
            if (targets.Length > 1)
            {
                body.Add(new Label($"{targets.Length} replays selected"));
                return;
            }
            string path = AssetDatabase.GetAssetPath(asset);

            var buttons = new VisualElement();
            buttons.AddToClassList("ages-row");
            buttons.AddToClassList("ages-wrap");
            buttons.Add(new Button(() => ReplayPlayModeLauncher.Play(path)) { text = "Play in Play Mode" });
            buttons.Add(new Button(() => ReplayBrowserWindow.Open(path)) { text = "Open in browser" });
            buttons.Add(new Button(() => EditorUtility.RevealInFinder(path)) { text = "Reveal" });
            body.Add(buttons);

            var d = asset.Description;
            if (d == null || d.classes == null || !string.IsNullOrEmpty(asset.Error))
            {
                body.Add(new HelpBox(string.IsNullOrEmpty(asset.Error) ? "No description." : asset.Error, HelpBoxMessageType.Warning));
                if (d == null || d.classes == null) return;
            }

            var timeline = new TimelineStrip { Interactive = false };
            ReplayEditorCommon.FillTimeline(timeline, d);
            body.Add(timeline);

            var info = new AgesSection("Replay", "replay-asset-info");
            var stats = new StatsPanel();
            foreach (var (key, value) in ReplayEditorCommon.Facts(d)) stats.Set(key, value);
            info.Add(stats);
            body.Add(info);

            var classes = new AgesSection($"Classes ({d.classes.Length})", "replay-asset-classes");
            var classList = new VisualElement();
            ReplayEditorCommon.FillClasses(classList, d);
            classes.Add(classList);
            body.Add(classes);

            var markers = new AgesSection($"Markers ({d.markers.Length})", "replay-asset-markers");
            var markerList = new VisualElement();
            ReplayEditorCommon.FillMarkers(markerList, d, t => timeline.Time = t);
            markers.Add(markerList);
            body.Add(markers);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (ReplayAsset)target;
            var d = asset.Description;
            if (!string.IsNullOrEmpty(asset.Error)) yield return AgesIssue.Error(asset.Error, asset);
            if (d != null && d.classes != null && !d.finalized)
                yield return AgesIssue.Warning("The file was not finalized (the recording stopped without closing it).", asset)
                    .WithFix("Recover", () => ReplayFileActions.Recover(AssetDatabase.GetAssetPath(asset)));
            var catalog = ReplayEditorCommon.FindCatalog();
            if (d == null || d.classes == null) yield break;
            var missing = d.classes.Where(c => catalog == null || catalog.Find(c.classKey, c.name) == null).Select(c => c.name).ToList();
            if (missing.Count == 0) yield break;
            var issue = AgesIssue.Warning($"No proxy for {string.Join(", ", missing)}: shown as capsules.", catalog != null ? (Object)catalog : asset);
            if (catalog != null)
                issue.WithFix("Generate proxies", () => ReplayProxyGenerator.Generate(catalog));
            yield return issue;
        }
    }

    /// <summary>File operations shared by the inspector and the browser.</summary>
    public static class ReplayFileActions
    {
        /// <summary>Writes "&lt;name&gt;-recovered.agrp" next to a truncated file and returns its path.</summary>
        public static string Recover(string path)
        {
            var recovered = ReplayFile.Recover(File.ReadAllBytes(path));
            string target = Unique(path, "-recovered");
            File.WriteAllBytes(target, recovered);
            ImportIfAsset(target);
            return target;
        }

        public static string Unique(string path, string suffix)
        {
            string dir = Path.GetDirectoryName(path) ?? "";
            string stem = Path.GetFileNameWithoutExtension(path) + suffix;
            string target = Path.Combine(dir, stem + ReplayFile.Extension);
            for (int i = 2; File.Exists(target); i++) target = Path.Combine(dir, $"{stem}-{i}{ReplayFile.Extension}");
            return target;
        }

        public static void ImportIfAsset(string path)
        {
            string full = Path.GetFullPath(path).Replace('\\', '/');
            string root = Path.GetFullPath(Application.dataPath).Replace('\\', '/');
            if (full.StartsWith(root + "/")) AssetDatabase.ImportAsset("Assets" + full.Substring(root.Length));
        }
    }
}
