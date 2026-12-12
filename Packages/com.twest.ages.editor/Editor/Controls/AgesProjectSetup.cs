// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorTools;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// The one-time project setup behind the Hub's "Set up project" button: everything a new project still needs,
    /// found by looking, applied in one go. Nothing here asks a question.
    /// </summary>
    public static class AgesProjectSetup
    {
        public sealed class Step
        {
            public string Name;
            public string Detail;
            public Action Apply;
        }

        /// <summary>The steps still open. Empty means the project is set up.</summary>
        public static List<Step> Pending()
        {
            var steps = new List<Step>();
            int plugins = NativePluginSettings.Pending();
            if (plugins > 0)
                steps.Add(new Step
                {
                    Name = "Native library import settings",
                    Detail = $"{plugins} packaged librar{(plugins == 1 ? "y has" : "ies have")} import settings that do not match the platform.",
                    Apply = () => NativePluginSettings.Configure(),
                });
            var data = AgesFixes.DefaultRendererData();
            if (data != null)
            {
                var missing = AgesRendererFeatures.MissingForOpenScenes(data);
                if (missing.Count > 0)
                    steps.Add(new Step
                    {
                        Name = "Renderer features",
                        Detail = "The open scene needs " + string.Join(", ", missing.Select(t => ObjectNames.NicifyVariableName(t.Name))) + " on the default renderer.",
                        Apply = () => AgesRendererFeatures.EnsureForOpenScenes(data),
                    });
            }
            if (Application.platform == RuntimePlatform.LinuxEditor && (AgesGraphicsSetup.LinuxNeedsVulkan || AgesGraphics.IsOpenGL))
                steps.Add(new Step
                {
                    Name = "Vulkan on Linux",
                    Detail = "Linux builds and this editor need Vulkan first, or the AGES GPU features stay off (the editor restarts).",
                    Apply = AgesGraphicsSetup.SetVulkanFirst,
                });
            return steps;
        }

        /// <summary>Applies every open step as one Undo group. Returns how many ran.</summary>
        public static int Run()
        {
            var steps = Pending();
            if (steps.Count == 0) return 0;
            int progress = Progress.Start("AGES: setting up the project");
            using (AgesUndo.Group("Set up the AGES project"))
                for (int i = 0; i < steps.Count; i++)
                {
                    Progress.Report(progress, i / (float)steps.Count, steps[i].Name);
                    try { steps[i].Apply(); }
                    catch (Exception e) { Debug.LogError($"[ages] Setup step '{steps[i].Name}' failed: {e.Message}"); }
                }
            Progress.Finish(progress);
            AssetDatabase.SaveAssets();
            Debug.Log($"[ages] Project setup: {steps.Count} step(s) done ({string.Join(", ", steps.Select(s => s.Name))}).");
            return steps.Count;
        }
    }
}
