// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Makes sure the sample project renders with a Universal Render Pipeline asset. The demo scenes use URP materials,
// so a project with no pipeline assigned shows them black or pink. The project default is Assets/Settings/VG_URP (Forward+ with the Virtual Geometry
// renderer feature, so one pipeline serves every validator); it is created only if missing, and assigned in Graphics and in every quality level; an asset the user already assigned is left alone.
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.EditorTools
{
    public static class DefaultPipeline
    {
        const string Folder = "Assets/Settings/";
        const string AssetPath = Folder + "VG_URP.asset";
        const string RendererPath = Folder + "VG_URP_Renderer.asset";

        /// <summary>Batch entry: creates and assigns the asset, then exits. -executeMethod Ages.EditorTools.DefaultPipeline.Run</summary>
        public static void Run()
        {
            Ensure();
            AssetDatabase.SaveAssets();
            if (Application.isBatchMode) EditorApplication.Exit(0);
        }

        [MenuItem("Tools/AGES/Assign Default URP Asset")]
        static void Menu() { Ensure(); AssetDatabase.SaveAssets(); }

        /// <summary>Creates the asset if missing, assigns it wherever no pipeline is set. Returns true if anything changed.</summary>
        public static bool Ensure()
        {
            bool changed = false;
            var asset = AssetDatabase.LoadAssetAtPath<UniversalRenderPipelineAsset>(AssetPath);
            if (asset == null)
            {
                Directory.CreateDirectory(Folder);
                var data = ScriptableObject.CreateInstance<UniversalRendererData>();
                data.renderingMode = RenderingMode.ForwardPlus;
                AssetDatabase.CreateAsset(data, RendererPath);
                asset = UniversalRenderPipelineAsset.Create(data);
                asset.supportsHDR = true;
                var so = new SerializedObject(asset);
                so.FindProperty("m_SoftShadowsSupported").boolValue = true;
                so.FindProperty("m_SoftShadowQuality").intValue = (int)SoftShadowQuality.Medium;
                so.ApplyModifiedPropertiesWithoutUndo();
                AssetDatabase.CreateAsset(asset, AssetPath);
                changed = true;
            }
            if (GraphicsSettings.defaultRenderPipeline == null) { GraphicsSettings.defaultRenderPipeline = asset; changed = true; }
            int level = QualitySettings.GetQualityLevel();
            for (int i = 0; i < QualitySettings.names.Length; i++)
            {
                QualitySettings.SetQualityLevel(i, false);
                if (QualitySettings.renderPipeline == null) { QualitySettings.renderPipeline = asset; changed = true; }
            }
            QualitySettings.SetQualityLevel(level, false);
            return changed;
        }
    }
}
