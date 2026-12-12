// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.AssetFetch.EditorTools
{
    /// <summary>Right-click commands on assets in the Project window.</summary>
    static class FetchMenus
    {
        [MenuItem("Assets/AGES/Asset Fetch/Set Up Selected Folder")]
        static void SetUpFolder()
        {
            string folder = AssetDatabase.GUIDToAssetPath(Selection.assetGUIDs[0]);
            var res = AssetAutoSetup.Run(new SetupRequest { Folder = folder, Name = System.IO.Path.GetFileName(folder), Options = AssetSetupOptions.Load() });
            foreach (string n in res.Notes) Debug.Log("[AGES Asset Fetch] " + n);
            if (!res.Ok) Debug.LogWarning("[AGES Asset Fetch] Setup failed: " + res.Error);
            else Selection.activeObject = AssetDatabase.LoadMainAssetAtPath(res.MainAssetPath);
        }

        [MenuItem("Assets/AGES/Asset Fetch/Set Up Selected Folder", true)]
        static bool CanSetUp() => Selection.assetGUIDs.Length == 1 && AssetDatabase.IsValidFolder(AssetDatabase.GUIDToAssetPath(Selection.assetGUIDs[0]));
    }
}
