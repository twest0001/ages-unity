// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#if AGES_STREAM_ADDRESSABLES
using System.Collections.Generic;
using UnityEditor.AddressableAssets;
using UnityEditor.AddressableAssets.Settings.GroupSchemas;

namespace Ages.Stream.Editor
{
    /// <summary>Puts the cell scenes in the Addressables group the loader reads.</summary>
    internal static class AddressableCells
    {
        public const string Group = "AGES Stream Cells";

        public static void Register(IEnumerable<CellEntry> cells)
        {
            var settings = AddressableAssetSettingsDefaultObject.GetSettings(true);
            var group = settings.FindGroup(Group)
                        ?? settings.CreateGroup(Group, false, false, true, null, typeof(BundledAssetGroupSchema), typeof(ContentUpdateGroupSchema));
            foreach (var cell in cells)
                settings.CreateOrMoveEntry(cell.sceneGuid, group).SetAddress(cell.address);
        }
    }
}
#endif
