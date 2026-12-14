// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using Ages.EditorKit;
using Ages.Sky.Components;
using UnityEditor;
using UnityEngine;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Finds materials the sky's fog composite does not reach. The composite runs after the skybox and before
    /// transparents, so anything drawn in render queue <see cref="FirstLateQueue"/> or later (transparents, and
    /// opaque-looking shaders such as terrain pushed past the opaque range) is drawn unfogged unless its shader
    /// applies the fog itself with Shaders/Unity/AgesSkyFog.hlsl (HLSL include or Shader Graph custom function).
    /// Unfogged late materials show as hard, crisp shapes against fogged surroundings.
    /// </summary>
    public static class SkyLateFogCheck
    {
        /// <summary>First render queue drawn after the fog composite.</summary>
        public const int FirstLateQueue = 2501;
        /// <summary>The file a late material's shader has to use.</summary>
        public const string FogInclude = "Packages/com.twest.ages.sky/Shaders/Unity/AgesSkyFog.hlsl";

        // Screen-space and editor shaders that are not in the world: no fog expected.
        static readonly string[] s_IgnoredPrefixes = { "Hidden/", "UI/", "TextMeshPro/", "GUI/" };

        static readonly Dictionary<Shader, bool> s_Cache = new Dictionary<Shader, bool>();
        static readonly Regex s_Include = new Regex("#\\s*include\\s+\"([^\"]+)\"", RegexOptions.Compiled);
        static readonly Regex s_Uses = new Regex("AgesSkyFog\\.hlsl|AgesSkyApplyFog\\s*\\(|AgesSkyFogAt\\s*\\(|AgesSkyFog_(float|half)", RegexOptions.Compiled);

        /// <summary>One material drawn after the fog without applying it, and an example renderer using it.</summary>
        public readonly struct Finding
        {
            public readonly Material Material;
            public readonly Renderer Renderer;
            public readonly string Reason;
            public Finding(Material material, Renderer renderer, string reason) { Material = material; Renderer = renderer; Reason = reason; }
            public override string ToString() => $"{Material.name} ({Material.shader.name}, queue {Material.renderQueue}): {Reason}";
        }

        /// <summary>The unfogged late materials of the given renderers, each once.</summary>
        public static List<Finding> Find(IEnumerable<Renderer> renderers)
        {
            var found = new List<Finding>();
            var seen = new HashSet<Material>();
            foreach (var r in renderers)
            {
                if (r == null || !r.enabled || !r.gameObject.activeInHierarchy) continue;
                foreach (var m in r.sharedMaterials)
                {
                    if (m == null || !seen.Add(m)) continue;
                    var reason = Problem(m);
                    if (reason != null) found.Add(new Finding(m, r, reason));
                }
            }
            return found;
        }

        /// <summary>The unfogged late materials of every loaded scene.</summary>
        public static List<Finding> FindInOpenScenes() =>
            Find(Object.FindObjectsByType<Renderer>(FindObjectsInactive.Exclude));

        /// <summary>Why this material misses the fog, or null when it is fine.</summary>
        public static string Problem(Material m)
        {
            if (m == null || m.shader == null || m.renderQueue < FirstLateQueue) return null;
            string name = m.shader.name;
            foreach (var p in s_IgnoredPrefixes)
                if (name.StartsWith(p, System.StringComparison.Ordinal)) return null;
            if (UsesSkyFog(m.shader)) return null;
            string path = AssetDatabase.GetAssetPath(m.shader);
            bool readable = path.EndsWith(".shader") || path.EndsWith(".shadergraph");
            return readable
                ? $"drawn after the fog composite and its shader does not use AgesSkyFog.hlsl"
                : $"drawn after the fog composite with a built-in shader that cannot apply the AGES fog";
        }

        /// <summary>True when the shader's source (a .shader with its local includes, or a Shader Graph) uses AgesSkyFog.hlsl.</summary>
        public static bool UsesSkyFog(Shader shader)
        {
            if (shader == null) return false;
            if (s_Cache.TryGetValue(shader, out bool cached)) return cached;
            string path = AssetDatabase.GetAssetPath(shader);
            bool uses = false;
            string file = Resolve(path);
            if (file != null && (path.EndsWith(".shadergraph") || path.EndsWith(".shadersubgraph")))
                uses = File.Exists(file) && File.ReadAllText(file).Contains("AgesSkyFog");
            else if (file != null && path.EndsWith(".shader"))
                uses = SourceUsesSkyFog(file, new HashSet<string>());
            s_Cache[shader] = uses;
            return uses;
        }

        /// <summary>Forgets what was read, after shaders changed.</summary>
        public static void ClearCache() => s_Cache.Clear();

        /// <summary>True when HLSL/ShaderLab text uses the AGES fog, directly or through one of its includes.</summary>
        public static bool TextUsesSkyFog(string text, string directory, HashSet<string> visited)
        {
            if (string.IsNullOrEmpty(text)) return false;
            if (s_Uses.IsMatch(text)) return true;
            foreach (Match match in s_Include.Matches(text))
            {
                string include = match.Groups[1].Value;
                // Engine and package libraries other than the sky's never apply it; skip what cannot be found.
                if (include.StartsWith("Packages/com.unity.")) continue;
                string file = include.StartsWith("Packages/") || include.StartsWith("Assets/")
                    ? Resolve(include)
                    : directory != null ? Path.GetFullPath(Path.Combine(directory, include)) : null;
                if (file == null) continue;
                if (!visited.Add(file) || !File.Exists(file)) continue;
                if (SourceUsesSkyFog(file, visited)) return true;
            }
            return false;
        }

        /// <summary>A project path (Assets/... or Packages/name/...) on disk, wherever the package lives; null if unknown.</summary>
        static string Resolve(string projectPath)
        {
            if (string.IsNullOrEmpty(projectPath)) return null;
            if (projectPath.StartsWith("Packages/"))
            {
                var info = UnityEditor.PackageManager.PackageInfo.FindForAssetPath(projectPath);
                if (info == null) return null;
                string rest = projectPath.Substring(("Packages/" + info.name).Length).TrimStart('/');
                return Path.GetFullPath(Path.Combine(info.resolvedPath, rest));
            }
            return projectPath.StartsWith("Assets/") ? Path.GetFullPath(projectPath) : null;
        }

        static bool SourceUsesSkyFog(string file, HashSet<string> visited)
        {
            visited.Add(Path.GetFullPath(file));
            string text;
            try { text = File.ReadAllText(file); }
            catch (IOException) { return false; }
            return TextUsesSkyFog(text, Path.GetDirectoryName(file), visited);
        }

        /// <summary>The issue on the height fog's inspector, when the scene has unfogged late materials.</summary>
        public static IEnumerable<AgesIssue> For(AgesHeightFog fog)
        {
            if (fog == null || !fog.isActiveAndEnabled) yield break;
            var found = FindInOpenScenes();
            if (found.Count == 0) yield break;
            string names = string.Join(", ", found.Take(3).Select(f => f.Material.name)) + (found.Count > 3 ? $" and {found.Count - 3} more" : "");
            yield return AgesIssue.Warning(
                $"{found.Count} material(s) drawn after the fog (render queue {FirstLateQueue} or later) do not apply it and show unfogged: {names}. " +
                "Apply the fog in their shader with AgesSkyFog.hlsl (see the sky README), or fade them yourself.", found[0].Material)
                .WithFix("List them", () => Report(found));
        }

        [MenuItem("Tools/AGES/Sky/Find Materials Without Fog")]
        static void FindMenu()
        {
            ClearCache();
            Report(FindInOpenScenes());
        }

        static void Report(List<Finding> found)
        {
            if (found.Count == 0)
            {
                Debug.Log("AGES Sky: every material drawn after the fog applies it.");
                return;
            }
            foreach (var f in found)
                Debug.LogWarning("AGES Sky: " + f, f.Renderer);
        }
    }
}
