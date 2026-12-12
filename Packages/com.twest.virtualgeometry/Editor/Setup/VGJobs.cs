// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using UnityEditor;

namespace VirtualGeometry.EditorTools
{
    /// <summary>
    /// Runs a conversion one step per editor update, so the editor stays usable, with a progress entry in
    /// Window > Background Tasks that can be cancelled.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGJobs
    {
        static IEnumerator s_Steps;
        static int s_Progress = -1;
        static bool s_Cancel;
        static Action s_Done;

        public static bool Busy => s_Steps != null;

        /// <summary>Starts a job. <paramref name="steps"/> yields <see cref="VGStep"/> values; <paramref name="done"/> runs at the end.</summary>
        public static bool Start(string title, Func<Func<bool>, IEnumerator> steps, Action done)
        {
            if (Busy) return false;
            s_Cancel = false;
            s_Done = done;
            s_Progress = Progress.Start(title, null, Progress.Options.Managed);
            Progress.RegisterCancelCallback(s_Progress, () => { s_Cancel = true; return true; });
            s_Steps = steps(() => s_Cancel);
            EditorApplication.update += Step;
            return true;
        }

        static void Step()
        {
            bool more;
            try
            {
                more = s_Steps.MoveNext();
                if (more && s_Steps.Current is VGStep step) Progress.Report(s_Progress, step.fraction, step.text);
            }
            catch (Exception e)
            {
                UnityEngine.Debug.LogException(e);
                more = false;
            }
            if (!more) Finish();
        }

        static void Finish()
        {
            EditorApplication.update -= Step;
            s_Steps = null;
            Progress.Remove(s_Progress);
            s_Progress = -1;
            var done = s_Done;
            s_Done = null;
            done?.Invoke();
        }

        /// <summary>Runs a job to the end now (tests, batch mode).</summary>
        public static void RunNow(IEnumerator steps)
        {
            while (steps.MoveNext()) { }
        }
    }
}
