// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>Loads the AGES stylesheet and per-package UXML/USS. See docs/EDITOR-UX.md section 2.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesStyles
    {
        public const string PackageName = "com.twest.ages.editor";
        const string StyleFolder = "Packages/" + PackageName + "/Editor/Styles/";

        static readonly Dictionary<string, Object> s_Cache = new Dictionary<string, Object>();
        static readonly HashSet<string> s_Missing = new HashSet<string>();

        public static StyleSheet Common => LoadUss(PackageName, "Editor/Styles/Ages.uss");
        public static StyleSheet Dark => LoadUss(PackageName, "Editor/Styles/AgesDark.uss");
        public static StyleSheet Light => LoadUss(PackageName, "Editor/Styles/AgesLight.uss");

        /// <summary>
        /// Adds the AGES stylesheets and the .ages-root class. The skin follows the editor's
        /// unless <paramref name="dark"/> forces one (used by the batch screenshot tool).
        /// </summary>
        public static void Apply(VisualElement root, bool? dark = null)
        {
            bool d = dark ?? AgesWindow.s_ThemeOverride ?? EditorGUIUtility.isProSkin; // the override is set only by the batch screenshot tool
            root.AddToClassList("ages-root");
            root.EnableInClassList("ages-dark", d);
            root.EnableInClassList("ages-light", !d);
            Add(root, Common);
            Add(root, d ? Dark : Light);
        }

        static void Add(VisualElement root, StyleSheet sheet)
        {
            if (sheet != null && !root.styleSheets.Contains(sheet)) root.styleSheets.Add(sheet);
        }

        /// <summary>A USS file of a package, e.g. LoadUss("com.twest.ages.pcg", "Editor/UI/Debugger.uss").</summary>
        public static StyleSheet LoadUss(string package, string relativePath) => Load<StyleSheet>(package, relativePath);

        /// <summary>A UXML file of a package, e.g. LoadUxml("com.twest.ages.pcg", "Editor/UI/Debugger.uxml").</summary>
        public static VisualTreeAsset LoadUxml(string package, string relativePath) => Load<VisualTreeAsset>(package, relativePath);

        static T Load<T>(string package, string relativePath) where T : Object
        {
            string path = $"Packages/{package}/{relativePath}";
            if (s_Cache.TryGetValue(path, out var cached) && cached != null) return (T)cached;
            var asset = AssetDatabase.LoadAssetAtPath<T>(path);
            if (asset == null)
            {
                if (s_Missing.Add(path)) Debug.LogWarning($"[ages] editor UI file not found: {path}");
                return null;
            }
            s_Cache[path] = asset;
            return asset;
        }

        /// <summary>Unity's built-in editor icon by name (e.g. "console.warnicon.sml"), or null.</summary>
        public static Texture Icon(string name)
        {
            var content = EditorGUIUtility.IconContent(name);
            return content?.image;
        }
    }
}
