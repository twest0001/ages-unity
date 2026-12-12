// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Clips;
using UnityEngine;

namespace Ages.Playtest.Bridges
{
    /// <summary>Puts the last clip into bug reports and shows the recorder on the HUD. Present only when AGES Clips is installed.</summary>
    sealed class ClipsBridge : IPlaytestClipSource
    {
        sealed class Request : IPlaytestClipRequest
        {
            public ClipJob job;
            public string error;
            public bool Done => error != null || job.State != ClipJobState.Running;
            public string File => job != null && job.State == ClipJobState.Done ? job.Primary : null;
            public string Error => error ?? job?.Error;
        }

        public string Status
        {
            get
            {
                var r = ClipRecorder.Instance;
                return r == null || !r.Recording ? null : $"REC {r.Ring.Seconds:0} s buffered, {r.MainThreadMs:0.00} ms/frame";
            }
        }

        public IPlaytestClipRequest Save(string caption)
        {
            var r = ClipRecorder.Instance;
            if (r == null) return new Request { error = "no clip recorder is running" };
            return new Request { job = r.SaveClip(caption, ClipOrientation.Horizontal) };
        }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Install()
        {
            Playtest.ClipSource = new ClipsBridge();
            PlaytestKit.Started -= OnStarted;
            PlaytestKit.Started += OnStarted;
            Playtest.SubjectChanged -= OnSubject;
            Playtest.SubjectChanged += OnSubject;
        }

        static void OnSubject(Transform t) { if (ClipRecorder.Instance != null) ClipRecorder.Instance.subject = t; }

        static void OnStarted(PlaytestKit kit)
        {
            if (!kit.Config.recordClips || Object.FindAnyObjectByType<ClipRecorder>() != null) return;
            var rec = kit.gameObject.AddComponent<ClipRecorder>();
            rec.subject = kit.subject;
            rec.settings.showToast = false; // the kit shows its own messages
        }
    }
}
