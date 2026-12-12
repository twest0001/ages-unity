// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;

namespace Ages.Texgraph.Editor
{
    /// <summary>Refreshes the kernel list of every graph before a player build.</summary>
    sealed class TextureGraphBuildKernels : IPreprocessBuildWithReport
    {
        public int callbackOrder => 0;

        public void OnPreprocessBuild(BuildReport report)
        {
            foreach (var guid in AssetDatabase.FindAssets("t:" + nameof(TextureGraphAsset)))
            {
                var asset = AssetDatabase.LoadAssetAtPath<TextureGraphAsset>(AssetDatabase.GUIDToAssetPath(guid));
                if (asset != null) TextureGraphEditorKernels.Collect(asset);
            }
            AssetDatabase.SaveAssets();
        }
    }
}
