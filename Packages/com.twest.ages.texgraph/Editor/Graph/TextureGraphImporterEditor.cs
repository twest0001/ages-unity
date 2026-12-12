// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Texgraph.Editor
{
    /// <summary>The importer's inspector: bake setting, outputs, problems with fixes, and Open.</summary>
    [CustomEditor(typeof(TextureGraphImporter))]
    internal sealed class TextureGraphImporterEditor : ScriptedImporterEditor
    {
        public override VisualElement CreateInspectorGUI()
        {
            var root = new VisualElement();
            AgesStyles.Apply(root);
            root.AddToClassList("ages-root");

            var bake = new PropertyField(serializedObject.FindProperty(nameof(TextureGraphImporter.bakeOutputs)));
            root.Add(bake);

            var path = ((AssetImporter)target).assetPath;
            root.Add(new Button(() => AssetDatabase.OpenAsset(AssetDatabase.LoadMainAssetAtPath(path))) { text = "Open in the graph editor" });

            var issues = new VisualElement();
            root.Add(issues);
            Refresh(issues, path);
            root.Add(new Button(() => Refresh(issues, path)) { text = "Check again" });

            root.Add(new IMGUIContainer(ApplyRevertGUI));
            return root;
        }

        static void Refresh(VisualElement issues, string path)
        {
            issues.Clear();
            var asset = AssetDatabase.LoadAssetAtPath<TextureGraphAsset>(path);
            if (asset == null)
            {
                issues.Add(new HelpBox("The graph did not import. Open it and fix the errors shown on its nodes, or see the Console.", HelpBoxMessageType.Error));
                return;
            }
            bool stale;
            try { stale = !OpNodeGenerator.IsCurrent(); }
            catch (System.Exception e)
            {
                issues.Add(new HelpBox("The texture graph library is not available: " + e.Message, HelpBoxMessageType.Error));
                return;
            }
            if (stale)
            {
                issues.Add(new HelpBox("The node classes do not match the library, so some nodes may be missing ports.", HelpBoxMessageType.Warning));
                issues.Add(new Button(() =>
                {
                    OpNodeGenerator.Write();
                    Refresh(issues, path);
                }) { text = "Fix: regenerate node classes" });
            }
            foreach (var message in TextureGraphValidateAll.Diagnose(asset))
                issues.Add(new HelpBox(message, HelpBoxMessageType.Error));
            var outputs = new List<string>();
            foreach (var o in asset.outputs) outputs.Add(o.name);
            issues.Add(new HelpBox(outputs.Count == 0
                ? "This graph has no outputs. Add a Texture Output node and connect it."
                : $"{asset.nodes.Count} node(s). Outputs: {string.Join(", ", outputs)}.",
                outputs.Count == 0 ? HelpBoxMessageType.Warning : HelpBoxMessageType.Info));
        }
    }
}
