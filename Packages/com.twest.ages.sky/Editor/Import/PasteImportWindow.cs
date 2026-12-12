// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sky.Components;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Sky.Editor
{
    // The generated structs of the same names live in Ages.Sky: these are the components.
    using AgesSkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;

    /// <summary>Applies pasted component settings to the scene's sky.</summary>
    [AgesCapture(620, 520, Name = "sky-paste-import")]
    public sealed class PasteImportWindow : AgesWindow
    {
        protected override string SystemName => SkySystem.Name;
        protected override string SystemPackage => SkySystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.sky/Documentation~/index.md#paste-component-text";

        [MenuItem("Tools/AGES/Sky/Paste component text…")]
        void OnEnable() => titleContent = new GUIContent("Paste component text");

        [AgesTool(SkySystem.Package, "Paste component text…", Description = "Read sky settings copied as Key=Value lines", Order = 5)]
        public static PasteImportWindow ShowWindow()
        {
            var w = GetWindow<PasteImportWindow>();
            w.titleContent = new GUIContent("Paste component text");
            w.minSize = new Vector2(420, 320);
            return w;
        }

        public static void Open() => ShowWindow();

        TextField _text;
        Label _summary;
        Button _apply;
        List<ComponentText.Block> _blocks = new List<ComponentText.Block>();

        protected override void BuildContent(VisualElement content)
        {
            var help = new Label("Paste the copied text of a sky, fog, cloud, fog volume or directional light component. " +
                                 "Units are converted (centimetres to metres, Z up to Y up).");
            help.style.whiteSpace = WhiteSpace.Normal;
            help.AddToClassList("ages-muted");
            content.Add(help);

            _text = new TextField { multiline = true };
            _text.AddToClassList("ages-grow");
            _text.style.minHeight = 160;
            _text.verticalScrollerVisibility = ScrollerVisibility.Auto;
            _text.RegisterValueChangedCallback(e => Preview(e.newValue));
            content.Add(_text);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(() => _text.value = EditorGUIUtility.systemCopyBuffer) { text = "From clipboard" });
            _apply = new Button(ApplyAll) { text = "Apply to scene", tooltip = "Ctrl+Z undoes it" };
            _apply.SetEnabled(false);
            row.Add(_apply);
            content.Add(row);

            _summary = new Label();
            _summary.style.whiteSpace = WhiteSpace.Normal;
            content.Add(_summary);
        }

        void Preview(string text)
        {
            _blocks = ComponentText.Parse(text);
            _apply.SetEnabled(_blocks.Count > 0);
            _summary.text = _blocks.Count == 0
                ? (string.IsNullOrWhiteSpace(text) ? "" : "No settings recognised in this text.")
                : "Found " + string.Join(", ", _blocks.Select(b => $"{ObjectNames.NicifyVariableName(b.Kind.ToString())} ({b.Values.Count})"));
        }

        void ApplyAll()
        {
            Undo.SetCurrentGroupName("Paste component text");
            int group = Undo.GetCurrentGroup();
            if (AgesSkyEnvironment.Active == null) SkySetup.CreateDefaultSky();
            var skipped = new List<string>();
            int applied = 0;
            foreach (var block in _blocks)
                applied += Apply(block, skipped);
            Undo.CollapseUndoOperations(group);
            SceneView.RepaintAll();
            _summary.text = $"Applied {applied} values." +
                            (skipped.Count > 0 ? " Not used: " + string.Join(", ", skipped.Distinct()) : "");
        }

        static T Target<T>() where T : MonoBehaviour
        {
            var found = SkyRegistry<T>.First;
            if (found != null) return found;
            var env = AgesSkyEnvironment.Active;
            return env != null ? Undo.AddComponent<T>(env.gameObject) : null;
        }

        static int Apply(ComponentText.Block block, List<string> skipped)
        {
            SkyBehaviour target;
            object settings;
            switch (block.Kind)
            {
                case ComponentText.Kind.Atmosphere:
                {
                    var c = Target<AgesSkyAtmosphere>();
                    target = c;
                    settings = c != null ? c.settings : null;
                    break;
                }
                case ComponentText.Kind.HeightFog:
                {
                    var c = Target<AgesHeightFog>();
                    target = c;
                    settings = c != null ? c.settings : null;
                    break;
                }
                case ComponentText.Kind.Clouds:
                {
                    var c = Target<AgesVolumetricClouds>();
                    target = c;
                    settings = c != null ? c.settings : null;
                    break;
                }
                case ComponentText.Kind.FogVolume:
                {
                    var selected = Selection.activeGameObject != null ? Selection.activeGameObject.GetComponent<AgesLocalFogVolume>() : null;
                    if (selected == null)
                    {
                        var go = new GameObject("Local Fog Volume");
                        Undo.RegisterCreatedObjectUndo(go, "Create fog volume");
                        selected = Undo.AddComponent<AgesLocalFogVolume>(go);
                    }
                    target = selected;
                    settings = selected.settings;
                    break;
                }
                case ComponentText.Kind.Light:
                {
                    int index = block.Values.TryGetValue("AtmosphereSunLightIndex", out var i) && ComponentText.Number(i, out var n) ? (int)n : 0;
                    var c = SkyRegistry<AgesSkyLight>.All.FirstOrDefault(l => l != null && l.index == index);
                    target = c;
                    settings = c != null ? c.settings : null;
                    break;
                }
                default: return 0;
            }
            if (target == null)
            {
                skipped.Add(ObjectNames.NicifyVariableName(block.Kind.ToString()) + " (nothing in the scene takes it)");
                return 0;
            }
            Undo.RecordObject(target, "Paste component text");
            target.EnsureDefaults();
            int applied = ComponentText.Apply(block, settings, skipped);
            if (block.Values.TryGetValue("RelativeLocation", out var location))
            {
                Undo.RecordObject(target.transform, "Paste component text");
                var p = ComponentText.Position(location);
                // The sky's own components share one object: only the fog height moves it.
                if (block.Kind == ComponentText.Kind.FogVolume) target.transform.position = p;
                else if (block.Kind == ComponentText.Kind.HeightFog)
                    target.transform.position = new Vector3(target.transform.position.x, p.y, target.transform.position.z);
                applied++;
            }
            target.MarkDirty();
            EditorUtility.SetDirty(target);
            return applied;
        }
    }
}
