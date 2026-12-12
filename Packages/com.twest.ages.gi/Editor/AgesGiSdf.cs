// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The distance field check of the GI inspector. gi does not depend on the sdf package: when it
// is installed, the optional bridge assembly (Ages.Gi.SdfBridge.Editor) sets things up; when it
// is missing, the fix points to the installer.
using System;
using System.Collections.Generic;
using Ages.EditorKit;

namespace Ages.Gi.Editor
{
    internal static class AgesGiSdf
    {
        const string SetupType = "Ages.Gi.Editor.SdfBridge.AgesGiSdfSetup, Ages.Gi.SdfBridge.Editor";
        const string WorldType = "Ages.Sdf.SdfWorld, Ages.Sdf.Runtime";
        internal const string Why = "Rays that leave the screen need distance fields; without them they only reach the sky, so interiors are too bright.";

        public static IEnumerable<AgesIssue> Issues(AgesGIWorld world)
        {
            var setup = Type.GetType(SetupType);
            if (setup != null)
            {
                if (!(bool)setup.GetMethod("IsSetUp").Invoke(null, new object[] { world }))
                    yield return AgesIssue.Info(Why, world)
                        .WithFix("Set up distance fields", () => setup.GetMethod("SetUp").Invoke(null, new object[] { world }));
            }
            else if (Type.GetType(WorldType) == null)
            {
                yield return AgesIssue.Info(Why + " The Distance Fields package is not installed.", world)
                    .WithFix("Install Distance Fields", () => AgesFixes.InstallPackage("com.twest.ages.sdf", "Distance Fields"));
            }
        }
    }
}
