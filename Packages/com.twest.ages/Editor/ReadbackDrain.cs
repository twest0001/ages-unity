// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine.Rendering;

namespace Ages.EditorTools
{
    /// <summary>
    /// Finishes every GPU readback before the editor enters or leaves Play mode and
    /// before a script reload. Renderers (virtual geometry's feedback, statistics) ask
    /// for readbacks every frame; a request still pending when Play mode starts
    /// without a domain reload never completes, and Unity then reports its buffers as
    /// "Leak Detected : Persistent allocates N individual allocations" at the next
    /// script reload.
    /// </summary>
    static class ReadbackDrain
    {
        [InitializeOnLoadMethod]
        static void Hook()
        {
            EditorApplication.playModeStateChanged -= OnPlayModeChanged;
            EditorApplication.playModeStateChanged += OnPlayModeChanged;
            AssemblyReloadEvents.beforeAssemblyReload -= Drain;
            AssemblyReloadEvents.beforeAssemblyReload += Drain;
        }

        static void OnPlayModeChanged(PlayModeStateChange change)
        {
            if (change == PlayModeStateChange.ExitingEditMode || change == PlayModeStateChange.ExitingPlayMode) Drain();
        }

        static void Drain() => AsyncGPUReadback.WaitAllRequests();
    }
}
