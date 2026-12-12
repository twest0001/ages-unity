// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEditor.Compilation;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// After some first imports Unity leaves whole assemblies of scripts without their classes (the script asset exists,
    /// but it has no class and no assembly). Such a project cannot add the component, save the asset or load the renderer
    /// feature of those scripts ("No script asset for ...", "is missing RendererFeatures"). One clean compile repairs it.
    /// This check finds those scripts at start-up and requests that compile, once per editor session.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesScriptLinkCheck
    {
        const string RepairedKey = "Ages.ScriptLinkRepairRequested";

        /// <summary>AGES runtime scripts that declare a component or asset class but have no class linked.</summary>
        public static List<string> UnlinkedScripts()
        {
            var names = new HashSet<string>();
            foreach (var t in TypeCache.GetTypesDerivedFrom<MonoBehaviour>().Concat(TypeCache.GetTypesDerivedFrom<ScriptableObject>()))
                if (!t.IsAbstract && !t.IsGenericTypeDefinition && !t.IsNested && IsAges(t.Namespace)) names.Add(t.Name);
            var result = new List<string>();
            foreach (var guid in AssetDatabase.FindAssets("t:MonoScript", new[] { "Packages" }))
            {
                string path = AssetDatabase.GUIDToAssetPath(guid);
                if (!path.StartsWith("Packages/com.twest") || path.Contains("/Editor/") || path.Contains("/Tests") || path.Contains("/Samples")) continue;
                if (!names.Contains(System.IO.Path.GetFileNameWithoutExtension(path))) continue;
                var script = AssetDatabase.LoadAssetAtPath<MonoScript>(path);
                if (script != null && script.GetClass() == null) result.Add(path);
            }
            return result;
        }

        static bool IsAges(string ns) => ns != null && (ns.StartsWith("Ages") || ns.StartsWith("VirtualGeometry"));

        [InitializeOnLoadMethod]
        static void Check()
        {
            if (SessionState.GetBool(RepairedKey, false)) return;
            EditorApplication.delayCall += () =>
            {
                if (SessionState.GetBool(RepairedKey, false) || EditorApplication.isCompiling || EditorApplication.isUpdating) return;
                SessionState.SetBool(RepairedKey, true); // one repair per session: never a compile loop
                var unlinked = UnlinkedScripts();
                if (unlinked.Count == 0) return;
                Debug.LogWarning($"[ages] {unlinked.Count} AGES script(s) have no class linked after the first import (for example {unlinked[0]}). " +
                                 "Compiling once more to repair this.");
                CompilationPipeline.RequestScriptCompilation(RequestScriptCompilationOptions.CleanBuildCache);
            };
        }
    }
}
