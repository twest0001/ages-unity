// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Optional: compiled only when com.twest.ages.sdf is installed. The GI inspector finds it by name.
using Ages.EditorKit;
using Ages.Gi.Sdf;
using Ages.Sdf;
using Ages.Sdf.Editor;
using UnityEditor;
using UnityEngine;

namespace Ages.Gi.Editor.SdfBridge
{
    public static class AgesGiSdfSetup
    {
        /// <summary>A Distance Field World, the bridge to this GI World, and occluders on the meshes.</summary>
        public static bool IsSetUp(AgesGIWorld world) =>
            world != null && AgesFixes.FindInScene<SdfWorld>() != null &&
            AgesFixes.FindInScene<AgesGiSdfBridge>() != null;

        /// <summary>Creates what is missing and gives every mesh of the scene an occluder (their distance fields bake in the background). One Undo step.</summary>
        public static void SetUp(AgesGIWorld world)
        {
            using (AgesUndo.Group("Set up distance fields for GI"))
            {
                var sdf = SdfMenus.EnsureWorld();
                if (AgesFixes.FindInScene<AgesGiSdfBridge>() == null) Undo.AddComponent<AgesGiSdfBridge>(world.gameObject);
                sdf.AutomaticOccluders = true;
                SdfMenus.AddOccluders(sdf); // static meshes now; new ones are added as they appear
                EditorUtility.SetDirty(sdf);
            }
        }
    }
}
