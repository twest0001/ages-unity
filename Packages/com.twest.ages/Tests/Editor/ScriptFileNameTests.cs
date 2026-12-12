// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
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
    }
}
