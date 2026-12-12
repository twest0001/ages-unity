// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Samples.AnimSpike
{
    /// <summary>Batch entry: builds the spike 0 Linux player into Build/ (see scripts/run_anim_spike.sh).</summary>
    public static class SpikeBuild
    {
        const string Temp = "Assets/AgesSamples/Animation/Spike/Temp";
        const string Output = "Build/spike.x86_64";

        public static void Build()
        {
            var target = NamedBuildTarget.Standalone;
            var backend = PlayerSettings.GetScriptingBackend(target);
            int code = 1;
            try
            {
                if (!AssetDatabase.IsValidFolder(Temp)) AssetDatabase.CreateFolder("Assets/AgesSamples/Animation/Spike", "Temp");
                AssetDatabase.CreateAsset(MakeClip(), Temp + "/spike.anim");
                var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                var runner = new GameObject("spike").AddComponent<SpikeRunner>();
                runner.clip = AssetDatabase.LoadAssetAtPath<AnimationClip>(Temp + "/spike.anim");
                EditorSceneManager.SaveScene(scene, Temp + "/spike.unity");

                // No IL2CPP module for Linux on this machine; Burst compiles the jobs either way.
                PlayerSettings.SetScriptingBackend(target, ScriptingImplementation.Mono2x);
                var report = BuildPipeline.BuildPlayer(new BuildPlayerOptions
                {
                    scenes = new[] { Temp + "/spike.unity" },
                    locationPathName = Output,
                    target = BuildTarget.StandaloneLinux64,
                    options = BuildOptions.None,
                });
                bool ok = report.summary.result == BuildResult.Succeeded;
                Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} anim spike0 player build ({report.summary.totalErrors} errors)");
                code = ok ? 0 : 1;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
            }
            finally
            {
                PlayerSettings.SetScriptingBackend(target, backend);
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                AssetDatabase.DeleteAsset(Temp);
                AssetDatabase.SaveAssets();
                EditorApplication.Exit(code);
            }
        }

        /// <summary>A two-second looping Generic clip that rotates every bone.</summary>
        static AnimationClip MakeClip()
        {
            var root = new GameObject("clipsource");
            var bones = SpikeSkeleton.Build(root.transform);
            var clip = new AnimationClip { frameRate = 30 };
            for (int b = 0; b < bones.Length; b++)
            {
                string path = AnimationUtility.CalculateTransformPath(bones[b], root.transform);
                var curves = new[] { new AnimationCurve(), new AnimationCurve(), new AnimationCurve(), new AnimationCurve() };
                for (int k = 0; k <= 60; k++)
                {
                    float t = k / 30f;
                    var q = Quaternion.Euler(8f * Mathf.Sin(Mathf.PI * t + b), 4f * Mathf.Cos(Mathf.PI * t), 0);
                    curves[0].AddKey(t, q.x);
                    curves[1].AddKey(t, q.y);
                    curves[2].AddKey(t, q.z);
                    curves[3].AddKey(t, q.w);
                }
                for (int a = 0; a < 4; a++)
                    clip.SetCurve(path, typeof(Transform), "localRotation." + "xyzw"[a], curves[a]);
            }
            var settings = AnimationUtility.GetAnimationClipSettings(clip);
            settings.loopTime = true;
            AnimationUtility.SetAnimationClipSettings(clip, settings);
            UnityEngine.Object.DestroyImmediate(root);
            return clip;
        }
    }
}
