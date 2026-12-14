// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEngine;

namespace Ages.Sky.Editor
{
    /// <summary>
    /// Fails a player build when an AGES Sky shader did not compile. Unity logs a shader that fails or times out in
    /// the build's shader compiler and still ships the player, with the shader unsupported: that player draws no
    /// sky, clouds or fog. This listens to the log for the whole build and also reads the build report's messages.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // only alive between pre- and post-process of one build
    public sealed class SkyShaderBuildGuard : IPreprocessBuildWithReport, IPostprocessBuildWithReport
    {
        public int callbackOrder => 0;

        static readonly List<string> s_Failures = new List<string>();
        static readonly object s_Lock = new object();
        static bool s_Listening;

        static readonly string[] s_SkyShaders = { "Hidden/AGES/Sky/", "com.twest.ages.sky/Shaders/" };
        static readonly string[] s_FailureWords =
        {
            "Compiler timed out", "IPC Exception", "Shader error", "failed to compile", "is not supported",
            "compilation failed",
        };

        public void OnPreprocessBuild(BuildReport report)
        {
            lock (s_Lock) s_Failures.Clear();
            if (!s_Listening)
            {
                Application.logMessageReceivedThreaded += OnLog;
                s_Listening = true;
            }
        }

        public void OnPostprocessBuild(BuildReport report)
        {
            Stop();
            var failures = new List<string>();
            lock (s_Lock)
            {
                failures.AddRange(s_Failures);
                s_Failures.Clear();
            }
            foreach (var step in report.steps)
                foreach (var m in step.messages)
                    if (IsSkyShaderFailure(m.content, m.type) && !failures.Contains(First(m.content))) failures.Add(First(m.content));
            if (failures.Count > 0)
                throw new BuildFailedException(
                    "AGES Sky: a sky shader did not compile, so this player would have no sky, clouds or fog. " +
                    "Fix the shader (or raise UNITY_SHADER_COMPILER_TASK_TIMEOUT_MINUTES if the compiler timed out) and build again:\n  " +
                    string.Join("\n  ", failures));
        }

        static void Stop()
        {
            if (!s_Listening) return;
            Application.logMessageReceivedThreaded -= OnLog;
            s_Listening = false;
        }

        static void OnLog(string message, string stackTrace, LogType type)
        {
            if (!IsSkyShaderFailure(message, type)) return;
            lock (s_Lock)
            {
                var line = First(message);
                if (!s_Failures.Contains(line)) s_Failures.Add(line);
            }
        }

        /// <summary>True for a log message that says an AGES Sky shader failed or timed out in the compiler.</summary>
        public static bool IsSkyShaderFailure(string message, LogType type)
        {
            if (string.IsNullOrEmpty(message) || type == LogType.Log) return false;
            bool sky = false;
            foreach (var s in s_SkyShaders) sky |= message.Contains(s);
            if (!sky) return false;
            foreach (var w in s_FailureWords)
                if (message.IndexOf(w, System.StringComparison.OrdinalIgnoreCase) >= 0) return true;
            return false;
        }

        // The compiler's messages carry its last 50 log lines: keep the line that names the shader and the failure.
        static string First(string message)
        {
            foreach (var line in message.Split('\n'))
                if (IsSkyShaderFailure(line, LogType.Error)) return line.Trim();
            var nl = message.IndexOf('\n');
            return (nl < 0 ? message : message.Substring(0, nl)).Trim();
        }
    }
}
