// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>
    /// Plays a <see cref="StormTimeline"/>: keeps the storm clock, works out the state each frame and raises
    /// events for phase changes, gust countdowns, lightning, thunder and power. Drivers (sky, wind, rain,
    /// lightning, water) and any game code listen to it. Scrub it in the editor to preview the storm.
    /// </summary>
    [ExecuteAlways, DefaultExecutionOrder(-100)]
    [AddComponentMenu("AGES/Storm Director/Storm Director")]
    [Icon("Packages/com.twest.ages.storm/Editor/Icons/StormDirector.png")]
    [HelpURL("Packages/com.twest.ages.storm/Documentation~/index.md")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnEnable and OnDisable keep it current
    public sealed class StormDirector : MonoBehaviour
    {
        static readonly List<StormDirector> s_All = new List<StormDirector>();

        /// <summary>The first enabled director in the scene, or null.</summary>
        public static StormDirector Active => s_All.Count > 0 ? s_All[0] : null;

        [Tooltip("The storm to play.")]
        public StormTimeline timeline;
        [Tooltip("Use the timeline's seed. Turn off to give this scene its own seed for the same timeline.")]
        public bool useTimelineSeed = true;
        [Tooltip("Seed of the gusts and lightning when the timeline's seed is not used.")]
        public int seed = 1;
        [Tooltip("Start the storm when the scene starts.")]
        public bool playOnStart = true;
        [Min(0f), Tooltip("Storm clock speed: 2 runs the storm twice as fast.")]
        public float timeScale = 1f;
        [Tooltip("Where the storm clock is, in seconds. Drag it to preview in the editor.")]
        [SerializeField] float time;

        StormSchedule _schedule;
        int _scheduleKey = int.MinValue;
        UnityEngine.Object _scheduleOwner;
        StormState _state;
        bool _hasState;
        bool _playing;
        bool _previewing;
        float _lastTime = -1f;
        bool _finishedRaised;
        readonly List<StormStrike> _thunder = new List<StormStrike>();

        // ---- events -----------------------------------------------------------------------

        /// <summary>Raised every time the state is worked out (every frame while playing or previewing).</summary>
        public event Action<StormState> Evaluated;
        /// <summary>A phase begins: the phase and its index.</summary>
        public event Action<StormPhase, int> PhaseStarted;
        /// <summary>Seconds left to a gust, once per second: N, N-1 ... 1, then 0 as the gust begins.</summary>
        public event Action<StormGust, int> GustCountdown;
        public event Action<StormGust> GustStarted;
        public event Action<StormGust> GustEnded;
        /// <summary>The flash of a strike.</summary>
        public event Action<StormStrike> Strike;
        /// <summary>The thunder of a strike reaches the listener (flash time plus distance over the speed of sound).</summary>
        public event Action<StormStrike> Thunder;
        /// <summary>The power goes out or comes back, at the start of the phase that says so.</summary>
        public event Action<StormPowerEvent> PowerChanged;
        public event Action StormFinished;
        /// <summary>Editor preview stopped: drivers put the scene back as they found it.</summary>
        public event Action PreviewEnded;

        // ---- state ------------------------------------------------------------------------

        public float Time01 => timeline == null ? 0f : Mathf.Clamp01(time / Mathf.Max(0.01f, timeline.TotalDuration));
        public float Time => time;
        public float Duration => timeline == null ? 0f : timeline.TotalDuration;
        public bool IsPlaying => _playing;
        public bool IsPreviewing => _previewing;
        /// <summary>True while drivers should apply the storm: in Play mode, or while previewing in the editor.</summary>
        public bool Applying => Application.isPlaying || _previewing;
        public StormState State { get { EnsureState(); return _state; } }
        public StormSchedule Schedule { get { EnsureSchedule(); return _schedule; } }
        public int EffectiveSeed => timeline == null ? seed : useTimelineSeed ? timeline.seed : seed;

        /// <summary>The next gust that has not started, or null.</summary>
        public StormGust? NextGust
        {
            get
            {
                var s = Schedule;
                int i = s.NextGustIndex(time);
                return i < s.Gusts.Count ? s.Gusts[i] : (StormGust?)null;
            }
        }

        void OnEnable()
        {
            if (!s_All.Contains(this)) s_All.Add(this);
        }

        void OnDisable()
        {
            s_All.Remove(this);
            if (_previewing) EndPreview();
        }

        void Start()
        {
            if (Application.isPlaying && playOnStart) Play();
        }

        void OnValidate() { _scheduleKey = int.MinValue; time = Mathf.Max(0f, time); }

        void Update()
        {
            if (Application.isPlaying && _playing) Tick(UnityEngine.Time.deltaTime);
        }

        // ---- control ----------------------------------------------------------------------

        /// <summary>Starts or resumes the storm clock.</summary>
        public void Play()
        {
            if (timeline == null || timeline.phases.Count == 0) return;
            if (time >= Duration && !timeline.loop) time = 0f;
            if (!_playing && _lastTime < 0f) { _lastTime = -0.001f; _finishedRaised = false; }
            _playing = true;
        }

        public void Pause() => _playing = false;

        /// <summary>Stops and rewinds to the start.</summary>
        public void Stop()
        {
            _playing = false;
            Scrub(0f);
        }

        /// <summary>Jumps to a time with no events raised: the preview slider and replays use this.</summary>
        public void Scrub(float seconds)
        {
            time = Mathf.Clamp(seconds, 0f, Duration);
            _lastTime = time;
            _finishedRaised = false;
            _thunder.Clear();
            Evaluate();
        }

        /// <summary>Starts the editor preview: drivers begin applying the storm to the scene.</summary>
        public void BeginPreview()
        {
            _previewing = true;
            Evaluate();
        }

        /// <summary>Stops the editor preview and puts the scene back.</summary>
        public void EndPreview()
        {
            if (!_previewing) return;
            _previewing = false;
            _playing = false;
            PreviewEnded?.Invoke();
        }

        /// <summary>Advances the storm clock by real seconds (times <see cref="timeScale"/>) and raises events.</summary>
        public void Tick(float deltaSeconds)
        {
            if (timeline == null || timeline.phases.Count == 0) return;
            EnsureSchedule();
            float total = timeline.TotalDuration;
            float from = _lastTime;
            float to = time + deltaSeconds * timeScale;
            if (to >= total && timeline.loop)
            {
                RaiseEvents(from, total);
                to -= total;
                from = -0.001f;
                _thunder.Clear();
            }
            else if (to >= total)
            {
                to = total;
            }
            RaiseEvents(from, to);
            time = to;
            _lastTime = to;
            if (to >= total && !timeline.loop && !_finishedRaised)
            {
                _finishedRaised = true;
                _playing = false;
                Evaluate();
                StormFinished?.Invoke();
                return;
            }
            Evaluate();
        }

        // ---- internals --------------------------------------------------------------------

        void EnsureSchedule()
        {
            int key = timeline == null ? 0 : timeline.version * 397 + EffectiveSeed;
            if (_schedule != null && key == _scheduleKey && ReferenceEquals(_scheduleOwner, timeline)) return;
            _schedule = StormSchedule.Build(timeline, EffectiveSeed);
            _scheduleKey = key;
            _scheduleOwner = timeline;
        }

        void EnsureState()
        {
            if (!_hasState) Evaluate(false);
        }

        void Evaluate(bool raise = true)
        {
            if (timeline == null || timeline.phases.Count == 0) { _state = default; _hasState = false; return; }
            EnsureSchedule();
            _state = timeline.Evaluate(time, _schedule);
            _hasState = true;
            if (raise) Evaluated?.Invoke(_state);
        }

        void RaiseEvents(float a, float b)
        {
            if (b <= a) return;
            var tl = timeline;
            // Phases and power.
            float start = 0f;
            for (int i = 0; i < tl.phases.Count; i++)
            {
                var p = tl.phases[i];
                if (start > a && start <= b || (i == 0 && a < 0f))
                {
                    PhaseStarted?.Invoke(p, i);
                    if (p.power != StormPowerEvent.Keep) PowerChanged?.Invoke(p.power);
                }
                start += Mathf.Max(0.01f, p.durationSeconds);
            }
            // Gusts.
            var gusts = _schedule.Gusts;
            int first = Mathf.Max(0, _schedule.GustIndexAt(a));
            int n = tl.gusts.countdownSeconds;
            for (int i = first; i < gusts.Count; i++)
            {
                var g = gusts[i];
                if (g.Start - n > b) break;
                for (int k = n; k >= 1; k--)
                {
                    float at = g.Start - k;
                    if (at > a && at <= b) GustCountdown?.Invoke(g, k);
                }
                if (g.Start > a && g.Start <= b) { GustCountdown?.Invoke(g, 0); GustStarted?.Invoke(g); }
                if (g.End > a && g.End <= b) GustEnded?.Invoke(g);
            }
            // Lightning.
            var strikes = _schedule.Strikes;
            for (int i = Mathf.Max(0, _schedule.StrikeIndexAt(a)); i < strikes.Count; i++)
            {
                var s = strikes[i];
                if (s.Time > b) break;
                if (s.Time <= a) continue;
                _thunder.Add(s);
                Strike?.Invoke(s);
            }
            for (int i = _thunder.Count - 1; i >= 0; i--)
            {
                var s = _thunder[i];
                if (s.Time + s.ThunderDelay > b) continue;
                _thunder.RemoveAt(i);
                Thunder?.Invoke(s);
            }
        }
    }
}
