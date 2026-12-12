// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.Compilation;
using UnityEngine;

namespace Ages.Tests
{
    /// <summary>
    /// Unity finds a MonoBehaviour or ScriptableObject through its file name: a class in a file named differently
    /// can be created in code but serializes as a missing script in a saved scene or asset.
    /// </summary>
    public sealed class ScriptFileNameTests
    {
        static bool IsSingleton(Type type)
        {
            for (var t = type.BaseType; t != null; t = t.BaseType)
                if (t.IsGenericType && t.GetGenericTypeDefinition() == typeof(ScriptableSingleton<>)) return true;
            return false;
        }

        [Test]
        public void EveryComponentAndAssetClassLivesInAFileNamedAfterIt()
        {
            var wrong = new List<string>();
            foreach (var assembly in CompilationPipeline.GetAssemblies())
            {
                string definition = CompilationPipeline.GetAssemblyDefinitionFilePathFromAssemblyName(assembly.name);
                if (definition == null || !definition.StartsWith("Packages/com.twest.", StringComparison.Ordinal)) continue;
                var loaded = AppDomain.CurrentDomain.GetAssemblies().FirstOrDefault(a => a.GetName().Name == assembly.name);
                if (loaded == null) continue;
                Type[] types;
                try { types = loaded.GetTypes(); }
                catch (System.Reflection.ReflectionTypeLoadException e) { types = e.Types.Where(t => t != null).ToArray(); }
                foreach (var type in types)
                {
                    if (type.IsAbstract || type.IsGenericType || type.IsNested) continue;
                    if (!typeof(MonoBehaviour).IsAssignableFrom(type) && !typeof(ScriptableObject).IsAssignableFrom(type)) continue;
                    if (typeof(ScriptableObject).IsAssignableFrom(type) && typeof(EditorWindow).IsAssignableFrom(type)) continue;
                    if (typeof(UnityEditor.Editor).IsAssignableFrom(type)) continue;
                    if (IsSingleton(type)) continue; // ScriptableSingleton lives in a file chosen by its attribute, not in a scene
                    var scripts = AssetDatabase.FindAssets(type.Name + " t:MonoScript", new[] { "Packages" })
                        .Select(AssetDatabase.GUIDToAssetPath)
                        .Where(p => System.IO.Path.GetFileNameWithoutExtension(p) == type.Name)
                        .Select(AssetDatabase.LoadAssetAtPath<MonoScript>)
                        .Where(s => s != null && s.GetClass() == type);
                    if (!scripts.Any()) wrong.Add($"{type.FullName} ({assembly.name})");
                }
            }
            Assert.IsEmpty(wrong, "Each of these is in a file with a different name; move it to <ClassName>.cs:\n" + string.Join("\n", wrong));
        }

        static readonly Regex s_Class = new Regex(
            @"^(?<indent>[ \t]*)(?:\[[^\]\r\n]*\]\s*)*(?:(?:public|internal|private|protected|sealed|static|abstract|partial)\s+)*class\s+(?<name>\w+)(?:<[^>\r\n]*>)?\s*:\s*(?<bases>[^\r\n{]+)",
            RegexOptions.Multiline | RegexOptions.Compiled);
        static readonly string[] s_ComponentRoots = { "MonoBehaviour", "ScriptableObject", "NetworkBehaviour", "VolumeComponent", "ScriptableRendererFeature", "StateMachineBehaviour" };
        static readonly string[] s_EditorOnly = { "Editor", "EditorWindow", "PropertyDrawer", "ScriptableSingleton", "ScriptedImporter" };

        /// <summary>
        /// The same rule read from the source, so it also covers assemblies that are not loaded and classes the reflection
        /// test skips: every top-level component or asset class in a package (tests and samples apart) has a file of its name.
        /// </summary>
        [Test]
        public void NoSourceFileHidesAComponentOrAssetClassUnderAnotherName()
        {
            var declared = new Dictionary<string, List<(string file, string bases, bool top, bool abstractClass, bool partialClass)>>();
            foreach (var package in UnityEditor.PackageManager.PackageInfo.GetAllRegisteredPackages())
            {
                if (!package.name.StartsWith("com.twest.", StringComparison.Ordinal) || !Directory.Exists(package.resolvedPath)) continue;
                foreach (var file in Directory.EnumerateFiles(package.resolvedPath, "*.cs", SearchOption.AllDirectories))
                {
                    string relative = file.Substring(package.resolvedPath.Length).Replace('\\', '/');
                    if (relative.Contains("/Tests/") || relative.Contains("/Samples~/") || relative.Contains("/Documentation~/")) continue;
                    string text = File.ReadAllText(file);
                    foreach (Match m in s_Class.Matches(text))
                    {
                        string name = m.Groups["name"].Value;
                        string head = text.Substring(m.Index, m.Length);
                        if (!declared.TryGetValue(name, out var list)) declared[name] = list = new();
                        list.Add((file, m.Groups["bases"].Value, m.Groups["indent"].Value.Replace("\t", "    ").Length <= 4,
                                  Regex.IsMatch(head, @"\babstract\b"), Regex.IsMatch(head, @"\bpartial\b")));
                    }
                }
            }
            bool IsComponent(string name, HashSet<string> seen)
            {
                if (s_ComponentRoots.Contains(name)) return true;
                if (s_EditorOnly.Contains(name) || !seen.Add(name) || !declared.TryGetValue(name, out var list)) return false;
                foreach (var d in list)
                    foreach (var raw in d.bases.Split(','))
                    {
                        string b = raw.Trim().Split('.').Last();
                        int generic = b.IndexOf('<');
                        if (generic >= 0) b = b.Substring(0, generic);
                        if (s_EditorOnly.Contains(b)) return false;
                        if (IsComponent(b, seen)) return true;
                    }
                return false;
            }
            var wrong = new List<string>();
            foreach (var pair in declared)
                foreach (var d in pair.Value)
                {
                    if (!d.top || d.abstractClass || d.partialClass || Path.GetFileNameWithoutExtension(d.file) == pair.Key) continue;
                    if (IsComponent(pair.Key, new HashSet<string>())) wrong.Add($"{pair.Key} is in {Path.GetFileName(d.file)}");
                }
            Assert.IsEmpty(wrong, "Move each to <ClassName>.cs, or saved scenes lose the script:\n" + string.Join("\n", wrong));
        }
    }
}
