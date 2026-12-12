// Lets several batch validators run in one editor session: each ends through Exit, which either quits the editor
// (validator run on its own) or hands over to the chain runner.
using System;
using UnityEditor;
using UnityEngine;

namespace VirtualGeometry.EditorTools
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGValidationExit
    {
        /// <summary>Set by a chain runner: receives (validator name, exit code) instead of the editor quitting.</summary>
        public static Action<string, int> Chain;

        public static void Exit(string validator, int code, bool onlyInBatchMode = false)
        {
            if (Chain != null) { Chain(validator, code); return; }
            if (!onlyInBatchMode || Application.isBatchMode) EditorApplication.Exit(code);
        }
    }
}
