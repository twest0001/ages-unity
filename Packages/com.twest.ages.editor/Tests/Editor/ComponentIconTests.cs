// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using System.Reflection;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit.Tests
{
    /// <summary>Every AGES icon imports as a Texture2D, and the calls that build the Add Component list do not throw.
    /// A package installed from git is read-only, so an icon whose .meta lacks the texture importer block used to break the list
    /// with "InvalidCastException: Specified cast is not valid" in AssetPreview.GetMiniThumbnail.</summary>
    public sealed class ComponentIconTests
    {
        const string Prefix = "Packages/com.twest.";

        static string[] AgesPaths(string filter) => AssetDatabase.FindAssets(filter, new[] { "Packages" })
            .Select(AssetDatabase.GUIDToAssetPath).Where(p => p.StartsWith(Prefix, StringComparison.Ordinal)).ToArray();

        [Test]
        public void EveryIconPngImportsAsTexture2D()
        {
            var pngs = AgesPaths("t:Texture2D").Where(p => p.Contains("/Editor/Icons/")).ToArray();
            Assert.Greater(pngs.Length, 0);
            foreach (var p in AssetDatabase.FindAssets("", new[] { "Packages" }).Select(AssetDatabase.GUIDToAssetPath)
                         .Where(p => p.StartsWith(Prefix, StringComparison.Ordinal) && p.Contains("/Editor/Icons/") && p.EndsWith(".png")))
            {
                Assert.IsInstanceOf<TextureImporter>(AssetImporter.GetAtPath(p), p);
                Assert.IsInstanceOf<Texture2D>(AssetDatabase.LoadMainAssetAtPath(p), p);
                var meta = File.ReadAllText(Path.GetFullPath(p) + ".meta");
                StringAssert.Contains("TextureImporter:", meta, p + ".meta has no importer block");
            }
        }

        [Test]
        public void EveryIconAttributeLoadsAsTexture2D()
        {
            foreach (var asset in AgesPaths("t:MonoScript"))
            {
                var cls = AssetDatabase.LoadAssetAtPath<MonoScript>(asset)?.GetClass();
                if (cls == null) continue;
                foreach (IconAttribute a in cls.GetCustomAttributes(typeof(IconAttribute), false))
                {
                    var path = (string)typeof(IconAttribute).GetField("m_IconPath", BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(a);
                    if (string.IsNullOrEmpty(path) || !path.Contains("/")) continue;
                    Assert.IsInstanceOf<Texture2D>(AssetDatabase.LoadMainAssetAtPath(path), $"{cls.Name}: [Icon] {path}");
                }
            }
        }

        [Test]
        public void BuildingTheAddComponentListThrowsNothing()
        {
            foreach (var asset in AgesPaths("t:MonoScript"))
            {
                var script = AssetDatabase.LoadAssetAtPath<MonoScript>(asset);
                var cls = script != null ? script.GetClass() : null;
                if (cls == null || cls.IsAbstract) continue;
                if (!typeof(Component).IsAssignableFrom(cls) && !typeof(ScriptableObject).IsAssignableFrom(cls)) continue;
                Assert.DoesNotThrow(() => AssetPreview.GetMiniThumbnail(script), asset);
                Assert.DoesNotThrow(() => AssetPreview.GetMiniTypeThumbnail(cls), asset);
            }
        }
    }
}
