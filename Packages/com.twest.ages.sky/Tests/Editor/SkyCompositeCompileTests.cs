// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using Ages.Sky.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.Rendering;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Tests
{
    /// <summary>
    /// Every variant of the composite passes compiles for Vulkan with Unity's compiler, within a time budget.
    /// The clouds pass once took about ten minutes per variant and timed out in a player build, which then
    /// shipped without a sky.
    /// </summary>
    public class SkyCompositeCompileTests
    {
        const string ShaderName = "Hidden/AGES/Sky/Composite";
        const double BudgetSeconds = 90.0;

        [TestCase("AgesSkySky")]
        [TestCase("AgesSkyFog")]
        [TestCase("AgesSkyClouds")]
        public void PassCompilesForVulkanWithinBudget(string passName)
        {
            var shader = Shader.Find(ShaderName);
            Assert.IsNotNull(shader, ShaderName);
            var data = ShaderUtil.GetShaderData(shader);
            var sub = data.GetSerializedSubshader(0);
            int passIndex = -1;
            for (int i = 0; i < sub.PassCount; i++)
                if (sub.GetPass(i).Name == passName) passIndex = i;
            Assert.GreaterOrEqual(passIndex, 0, $"pass {passName}");
            var pass = sub.GetPass(passIndex);
            var id = new PassIdentifier(0, (uint)passIndex);

            var report = new List<string>();
            double worst = 0.0;
            foreach (var stage in new[] { ShaderType.Vertex, ShaderType.Fragment })
            {
                // The pass's own keywords; Unity's built-in ones (XR stereo) would only multiply the run.
                var keywords = ShaderUtil.GetPassKeywords(shader, id, stage).Select(k => k.name).Where(k => k.StartsWith("AGES_")).Distinct().ToArray();
                int combos = 1 << keywords.Length;
                for (int mask = 0; mask < combos; mask++)
                {
                    var on = keywords.Where((k, i) => (mask & (1 << i)) != 0).ToArray();
                    var watch = Stopwatch.StartNew();
                    var result = pass.CompileVariant(stage, on, ShaderCompilerPlatform.Vulkan, BuildTarget.StandaloneLinux64);
                    double s = watch.Elapsed.TotalSeconds;
                    worst = System.Math.Max(worst, s);
                    var errors = result.Messages.Where(m => m.severity == ShaderCompilerMessageSeverity.Error).Select(m => m.message).ToArray();
                    report.Add($"{passName} {stage} [{string.Join(" ", on)}] {s:F1} s {(result.Success ? "ok" : "FAILED " + string.Join("; ", errors))}");
                    Assert.IsTrue(result.Success, report[report.Count - 1]);
                    Assert.Less(s, BudgetSeconds, report[report.Count - 1]);
                }
            }
            UnityEngine.Debug.Log($"SKY-COMPILE {passName}: worst {worst:F1} s\n" + string.Join("\n", report));
        }

        [Test]
        public void BuildGuardCatchesTheTimedOutCloudsPass()
        {
            // The message the 2026-12-14 player build logged, then shipped without a sky.
            const string ipc = "Shader Compiler IPC Exception: Terminating shader compiler processLast 50 lines from the compiler log:\n" +
                "Cmd: compileSnippet\n  insize=1127 file=Packages/com.twest.ages.sky/Shaders/Unity/AgesSkyComposite.shader name=Hidden/AGES/Sky/Composite pass=AgesSkyClouds\n" +
                "Shader compiler: Compile Hidden/AGES/Sky/Composite - AgesSkyClouds, Vertex Program: Compiler timed out.";
            Assert.IsTrue(SkyShaderBuildGuard.IsSkyShaderFailure(ipc, LogType.Error));
            Assert.IsTrue(SkyShaderBuildGuard.IsSkyShaderFailure("Shader error in 'Hidden/AGES/Sky/Composite': undeclared identifier", LogType.Error));
            Assert.IsTrue(SkyShaderBuildGuard.IsSkyShaderFailure("Shader Hidden/AGES/Sky/Composite shader is not supported on this GPU", LogType.Warning));
            Assert.IsFalse(SkyShaderBuildGuard.IsSkyShaderFailure("Shader error in 'Universal Render Pipeline/Lit': x", LogType.Error), "other shaders are not the sky's");
            Assert.IsFalse(SkyShaderBuildGuard.IsSkyShaderFailure("Compiling shader \"Hidden/AGES/Sky/Composite\"", LogType.Log), "progress lines");
        }
    }
}
