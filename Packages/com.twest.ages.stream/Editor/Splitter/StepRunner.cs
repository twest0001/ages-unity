// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Stream.Editor
{
    /// <summary>
    /// Runs a split or bake a step per editor update: a progress bar and Cancel in the
    /// window, and a task in Background Tasks. Assemblies are not reloaded meanwhile.
    /// </summary>
    internal sealed class StepRunner : VisualElement
    {
        readonly ProgressBar _bar = new ProgressBar { lowValue = 0, highValue = 1 };
        readonly Button _cancel;
        IEnumerator<SplitProgress> _steps;
        Action<bool> _done;
        int _task = -1;
        bool _cancelRequested;

        public bool Busy => _steps != null;

        public StepRunner()
        {
            AddToClassList("ages-row");
            _bar.AddToClassList("ages-grow");
            Add(_bar);
            _cancel = new Button(() => _cancelRequested = true) { text = "Cancel" };
            Add(_cancel);
            style.display = DisplayStyle.None;
            RegisterCallback<DetachFromPanelEvent>(_ => Stop(true));
        }

        /// <summary>`done` gets true when the run was cancelled.</summary>
        public void Run(string title, IEnumerator<SplitProgress> steps, Action<bool> done)
        {
            if (Busy) return;
            _steps = steps;
            _done = done;
            _cancelRequested = false;
            style.display = DisplayStyle.Flex;
            _task = Progress.Start(title);
            Progress.RegisterCancelCallback(_task, () => { _cancelRequested = true; return true; });
            EditorApplication.LockReloadAssemblies();
            EditorApplication.update += Step;
        }

        void Step()
        {
            if (_cancelRequested) { Stop(true); return; }
            bool more;
            try { more = _steps.MoveNext(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                Stop(false);
                return;
            }
            if (!more) { Stop(false); return; }
            _bar.value = _steps.Current.fraction;
            _bar.title = _steps.Current.step;
            Progress.Report(_task, _steps.Current.fraction, _steps.Current.step);
        }

        void Stop(bool cancelled)
        {
            if (_steps == null) return;
            var steps = _steps;
            _steps = null;
            EditorApplication.update -= Step;
            try { (steps as IDisposable)?.Dispose(); } // runs the finally blocks: restores the scenes
            finally
            {
                EditorApplication.UnlockReloadAssemblies();
                Progress.Finish(_task, cancelled ? Progress.Status.Canceled : Progress.Status.Succeeded);
                style.display = DisplayStyle.None;
                _done?.Invoke(cancelled);
            }
        }
    }

    /// <summary>A button that asks once inline before doing something big (no dialogs).</summary>
    internal sealed class ConfirmButton : VisualElement
    {
        readonly Button _go;
        readonly Button _confirm;
        readonly Button _no;
        IVisualElementScheduledItem _timeout;

        public ConfirmButton(string text, Func<string> question, Action action)
        {
            AddToClassList("ages-row");
            AddToClassList("ages-wrap");
            _go = new Button(() => Ask(question())) { text = text };
            _go.AddToClassList("ages-primary");
            _confirm = new Button(() => { Reset(); action(); });
            _confirm.AddToClassList("ages-confirm");
            _no = new Button(Reset) { text = "Cancel" };
            Add(_go);
            Add(_confirm);
            Add(_no);
            Reset();
        }

        void Ask(string question)
        {
            if (question == null) return;
            _confirm.text = question;
            _go.style.display = DisplayStyle.None;
            _confirm.style.display = _no.style.display = DisplayStyle.Flex;
            _timeout?.Pause();
            _timeout = schedule.Execute(Reset);
            _timeout.ExecuteLater(5000);
        }

        void Reset()
        {
            _timeout?.Pause();
            _go.style.display = DisplayStyle.Flex;
            _confirm.style.display = _no.style.display = DisplayStyle.None;
        }
    }
}
