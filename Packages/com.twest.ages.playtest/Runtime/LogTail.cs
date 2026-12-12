// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Text;
using UnityEngine;

namespace Ages.Playtest
{
    /// <summary>Keeps the last lines of the game log in memory so a bug report can include them.</summary>
    public static class LogTail
    {
        const int MaxLines = 400;
        static readonly object s_lock = new object();
        static readonly LinkedList<string> s_lines = new LinkedList<string>();
        static bool s_installed;
        static DateTime s_start;

        public static void Install()
        {
            if (s_installed) return;
            s_installed = true;
            s_start = DateTime.UtcNow;
            Application.logMessageReceivedThreaded += OnLog;
        }

        public static void Uninstall()
        {
            if (!s_installed) return;
            Application.logMessageReceivedThreaded -= OnLog;
            s_installed = false;
        }

        static void OnLog(string condition, string stack, LogType type)
        {
            var sb = new StringBuilder(160);
            sb.Append('[').Append((DateTime.UtcNow - s_start).TotalSeconds.ToString("0.0")).Append("s] ").Append(type).Append(": ").Append(condition);
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert)
            {
                if (!string.IsNullOrEmpty(stack))
                {
                    var lines = stack.Split('\n');
                    for (int i = 0; i < Math.Min(lines.Length, 6); i++) sb.Append("\n    ").Append(lines[i].Trim());
                }
            }
            lock (s_lock)
            {
                s_lines.AddLast(sb.ToString());
                while (s_lines.Count > MaxLines) s_lines.RemoveFirst();
            }
        }

        /// <summary>The last lines, with the user name and home folder removed.</summary>
        public static string Text(int maxLines = MaxLines)
        {
            string[] copy;
            lock (s_lock) { copy = new string[s_lines.Count]; s_lines.CopyTo(copy, 0); }
            int from = Math.Max(0, copy.Length - maxLines);
            var sb = new StringBuilder();
            for (int i = from; i < copy.Length; i++) sb.AppendLine(copy[i]);
            return Redactor.Scrub(sb.ToString());
        }

        public static void Clear() { lock (s_lock) s_lines.Clear(); }
    }
}
