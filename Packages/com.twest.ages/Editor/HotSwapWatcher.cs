// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorTools
{
    /// <summary>
    /// Polls native/out/&lt;preset&gt;/ every 0.5 s and queues a swap when a loaded
    /// system's library has changed and then stayed unchanged for one more poll.
    /// In Edit Mode it also runs the queued swaps and drains the log; in Play Mode
    /// the PlayerLoop hook does that at the start of the frame.
    /// </summary>
    [InitializeOnLoad]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // an editor poller, independent of Play sessions
    public static class HotSwapWatcher
    {
        struct Seen { public (DateTime, long) loaded, last; }

        static readonly Dictionary<string, Seen> s_Seen = new Dictionary<string, Seen>();
        static double s_NextPoll;

        public static bool Enabled
        {
            get => EditorPrefs.GetBool("Ages.HotSwapWatch", true);
            set => EditorPrefs.SetBool("Ages.HotSwapWatch", value);
        }

        static HotSwapWatcher()
        {
            EditorApplication.update += Update;
            AssemblyReloadEvents.beforeAssemblyReload += () =>
            {
                foreach (var h in SystemHandle.All) h.Complete();
            };
        }

        static void Update()
        {
            if (!EditorApplication.isPlaying)
            {
                HotSwap.ProcessPending();
                AgesHost.DrainLog();
            }
            if (!Enabled || EditorApplication.timeSinceStartup < s_NextPoll || EditorApplication.isCompiling) return;
            s_NextPoll = EditorApplication.timeSinceStartup + 0.5;
            Poll();
        }

        static void Poll()
        {
            foreach (var h in SystemHandle.All)
            {
                if (!h.IsAttached) continue;
                var file = new FileInfo(SystemPaths.DevOutput(h.Name));
                if (!file.Exists) continue;
                var now = (file.LastWriteTimeUtc, file.Length);
                if (!s_Seen.TryGetValue(h.Name, out var seen))
                {
                    // First sight is the baseline: it is (or predates) what was loaded.
                    s_Seen[h.Name] = new Seen { loaded = now, last = now };
                    continue;
                }
                if (now != seen.loaded && now == seen.last && file.Length > 0)
                {
                    seen.loaded = now;
                    HotSwap.Request(h.Name, file.FullName);
                }
                seen.last = now;
                s_Seen[h.Name] = seen;
            }
        }

        [MenuItem("Tools/AGES/Swap Now")]
        static void SwapNow()
        {
            int n = 0;
            foreach (var h in SystemHandle.All)
                if (h.TryAttach()) { HotSwap.Request(h.Name); n++; }
            if (n == 0) Debug.Log("[ages] No AGES system is in use yet, so nothing to swap. A system's native library loads when a component that uses it is in the open scene or in Play mode. Window > AGES > Hub shows each library as on disk or loaded.");
        }
    }
}
