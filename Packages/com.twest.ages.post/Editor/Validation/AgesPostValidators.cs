// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEditor.Rendering;
using UnityEngine;

namespace Ages.Post.Editor
{
    /// <summary>
    /// -executeMethod Ages.Post.Editor.AgesPostValidators.RunAll prints one
    /// PASS or FAIL line per check and throws if any failed.
    /// </summary>
    public static unsafe class AgesPostValidators
    {
        [MenuItem("Tools/AGES/Post/Run Validators")]
        public static void RunAll()
        {
            var failures = new List<string>();
            Check(failures, "library", Library);
            Check(failures, "exposure-shader", ExposureShader);
            Check(failures, "dof-shaders-compile", DepthOfFieldShaders);
            Check(failures, "default-bloom-kernel", DefaultBloomKernel);
            Check(failures, "dof-focus-plane", AgesPostGpuChecks.DepthOfFieldFocusPlane);
            Check(failures, "dof-blurs-out-of-focus", AgesPostGpuChecks.DepthOfFieldBlursOutOfFocus);
            Check(failures, "dof-keeps-focused-subject", AgesPostGpuChecks.DepthOfFieldKeepsFocusedSubject);
            Check(failures, "dof-scatter-sprite", AgesPostGpuChecks.DepthOfFieldScatterSprite);
            Check(failures, "dof-bokeh-shape", AgesPostGpuChecks.DepthOfFieldBokehShape);
            Check(failures, "dof-squeeze", AgesPostGpuChecks.DepthOfFieldSqueeze);
            Check(failures, "dof-swirl", AgesPostGpuChecks.DepthOfFieldSwirl);
            Check(failures, "dof-scatter-occlusion", AgesPostGpuChecks.DepthOfFieldScatterOcclusion);
            Check(failures, "dof-foreground-hole-filling", AgesPostGpuChecks.DepthOfFieldForegroundHoleFilling);
            Check(failures, "dof-barrel", AgesPostGpuChecks.DepthOfFieldBarrel);
            Check(failures, "exposure-first-frame", AgesPostGpuChecks.ExposureFirstFrameMatchesSettled);
            Check(failures, "exposure-snap", AgesPostGpuChecks.ExposureSnapJumpsToTarget);
            Check(failures, "bloom-transform-round-trip", AgesPostGpuChecks.BloomTransformRoundTrip);
            Check(failures, "bloom-spreads-and-keeps-energy", AgesPostGpuChecks.BloomSpreadsAndKeepsEnergy);
            Check(failures, "bloom-off-is-identity", AgesPostGpuChecks.BloomOffIsIdentity);
            if (failures.Count > 0)
                throw new InvalidOperationException("[ages:post] validators failed: " + string.Join(", ", failures));
        }

        static void Check(List<string> failures, string name, Func<string> check)
        {
            string error;
            try { error = check(); }
            catch (Exception e) { error = e.Message; }
            if (error == null) Debug.Log($"[ages:post] PASS {name}");
            else
            {
                Debug.LogError($"[ages:post] FAIL {name}: {error}");
                failures.Add(name);
            }
        }

        static string Library()
        {
            if (!PostSystem.TryGet(out var api, out var ctx)) return PostSystem.Error ?? "the library did not open";
            float ev;
            if (api.camera_ev100(ctx, 1f, 1f, 100f, &ev) < 0 || Mathf.Abs(ev) > 1e-4f) return "camera_ev100(1, 1, 100) is not 0";
            return null;
        }

        // Compute errors can pass silently, so every kernel is compiled on request.
        static string ExposureShader()
        {
            var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(
                "Packages/com.twest.ages.post/Shaders/Unity/AgesPostExposure.compute");
            if (shader == null) return "the shader is missing";
            foreach (var message in ShaderUtil.GetComputeShaderMessages(shader))
                if (message.severity == ShaderCompilerMessageSeverity.Error) return message.message;
            foreach (var kernel in new[] { "ClearHistogram", "Histogram", "Adapt", "Apply", "ClearGrid", "BuildGrid",
                         "BlurSetup", "BlurX", "BlurY" })
                if (!shader.HasKernel(kernel)) return "no kernel " + kernel;
            return null;
        }

        // Compute and shader errors can pass silently, so the messages are read on request.
        static string DepthOfFieldShaders()
        {
            var compute = AssetDatabase.LoadAssetAtPath<ComputeShader>("Packages/com.twest.ages.post/Shaders/Unity/AgesPostDof.compute");
            if (compute == null) return "the depth of field compute shader is missing";
            foreach (var message in ShaderUtil.GetComputeShaderMessages(compute))
                if (message.severity == ShaderCompilerMessageSeverity.Error) return message.message + " (" + message.file + ":" + message.line + ")";
            foreach (var kernel in new[] { "Setup", "TileClear", "TileFlatten", "TileDilate", "BuildBokehTables", "ScatterClear", "ScatterSelect",
                         "ScatterArgs", "GatherForeground", "GatherBackground", "GatherHoleFilling", "Postfilter", "Recombine" })
                if (!compute.HasKernel(kernel)) return "no kernel " + kernel;
            var scatter = AssetDatabase.LoadAssetAtPath<Shader>("Packages/com.twest.ages.post/Shaders/Unity/AgesPostDofScatter.shader");
            if (scatter == null) return "the scatter shader is missing";
            foreach (var message in ShaderUtil.GetShaderMessages(scatter))
                if (message.severity == ShaderCompilerMessageSeverity.Error) return message.message + " (" + message.file + ":" + message.line + ")";
            return null;
        }

        static string DefaultBloomKernel()
        {
            var texture = AssetDatabase.LoadAssetAtPath<Texture2D>("Packages/com.twest.ages.post/Textures/AgesDefaultBloomKernel.exr");
            if (texture == null) return "the default bloom kernel image is missing";
            if (texture.width < 64 || texture.height < 64) return "the default bloom kernel image is too small";
            var set = new Ages.Post.Rendering.PostShaderSet();
            set.Assign();
            if (set.defaultBloomKernel != texture) return "the shader set does not pick up the default kernel";
            return null;
        }
    }
}
