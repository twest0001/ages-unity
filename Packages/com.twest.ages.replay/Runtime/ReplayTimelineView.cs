// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Replay
{
    /// <summary>Transport controls over an IReplayBackend, built into a VisualElement.</summary>
    public sealed class ReplayTimelineView
    {
        public static readonly float[] Speeds = { 0.25f, 0.5f, 1f, 2f, 4f, 8f };
        const double Jump = 5;

        public readonly VisualElement Root;
        public readonly Button Back, PlayPause, Forward, Live;
        public readonly DropdownField Speed;
        public readonly Label Time, Pending;
        public readonly ReplayScrubBar Scrub;
        IReplayBackend _backend;
        float _spin;

        public IReplayBackend Backend
        {
            get => _backend;
            set { _backend = value; Refresh(); }
        }

        public ReplayTimelineView(VisualElement parent, IReplayBackend backend = null)
        {
            var tree = Resources.Load<VisualTreeAsset>("AgesReplay/ReplayTimeline");
            if (tree != null) tree.CloneTree(parent);
            var style = Resources.Load<StyleSheet>("AgesReplay/ReplayTimelineStyle");
            if (style != null) parent.styleSheets.Add(style);

            Root = parent.Q("rt-root") ?? Add(parent, new VisualElement { name = "rt-root" });
            Back = Root.Q<Button>("rt-back") ?? Add(Root, new Button { name = "rt-back" });
            PlayPause = Root.Q<Button>("rt-play") ?? Add(Root, new Button { name = "rt-play" });
            Forward = Root.Q<Button>("rt-forward") ?? Add(Root, new Button { name = "rt-forward" });
            Speed = Root.Q<DropdownField>("rt-speed") ?? Add(Root, new DropdownField { name = "rt-speed" });
            Time = Root.Q<Label>("rt-time") ?? Add(Root, new Label { name = "rt-time" });
            Pending = Root.Q<Label>("rt-pending") ?? Add(Root, new Label { name = "rt-pending" });
            Live = Root.Q<Button>("rt-live") ?? Add(Root, new Button { name = "rt-live" });
            var track = Root.Q("rt-track") ?? Add(Root, new VisualElement { name = "rt-track" });
            Scrub = Add(track, new ReplayScrubBar());

            var names = new List<string>();
            foreach (var s in Speeds) names.Add($"{s:0.##}×");
            Speed.choices = names;
            Back.text = "−5 s";
            Forward.text = "+5 s";
            Live.text = "LIVE";
            Back.clicked += () => SeekBy(-Jump);
            Forward.clicked += () => SeekBy(Jump);
            PlayPause.clicked += TogglePlay;
            Live.clicked += () => { _backend?.JumpToLive(); Refresh(); };
            Speed.RegisterValueChangedCallback(e => SetSpeed(Speed.index));
            Scrub.Scrubbed += t => { _backend?.Seek(t); Refresh(); };
            Backend = backend;
        }

        static T Add<T>(VisualElement parent, T child) where T : VisualElement
        {
            parent.Add(child);
            return child;
        }

        public void TogglePlay()
        {
            if (_backend == null) return;
            if (_backend.IsPlaying) _backend.Pause();
            else _backend.Play();
            Refresh();
        }

        public void SeekBy(double seconds)
        {
            if (_backend == null) return;
            _backend.Seek(Math.Max(_backend.StartTime, _backend.Time + seconds));
            Refresh();
        }

        public void SetSpeed(int index)
        {
            if (_backend == null || index < 0 || index >= Speeds.Length) return;
            _backend.Speed = Speeds[index];
        }

        public static string Format(double seconds)
        {
            seconds = Math.Max(0, seconds);
            int minutes = (int)(seconds / 60);
            return $"{minutes}:{seconds - minutes * 60:00.0}";
        }

        /// <summary>Copies the backend's state into the controls; call once per frame.</summary>
        public void Refresh()
        {
            bool has = _backend != null && _backend.State != ReplayPlaybackState.NoSource;
            Root.SetEnabled(has);
            if (!has)
            {
                PlayPause.text = "Play";
                Time.text = "0:00.0 / 0:00.0";
                Pending.text = "";
                Live.style.display = DisplayStyle.None;
                Scrub.Set(0, 1, 0, null, null);
                return;
            }
            PlayPause.text = _backend.IsPlaying ? "Pause" : "Play";
            Time.text = $"{Format(_backend.Time - _backend.StartTime)} / {Format(_backend.Duration)}";
            if (_backend.Tick != uint.MaxValue) Time.text += $"  tick {_backend.Tick}"; // MaxValue: no tick for this frame
            int best = 0;
            for (int i = 1; i < Speeds.Length; i++)
                if (Mathf.Abs(Speeds[i] - _backend.Speed) < Mathf.Abs(Speeds[best] - _backend.Speed)) best = i;
            Speed.SetValueWithoutNotify(Speed.choices[best]);
            bool busy = _backend.State == ReplayPlaybackState.Seeking || _backend.State == ReplayPlaybackState.WaitingData ||
                        _backend.State == ReplayPlaybackState.Loading;
            if (busy) _spin += UnityEngine.Time.unscaledDeltaTime * 8;
            Pending.text = busy ? "◐◓◑◒".Substring((int)_spin % 4, 1)
                : _backend.State == ReplayPlaybackState.Failed ? "failed" : "";
            Live.style.display = _backend.IsLive ? DisplayStyle.Flex : DisplayStyle.None;
            Scrub.Set(_backend.StartTime, _backend.Duration, _backend.Time, _backend.KeyframeTimes, _backend.Markers);
        }
    }
}
