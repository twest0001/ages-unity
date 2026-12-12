// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEditor.Rendering;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Compiles every kernel of the sky shader sources with Unity's compilers
    /// for Vulkan and Direct3D 11. Entry points are found the same way as
    /// scripts/check_sky_shaders.sh finds them: functions after [numthreads],
    /// "// AGES-ENTRY vs|ps" lines, and one extra build per "// AGES-VARIANT" line.
    ///
    /// Batch: -batchmode -quit -executeMethod Ages.Sky.Editor.ShaderChecks.RunAll
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class ShaderChecks
    {
        const string PackageRoot = "Packages/com.twest.ages.sky";
        const string TempFolder = "Assets/AgesSkyShaderChecksTemp";

        static readonly Regex Kernel = new Regex(@"\[numthreads\([^\]]*\)\]\s*void\s+(\w+)\s*\(");
        static readonly Regex Graphics = new Regex(@"//\s*AGES-ENTRY\s+(vs|ps)\s*\r?\n[^(\r\n]*?(\w+)\s*\(");
        static readonly Regex Variant = new Regex(@"^//\s*AGES-VARIANT\s+(.+)$", RegexOptions.Multiline);

        class Source
        {
            public string AssetPath;
            public List<string> Kernels;
            public string Vertex;
            public List<string> Pixels;
            public List<string[]> Variants; // each: "NAME=VALUE" defines
        }

        [MenuItem("Tools/AGES/Sky/Check Shaders")]
        public static void RunAll()
        {
            var failures = new List<string>();
            int compiled = 0;
            try
            {
                Directory.CreateDirectory(TempFolder);
                CheckTheCheck(failures);
                var sources = FindSources();
                compiled += CheckGraphics(sources, failures);
                compiled += CheckCompute(sources, failures);
            }
            catch (Exception e)
            {
                failures.Add(e.ToString());
            }
            finally
            {
                AssetDatabase.DeleteAsset(TempFolder);
            }

            if (compiled == 0)
                failures.Add("nothing was compiled");
            foreach (var failure in failures)
                Debug.LogError("sky shader check: " + failure);
            Debug.Log(failures.Count == 0
                ? $"AGES-PASS sky shaders unity ({compiled} compiles)"
                : $"AGES-FAIL sky shaders unity ({failures.Count} failures, {compiled} compiles)");
            if (Application.isBatchMode && failures.Count > 0)
                EditorApplication.Exit(1);
        }

        static List<Source> FindSources()
        {
            var root = Path.GetFullPath(PackageRoot);
            var result = new List<Source>();
            foreach (var path in Directory.GetFiles(root, "*.hlsl", SearchOption.AllDirectories).OrderBy(p => p))
            {
                var text = File.ReadAllText(path);
                var source = new Source
                {
                    AssetPath = PackageRoot + path.Substring(root.Length).Replace('\\', '/'),
                    Kernels = Kernel.Matches(text).Cast<Match>().Select(m => m.Groups[1].Value).ToList(),
                    Vertex = Graphics.Matches(text).Cast<Match>()
                        .Where(m => m.Groups[1].Value == "vs").Select(m => m.Groups[2].Value).FirstOrDefault(),
                    Pixels = Graphics.Matches(text).Cast<Match>()
                        .Where(m => m.Groups[1].Value == "ps").Select(m => m.Groups[2].Value).ToList(),
                    Variants = new List<string[]> { new string[0] }
                };
                if (source.Kernels.Count == 0 && source.Vertex == null && source.Pixels.Count == 0)
                    continue;
                foreach (Match m in Variant.Matches(text))
                    source.Variants.Add(m.Groups[1].Value.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries));
                result.Add(source);
            }
            return result;
        }

        static string Defines(string[] variant)
        {
            return string.Concat(variant.Select(d => "#define " + d.Replace('=', ' ') + "\n"));
        }

        static string Label(Source source, string[] variant, string entry, string api)
        {
            return $"{source.AssetPath} {entry} {string.Join(" ", variant)} [{api}]";
        }

        // ---- compiling ------------------------------------------------------------

        static readonly (string name, GraphicsDeviceType device, ShaderCompilerPlatform platform, BuildTarget target)[] Apis =
        {
            ("Vulkan", GraphicsDeviceType.Vulkan, ShaderCompilerPlatform.Vulkan, BuildTarget.StandaloneLinux64),
            ("D3D11", GraphicsDeviceType.Direct3D11, ShaderCompilerPlatform.D3D, BuildTarget.StandaloneWindows64)
        };

        static int assetIndex;

        // Compiles every kernel of a compute source for every API. The console
        // shows import errors but ShaderUtil.GetComputeShaderMessages does not
        // return them, so this uses the editor's per-kernel variant compiler.
        static int CompileCompute(string code, IList<string> kernels, string label, List<string> failures)
        {
            var compile = typeof(ShaderUtil).GetMethod("CompileComputeShaderVariant",
                BindingFlags.Static | BindingFlags.NonPublic);
            if (compile == null)
            {
                failures.Add("ShaderUtil.CompileComputeShaderVariant is gone; this Unity needs another compute check");
                return 0;
            }

            var path = $"{TempFolder}/Compute{assetIndex++}.compute";
            File.WriteAllText(path, string.Concat(kernels.Select(k => $"#pragma kernel {k}\n")) + code);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);

            int compiled = 0;
            for (int kernel = 0; kernel < kernels.Count; kernel++)
            {
                foreach (var api in Apis)
                {
                    var info = (ShaderData.VariantCompileInfo)compile.Invoke(null,
                        new object[] { shader, kernel, new string[0], api.device, api.target });
                    compiled++;
                    Record(info, info.ShaderData != null && info.ShaderData.Length > 0,
                        $"{label} {kernels[kernel]} [{api.name}]", failures);
                }
            }
            return compiled;
        }

        static int CompileGraphics(string body, string vertex, string pixel, string label, List<string> failures)
        {
            var path = $"{TempFolder}/Graphics{assetIndex}.shader";
            File.WriteAllText(path,
                $"Shader \"Hidden/AgesSkyCheck/{assetIndex++}\"\n{{\n SubShader {{ Pass {{\n HLSLPROGRAM\n" +
                $"#pragma target 5.0\n#pragma vertex {vertex}\n#pragma fragment {pixel}\n{body} ENDHLSL\n }} }}\n}}\n");
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            var pass = ShaderUtil.GetShaderData(AssetDatabase.LoadAssetAtPath<Shader>(path)).GetSubshader(0).GetPass(0);

            int compiled = 0;
            foreach (var api in Apis)
            {
                foreach (var stage in new[] { ShaderType.Vertex, ShaderType.Fragment })
                {
                    var info = pass.CompileVariant(stage, new string[0], api.platform, api.target);
                    compiled++;
                    // For Vulkan both stages are one program, held by the vertex result.
                    bool hasCode = (api.platform == ShaderCompilerPlatform.Vulkan && stage == ShaderType.Fragment) ||
                                   (info.ShaderData != null && info.ShaderData.Length > 0);
                    Record(info, hasCode, $"{label} {stage} [{api.name}]", failures);
                }
            }
            return compiled;
        }

        static void Record(ShaderData.VariantCompileInfo info, bool hasCode, string label, List<string> failures)
        {
            var errors = (info.Messages ?? new ShaderMessage[0])
                .Where(m => m.severity == ShaderCompilerMessageSeverity.Error)
                .Select(m => $"{m.file}({m.line}): {m.message}").Distinct().ToList();
            if (!info.Success || !hasCode || errors.Count > 0)
                failures.Add(label + "\n  " + (errors.Count > 0 ? string.Join("\n  ", errors) : "no compiled code"));
        }

        // A broken kernel and a broken shader must be rejected for every API, or
        // a pass of this check would mean nothing.
        static void CheckTheCheck(List<string> failures)
        {
            var compute = new List<string>();
            CompileCompute("[numthreads(1,1,1)]\nvoid Broken()\n{\n#error ages-self-test-expected\n}\n",
                new[] { "Broken" }, "self-test compute", compute);
            var graphics = new List<string>();
            CompileGraphics("#error ages-self-test-expected\n", "V", "P", "self-test graphics", graphics);

            foreach (var api in Apis)
            {
                if (!compute.Any(f => f.Contains($"[{api.name}]")))
                    failures.Add($"self-test: a broken compute kernel passed for {api.name}");
                if (!graphics.Any(f => f.Contains($"[{api.name}]")))
                    failures.Add($"self-test: a broken shader passed for {api.name}");
            }
        }

        // ---- the sources ----------------------------------------------------------

        static int CheckGraphics(List<Source> sources, List<string> failures)
        {
            const string fallbackVertex = "AgesSkyCheckVS";
            const string fallbackPixel = "AgesSkyCheckPS";
            int compiled = 0;
            foreach (var source in sources.Where(s => s.Vertex != null || s.Pixels.Count > 0))
            {
                foreach (var variant in source.Variants)
                {
                    // A vertex-only file still needs a pixel shader and the reverse.
                    foreach (var pixel in source.Pixels.Count > 0 ? source.Pixels : new List<string> { fallbackPixel })
                    {
                        var body = Defines(variant) + $"#include \"{source.AssetPath}\"\n";
                        if (source.Vertex == null)
                            body += $"float4 {fallbackVertex}(uint id : SV_VertexID) : SV_Position {{ return float4(0, 0, 0, 1); }}\n";
                        if (pixel == fallbackPixel)
                            body += $"float4 {fallbackPixel}() : SV_Target0 {{ return 0; }}\n";
                        var vertex = source.Vertex ?? fallbackVertex;
                        compiled += CompileGraphics(body, vertex, pixel,
                            $"{source.AssetPath} {vertex}/{pixel} {string.Join(" ", variant)}", failures);
                    }
                }
            }
            return compiled;
        }

        static int CheckCompute(List<Source> sources, List<string> failures)
        {
            int compiled = 0;
            foreach (var source in sources.Where(s => s.Kernels.Count > 0))
            {
                foreach (var variant in source.Variants)
                {
                    compiled += CompileCompute(Defines(variant) + $"#include \"{source.AssetPath}\"\n", source.Kernels,
                        $"{source.AssetPath} {string.Join(" ", variant)}", failures);
                }
            }
            return compiled;
        }
    }
}
