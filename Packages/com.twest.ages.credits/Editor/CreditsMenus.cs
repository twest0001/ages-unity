// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using UnityEditor;

namespace Ages.Credits.EditorTools
{
    /// <summary>Right-click command: record the licence of assets that did not come through Asset Fetch.</summary>
    static class CreditsMenus
    {
        const string RecordPath = "Assets/AGES/Credits/Record License";

        [MenuItem(RecordPath)]
        static void RecordLicence()
        {
            var paths = new List<string>();
            foreach (string guid in Selection.assetGUIDs) paths.Add(AssetDatabase.GUIDToAssetPath(guid));
            if (paths.Count == 0) return;
            LicenceStore.AddOrUpdate(new LicenceRecord { name = Path.GetFileNameWithoutExtension(paths[0]), source = "Unknown", paths = paths });
            LicenceWindow.Open();
        }

        [MenuItem(RecordPath, true)]
        static bool CanRecord() => Selection.assetGUIDs.Length > 0;
    }
}
