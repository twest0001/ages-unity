// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Looks.Editor
{
    /// <summary>The Hub's Set up for storm looks: a Look Blender with the default looks and a Lights Restore.</summary>
    public sealed class LookSystemSetup : IAgesSystemSetup
    {
        public string Package => LookEditorKit.Package;

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return new AgesSetupStep
            {
                Name = "Storm looks",
                Detail = "Adds a Look Blender with one default look for each phase (saved under Assets/AGES/Storm Looks) and a Lights Restore.",
                SceneScope = true,
                IsDone = () => { var b = LookEditorKit.FindBlender(); return b != null && b.looks != null && Object.FindAnyObjectByType<StormLightsRestore>() != null; },
                Apply = () => LookEditorKit.AddLooks(),
            };
        }
    }

    public static class LookPresetMenus
    {
        [MenuItem("GameObject/AGES/Storm Looks/Storm looks", false, 70)]
        [AgesPreset(LookEditorKit.Package, "Storm Looks", "Storm looks", Order = 0, Description = "A Look Blender with a default look for each storm phase, and a Lights Restore.")]
        public static void StormLooks() => LookEditorKit.AddLooks();

        [MenuItem("GameObject/AGES/Storm Looks/Mark lights as house lights", false, 71)]
        [AgesPreset(LookEditorKit.Package, "Storm Looks", "Mark lights as house lights", Order = 1, Description = "Adds a House Light to every point and spot light so the power cut and the wave switch them.")]
        public static void MarkHouseLights() => LookEditorKit.MarkHouseLights();
    }
}
