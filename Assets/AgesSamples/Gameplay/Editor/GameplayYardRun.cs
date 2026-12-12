// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Gameplay.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.Yard
{
    /// <summary>
    /// The batch acceptance run and the approval video's frames:
    ///   -executeMethod Ages.Samples.Yard.GameplayYardRun.Acceptance -videoDir &lt;dir&gt; (no -quit)
    /// Checks the binding layouts, runs the package validator, then plays the yard
    /// scene, which checks itself and exits the editor.
    /// </summary>
    public static class GameplayYardRun
    {
        public static void Acceptance()
        {
            try
            {
                var args = Environment.GetCommandLineArgs();
                int at = Array.IndexOf(args, "-videoDir");
                if (at < 0) throw new ArgumentException("-videoDir <dir> is required");

                var layout = Ages.EditorTools.BindingLayoutCheck.Check();
                bool bound = layout.Problems.Count == 0 && layout.Structs > 0;
                Debug.Log($"AGES-{(bound ? "PASS" : "FAIL")} gplay-bindings-layout | {layout.Headers} headers, {layout.Structs} structs, " +
                          $"{layout.Fields} fields {string.Join(" / ", layout.Problems)}");
                GameplayValidate.Run();

                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                SetQuality();
                var demo = new GameObject("yard").AddComponent<GameplayYard>();
                demo.outDir = args[at + 1];
                demo.earlierFailures = bound ? 0 : 1;
                EditorApplication.EnterPlaymode();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                EditorApplication.Exit(1);
            }
        }

        // High shadows on a copy of the project's pipeline asset; the batch editor
        // exits afterwards, so nothing is restored or saved.
        static void SetQuality()
        {
            var asset = Object.Instantiate(GraphicsSettings.currentRenderPipeline);
            var list = new SerializedObject(asset).FindProperty("m_RendererDataList");
            var renderer = Object.Instantiate(list.GetArrayElementAtIndex(0).objectReferenceValue);
            var post = AssetDatabase.LoadMainAssetAtPath(
                "Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
            Set(renderer, "postProcessData", p => p.objectReferenceValue = post);
            Set(asset, "m_RendererDataList.Array.data[0]", p => p.objectReferenceValue = renderer);
            Set(asset, "m_MainLightShadowsSupported", p => p.boolValue = true);
            Set(asset, "m_MainLightShadowmapResolution", p => p.intValue = 4096);
            Set(asset, "m_ShadowCascadeCount", p => p.intValue = 4);
            Set(asset, "m_ShadowDistance", p => p.floatValue = 55);
            Set(asset, "m_SoftShadowsSupported", p => p.boolValue = true);
            Set(asset, "m_SoftShadowQuality", p => p.intValue = 3); // High
            QualitySettings.renderPipeline = (RenderPipelineAsset)asset;
            ShaderUtil.allowAsyncCompilation = false;
        }

        static void Set(Object target, string path, Action<SerializedProperty> write)
        {
            var serialized = new SerializedObject(target);
            var property = serialized.FindProperty(path);
            if (property == null) throw new InvalidOperationException($"{target.GetType().Name} has no {path}");
            write(property);
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }
    }
}
