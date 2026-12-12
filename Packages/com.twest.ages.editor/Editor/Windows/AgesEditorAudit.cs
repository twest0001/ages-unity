// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UpmPackageInfo = UnityEditor.PackageManager.PackageInfo;

namespace Ages.EditorKit
{
    /// <summary>
    /// The editor.audit check of docs/EDITOR-UX.md section 12, for a package: authoring
    /// types without a custom inspector or icon, blocking dialogs, and UnityEditor use in
    /// runtime code. Run(package) returns the issues; RunAll prints AGES-PASS/FAIL lines.
    /// </summary>
    public static class AgesEditorAudit
    {
        /// <summary>True when the nearest assembly definition above the file is limited to the Editor platform.</summary>
        static bool InEditorOnlyAssembly(string file, string packageRoot)
        {
            for (string dir = Path.GetDirectoryName(file); !string.IsNullOrEmpty(dir) && dir.Length >= packageRoot.Length; dir = Path.GetDirectoryName(dir))
            {
                string[] defs = Directory.GetFiles(dir, "*.asmdef", SearchOption.TopDirectoryOnly);
                if (defs.Length == 0) continue;
                string json = File.ReadAllText(defs[0]);
                return System.Text.RegularExpressions.Regex.IsMatch(json, "\"includePlatforms\"\\s*:\\s*\\[\\s*\"Editor\"\\s*\\]");
            }
            return false;
        }

        static readonly string[] s_Blocking =
            { "DisplayDialog(", "DisplayDialogComplex(", "DisplayProgressBar(", "DisplayCancelableProgressBar(", "ShowModal(", "ShowModalUtility(" };

        /// <summary>Batch entry: audits every installed AGES package; exits 0/1 in batch mode.</summary>
        public static void RunAll()
        {
            bool ok = true;
            foreach (var p in UpmPackageInfo.GetAllRegisteredPackages().Where(p => p.name.StartsWith("com.twest.ages")).OrderBy(p => p.name))
                ok &= Print(p.name);
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>Prints AGES-PASS/AGES-FAIL editor.audit &lt;package&gt; and each finding. Errors fail; warnings don't.</summary>
        public static bool Print(string package)
        {
            var issues = Run(package);
            int errors = issues.Count(i => i.Severity == AgesSeverity.Error);
            foreach (var i in issues) Debug.Log($"  {i.Severity}: {i.Message}");
            Debug.Log(errors == 0
                ? $"AGES-PASS editor.audit {package} ({issues.Count} warnings)"
                : $"AGES-FAIL editor.audit {package}: {errors} errors, {issues.Count - errors} warnings");
            return errors == 0;
        }

        public static List<AgesIssue> Run(string package)
        {
            var issues = new List<AgesIssue>();
            var info = UpmPackageInfo.GetAllRegisteredPackages().FirstOrDefault(p => p.name == package);
            if (info == null)
            {
                issues.Add(AgesIssue.Error($"package {package} is not installed"));
                return issues;
            }

            var inspected = InspectedTypes();
            var authoring = TypeCache.GetTypesDerivedFrom<ScriptableObject>().Concat(TypeCache.GetTypesDerivedFrom<MonoBehaviour>())
                .Where(t => !t.IsAbstract && !t.IsGenericType && t.IsPublic && !IsEditorTooling(t) &&
                            UpmPackageInfo.FindForAssembly(t.Assembly)?.name == package)
                .Distinct().OrderBy(t => t.FullName);
            foreach (var t in authoring)
            {
                if (!inspected.Any(x => x.type == t || (x.children && x.type.IsAssignableFrom(t))))
                    issues.Add(AgesIssue.Error($"{t.FullName} has no custom inspector (rule 4)."));
                var iconAttr = t.GetCustomAttribute<IconAttribute>();
                if (iconAttr == null && !HasScriptIcon(t, info.name, info.resolvedPath))
                    issues.Add(AgesIssue.Warning($"{t.FullName} has no icon (rule 7)."));
                else if (iconAttr != null && AssetDatabase.LoadMainAssetAtPath(iconAttr.path) is not Texture2D)
                    issues.Add(AgesIssue.Error($"{t.FullName}: [Icon] {iconAttr.path} is missing or not a 2D texture (rule 7)."));
            }

            foreach (string file in Directory.GetFiles(info.resolvedPath, "*.cs", SearchOption.AllDirectories))
            {
                string rel = file.Substring(info.resolvedPath.Length + 1).Replace('\\', '/');
                string[] lines = File.ReadAllLines(file);
                for (int n = 0; n < lines.Length; n++)
                {
                    string code = lines[n].Trim();
                    if (code.StartsWith("//") || code.StartsWith("///") || code.StartsWith("*")) continue;
                    foreach (string b in s_Blocking)
                        if (code.Contains("EditorUtility." + b) || code.Contains("." + b) && b.StartsWith("ShowModal"))
                            issues.Add(AgesIssue.Error($"{rel}:{n + 1} uses a blocking dialog ({b.TrimEnd('(')}) (rule 15)."));
                }
                bool editorFolder = rel.Split('/').Any(s => s == "Editor" || s == "Tests") || InEditorOnlyAssembly(file, info.resolvedPath);
                string text = string.Join("\n", lines);
                if (!editorFolder && text.Contains("UnityEditor") && !text.Contains("#if UNITY_EDITOR"))
                    issues.Add(AgesIssue.Error($"{rel} references UnityEditor outside #if UNITY_EDITOR in runtime code (rule 16)."));
            }
            return issues;
        }

        static bool IsEditorTooling(Type t) =>
            typeof(Editor).IsAssignableFrom(t) || typeof(EditorWindow).IsAssignableFrom(t) || typeof(UnityEditor.EditorTools.EditorTool).IsAssignableFrom(t) ||
            typeof(UnityEditor.AssetImporters.ScriptedImporter).IsAssignableFrom(t) ||
            (t.BaseType != null && t.BaseType.IsGenericType && t.BaseType.GetGenericTypeDefinition() == typeof(ScriptableSingleton<>));

        static List<(Type type, bool children)> InspectedTypes()
        {
            var result = new List<(Type, bool)>();
            const BindingFlags F = BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public;
            var typeField = typeof(CustomEditor).GetField("m_InspectedType", F);
            var childField = typeof(CustomEditor).GetField("m_EditorForChildClasses", F);
            foreach (var editor in TypeCache.GetTypesWithAttribute<CustomEditor>())
                foreach (var a in editor.GetCustomAttributes<CustomEditor>(false))
                    if (typeField?.GetValue(a) is Type inspected)
                        result.Add((inspected, childField?.GetValue(a) is bool b && b));
            return result;
        }

        static bool HasScriptIcon(Type t, string package, string packagePath)
        {
            foreach (string file in Directory.GetFiles(packagePath, t.Name + ".cs", SearchOption.AllDirectories))
            {
                string assetPath = "Packages/" + package + "/" +
                                   file.Substring(packagePath.Length + 1).Replace('\\', '/');
                var script = AssetDatabase.LoadAssetAtPath<MonoScript>(assetPath);
                if (script != null && EditorGUIUtility.GetIconForObject(script) != null) return true;
            }
            return false;
        }
    }
}
