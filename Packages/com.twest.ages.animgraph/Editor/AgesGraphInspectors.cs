// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.AnimGraph.EditorTools
{
    /// <summary>The default inspector plus the cook state and a Cook button.</summary>
    public abstract class AgesGraphAssetInspector : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            var asset = (Ages.Anim.AgesCookedAsset)target;
            EditorGUILayout.Space();
            if (!string.IsNullOrEmpty(asset.CookError)) EditorGUILayout.HelpBox(asset.CookError, MessageType.Error);
            else EditorGUILayout.HelpBox(asset.IsCooked ? "Cooked." : "Not cooked.", MessageType.Info);
            if (GUILayout.Button("Cook"))
            {
                Undo.RecordObject(asset, "Cook " + asset.name);
                AgesGraphCooker.Cook(asset);
            }
        }
    }

    [CustomEditor(typeof(AgesBlendProfile))] sealed class AgesBlendProfileInspector : AgesGraphAssetInspector { }
    [CustomEditor(typeof(AgesBlendSpace))] sealed class AgesBlendSpaceInspector : AgesGraphAssetInspector { }
    [CustomEditor(typeof(AgesMontage))] sealed class AgesMontageInspector : AgesGraphAssetInspector { }
    [CustomEditor(typeof(AgesAnimGraph))] sealed class AgesAnimGraphInspector : AgesGraphAssetInspector { }
}
