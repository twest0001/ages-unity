// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// Ring buffer of native log messages. AgesHost.DrainLog forwards loader and library
    /// records to the console as "[ages:&lt;system&gt;] text" (or "[ages] text"); this
    /// collects them for LogView. Cleared by a domain reload.
    /// </summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // registrations outlive Play sessions
    public static class AgesLogBuffer
    {
        public struct Entry
        {
            public DateTime Time;
            public LogType Type;
            public string System;
            public string Message;
            public int Seq;
        }

        static readonly List<Entry> s_Entries = new List<Entry>();
        static readonly HashSet<string> s_Systems = new HashSet<string>();
        static int s_Seq;

        public static event Action Changed;

        public static int Capacity
        {
            get => EditorPrefs.GetInt("Ages.LogCapacity", 2000);
            set => EditorPrefs.SetInt("Ages.LogCapacity", Mathf.Clamp(value, 100, 100000));
        }

        public static IReadOnlyList<Entry> Entries => s_Entries;
        public static IEnumerable<string> Systems => s_Systems;

        static AgesLogBuffer()
        {
            Application.logMessageReceived -= OnLog;
            Application.logMessageReceived += OnLog;
        }

        static void OnLog(string message, string stack, LogType type)
        {
            if (!TryParse(message, out string system, out string text)) return;
            Add(system, text, type);
        }

        /// <summary>"[ages:hsm] text" → ("hsm", "text"); "[ages] text" → ("ages", "text").</summary>
        public static bool TryParse(string message, out string system, out string text)
        {
            system = text = null;
            if (message == null || !message.StartsWith("[ages")) return false;
            int close = message.IndexOf(']');
            if (close < 0) return false;
            system = close > 6 && message[5] == ':' ? message.Substring(6, close - 6) : "ages";
            text = message.Length > close + 1 ? message.Substring(close + 1).TrimStart() : "";
            return true;
        }

        public static void Add(string system, string message, LogType type)
        {
            s_Entries.Add(new Entry { Time = DateTime.Now, Type = type, System = system, Message = message, Seq = ++s_Seq });
            s_Systems.Add(system);
            int over = s_Entries.Count - Capacity;
            if (over > 0) s_Entries.RemoveRange(0, over);
            Changed?.Invoke();
        }

        public static void Clear()
        {
            s_Entries.Clear();
            Changed?.Invoke();
        }
    }
}
