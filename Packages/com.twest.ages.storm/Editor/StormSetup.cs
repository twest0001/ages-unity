// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using Ages.Water;
using UnityEditor;
using UnityEngine;

namespace Ages.Storm.Editor
{
    /// <summary>The Hub's Set up for the storm director: a director with a timeline and the drivers that fit the scene.</summary>
    public sealed class StormSystemSetup : IAgesSystemSetup
    {
        public string Package => StormEditorKit.Package;

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return new AgesSetupStep
            {
                Name = "Storm director",
                Detail = "Adds a Storm Director with a Thunderstorm timeline (saved under Assets/AGES/Storm Director) and rain, lightning, sky, wind and water drivers for what the scene has.",
                SceneScope = true,
                IsDone = () =>
                {
                    var d = StormEditorKit.FindDirector();
                    return d != null && d.timeline != null && Object.FindAnyObjectByType<StormPrecipitationDriver>() != null;
                },
                Apply = () => StormEditorKit.AddStorm(StormType.Thunderstorm),
            };
        }
    }

    /// <summary>Ready-made storms: GameObject > AGES > Storm Director > ...</summary>
    public static class StormPresetMenus
    {
        const string P = StormEditorKit.Package;
        const string S = "Storm Director";

        [MenuItem("GameObject/AGES/Storm Director/Thunderstorm", false, 60)]
        [AgesPreset(P, S, "Thunderstorm", Order = 0, Description = "Rain, gusts and frequent lightning, about 9 minutes.")]
        public static void Thunderstorm() => StormEditorKit.AddStorm(StormType.Thunderstorm);

        [MenuItem("GameObject/AGES/Storm Director/Gale", false, 61)]
        [AgesPreset(P, S, "Gale", Order = 1, Description = "Violent wind with little rain, about 8 minutes.")]
        public static void Gale() => StormEditorKit.AddStorm(StormType.Gale);

        [MenuItem("GameObject/AGES/Storm Director/Hail", false, 62)]
        [AgesPreset(P, S, "Hail", Order = 2, Description = "A hail squall with some lightning, about 8 minutes.")]
        public static void Hail() => StormEditorKit.AddStorm(StormType.Hail);

        [MenuItem("GameObject/AGES/Storm Director/Ice storm", false, 63)]
        [AgesPreset(P, S, "Ice storm", Order = 3, Description = "Freezing rain and sleet, dark and cold, about 9 minutes.")]
        public static void IceStorm() => StormEditorKit.AddStorm(StormType.IceStorm);

        [MenuItem("GameObject/AGES/Storm Director/Flood", false, 64)]
        [AgesPreset(P, S, "Flood", Order = 4, Description = "Heavy steady rain and rising water, about 11 minutes.")]
        public static void Flood() => StormEditorKit.AddStorm(StormType.Flood);

        [MenuItem("GameObject/AGES/Storm Director/Hurricane", false, 65)]
        [AgesPreset(P, S, "Hurricane", Order = 5, Description = "Wall of wind, a calm eye, then the back wall from the other side, about 14 minutes.")]
        public static void Hurricane() => StormEditorKit.AddStorm(StormType.Hurricane);
    }
}
