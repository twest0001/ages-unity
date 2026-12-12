// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorTools;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>Preferences > AGES (per user) and Project Settings > AGES (per project).</summary>
    static class AgesSettingsProviders
    {
        [SettingsProvider]
        static SettingsProvider User() => new SettingsProvider("Preferences/AGES", SettingsScope.User)
        {
            label = "AGES",
            keywords = new HashSet<string> { "AGES", "hot-swap", "native", "log", "preset" },
            activateHandler = (search, root) =>
            {
                AgesStyles.Apply(root);
                root.style.paddingLeft = 10;
                root.style.paddingTop = 6;
                var title = new Label("AGES");
                title.AddToClassList("ages-header__title");
                root.Add(title);
                var watch = new Toggle("Watch native/out for new builds") { value = HotSwapWatcher.Enabled };
                watch.RegisterValueChangedCallback(e => HotSwapWatcher.Enabled = e.newValue);
                root.Add(watch);
                var preset = new TextField("Native build preset") { value = Ages.SystemPaths.Preset, isDelayed = true, tooltip = "Folder under native/out/ the editor loads and watches." };
                preset.RegisterValueChangedCallback(e => Ages.SystemPaths.Preset = e.newValue);
                root.Add(preset);
                var verbose = new Toggle("Show debug-level native log") { value = EditorPrefs.GetBool("Ages.VerboseLog", false) };
                verbose.RegisterValueChangedCallback(e =>
                {
                    EditorPrefs.SetBool("Ages.VerboseLog", e.newValue);
                    Ages.AgesHost.VerboseLog = e.newValue;
                });
                root.Add(verbose);
                var capacity = new IntegerField("Log lines kept") { value = AgesLogBuffer.Capacity, isDelayed = true };
                capacity.RegisterValueChangedCallback(e => AgesLogBuffer.Capacity = e.newValue);
                root.Add(capacity);
            },
        };

        [SettingsProvider]
        static SettingsProvider Project() => new SettingsProvider("Project/AGES", SettingsScope.Project)
        {
            label = "AGES",
            keywords = new HashSet<string> { "AGES", "EULA", "licence", "license", "build" },
            activateHandler = (search, root) =>
            {
                AgesStyles.Apply(root);
                root.style.paddingLeft = 10;
                root.style.paddingTop = 6;
                var title = new Label("AGES");
                title.AddToClassList("ages-header__title");
                root.Add(title);
                var notice = new Label(AgesLicense.ForkNotice);
                notice.AddToClassList("ages-hub__notice");
                root.Add(notice);
                var chip = new StatusChip();
                void Update() => chip.Set(AgesLicense.Accepted ? AgesStatus.Ok : AgesStatus.Warn,
                    AgesLicense.Accepted ? "EULA accepted for this project" : "EULA not accepted");
                Update();
                root.Add(chip);
                root.Add(new Button(() => AboutWindow.Open()) { text = "Review license…" });
                var gate = new Toggle("Block player builds until accepted") { value = AgesLicenseGate.blockBuildsUntilAccepted };
                gate.RegisterValueChangedCallback(e => AgesLicenseGate.blockBuildsUntilAccepted = e.newValue);
                root.Add(gate);
                root.schedule.Execute(Update).Every(1000);

                var generated = new Label("Generated files");
                generated.AddToClassList("ages-header__title");
                generated.style.marginTop = 10;
                root.Add(generated);
                var folder = new TextField("Shared assets root") { value = AgesPaths.Root, isDelayed = true,
                    tooltip = "Settings and quality assets go to <root>/<System>/. Must be a folder below Assets." };
                folder.RegisterValueChangedCallback(e => { AgesPaths.Root = e.newValue; folder.SetValueWithoutNotify(AgesPaths.Root); });
                root.Add(folder);
                var next = new Toggle("Scene data next to the scene") { value = AgesPaths.SceneDataNextToScene,
                    tooltip = "On: GI cards, bakes and caches go to <scene folder>/<SceneName>/AGES/<System>/. Off: <root>/Scenes/<SceneName>/<System>/." };
                next.RegisterValueChangedCallback(e => AgesPaths.SceneDataNextToScene = e.newValue);
                root.Add(next);

                var setup = new Label("Setup");
                setup.AddToClassList("ages-header__title");
                setup.style.marginTop = 10;
                root.Add(setup);
                var features = new Toggle("Add renderer features automatically") { value = AgesRendererFeatures.Automatic,
                    tooltip = "On: when a scene uses a component that needs an AGES renderer feature, the feature is added to the default URP renderer. Off: the Hub lists what is missing." };
                features.RegisterValueChangedCallback(e => AgesRendererFeatures.Automatic = e.newValue);
                root.Add(features);

                var background = new Toggle("Automatic background builds") { value = AgesBackground.Enabled,
                    tooltip = "On: AGES builds what changed (distance fields, virtual geometry data, cooks) in small steps while you work, after your edits stop. Off: nothing is built on its own; press Build now." };
                background.RegisterValueChangedCallback(e => AgesBackground.Enabled = e.newValue);
                root.Add(background);
                var buildNow = new Button(() => { int n = AgesBackground.BuildNow(); Debug.Log($"[ages] Build now: {n} item(s) built."); })
                    { text = "Build now", tooltip = "Builds everything that is out of date, now, with a progress bar." };
                root.Add(buildNow);
            },
        };

        [InitializeOnLoadMethod]
        static void ApplyVerbose() => Ages.AgesHost.VerboseLog = EditorPrefs.GetBool("Ages.VerboseLog", false);
    }
}
