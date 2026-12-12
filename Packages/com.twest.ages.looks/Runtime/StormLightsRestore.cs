// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Storm;
using UnityEngine;

namespace Ages.Looks
{
    /// <summary>
    /// The "lights come back on" helper. A power cut switches every <see cref="StormHouseLight"/> off; the restore
    /// brings them back street by street, starting at the power source, each house flickering on. It follows
    /// the storm director's power events (a phase that says "power goes out" or "power comes back") or you can
    /// call <see cref="PowerOut"/> and <see cref="BeginRestore"/> yourself.
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Storm Looks/Lights Restore")]
    [Icon("Packages/com.twest.ages.looks/Editor/Icons/StormLightsRestore.png")]
    [HelpURL("Packages/com.twest.ages.looks/Documentation~/index.md")]
    public sealed class StormLightsRestore : MonoBehaviour
    {
        [Tooltip("The director whose power events to follow. Empty: the first Storm Director in the scene.")]
        public StormDirector director;
        [Tooltip("Follow the director's power events and scrubbing.")]
        public bool followDirector = true;
        [Tooltip("Where the power comes back from (the power station or the first street). Empty: the middle of all the houses.")]
        public Transform origin;
        [Min(0f), Tooltip("Seconds between one street coming back and the next.")]
        public float secondsBetweenStreets = 3f;
        [Min(0f), Tooltip("Seconds between houses on a street.")]
        public float secondsBetweenHouses = 0.3f;
        [Min(0.05f), Tooltip("How long each house flickers before it stays on.")]
        public float flickerSeconds = 0.7f;
        [Min(1f), Tooltip("Houses with no street name are grouped into blocks of this size in meters.")]
        public float blockSizeMeters = 40f;
        [Min(0f), Tooltip("Seconds over which the lights go out in a power cut.")]
        public float outSeconds = 1.6f;
        [Tooltip("Seed of the flicker and the order of houses within a street.")]
        public int seed = 7;

        /// <summary>A street is fully back: its name and how many houses it has.</summary>
        public event Action<string, int> StreetRestored;
        /// <summary>Every house is back.</summary>
        public event Action Completed;
        /// <summary>The power went out.</summary>
        public event Action PowerWentOut;

        struct Entry { public StormHouseLight house; public float at; public float seedValue; public int group; }
        struct Group { public string name; public int count; public float done; public bool fired; }

        enum Mode { Idle, Out, Restore }

        readonly List<Entry> _entries = new List<Entry>();
        readonly List<Group> _groups = new List<Group>();
        int _planVersion = -1;
        Mode _mode;
        float _clock;
        float _totalTime;
        StormDirector _bound;
        bool _completedRaised;

        public bool IsRestoring => _mode == Mode.Restore;
        public bool IsPowerOut => _mode == Mode.Out || (_mode == Mode.Restore);
        /// <summary>Seconds a full restore takes with the current houses.</summary>
        public float RestoreDuration { get { BuildPlan(); return _totalTime + flickerSeconds; } }
        public int HouseCount => StormHouseLight.All.Count;

        void OnEnable() => Bind(director != null ? director : StormDirector.Active);

        void OnDisable()
        {
            Unbind();
            ResetToPowered();
        }

        void Bind(StormDirector d)
        {
            if (d == _bound || !followDirector) return;
            Unbind();
            _bound = d;
            if (d == null) return;
            d.PowerChanged += OnPower;
            d.Evaluated += OnEvaluated;
            d.PreviewEnded += ResetToPowered;
        }

        void Unbind()
        {
            if (_bound == null) return;
            _bound.PowerChanged -= OnPower;
            _bound.Evaluated -= OnEvaluated;
            _bound.PreviewEnded -= ResetToPowered;
            _bound = null;
        }

        void OnPower(StormPowerEvent e)
        {
            if (_bound == null || !_bound.Applying) return;
            if (e == StormPowerEvent.Out) PowerOut();
            else if (e == StormPowerEvent.Restore) BeginRestore();
        }

        // While the storm is scrubbed or paused the state follows the clock exactly; while it plays, events drive it.
        void OnEvaluated(StormState s)
        {
            if (_bound == null || !_bound.Applying || _bound.IsPlaying || _bound.timeline == null) return;
            var tl = _bound.timeline;
            var last = StormPowerEvent.Keep;
            float lastStart = 0f;
            for (int i = 0; i <= s.PhaseIndex && i < tl.phases.Count; i++)
                if (tl.phases[i].power != StormPowerEvent.Keep) { last = tl.phases[i].power; lastStart = tl.PhaseStart(i); }
            if (last == StormPowerEvent.Keep) { ResetToPowered(); return; }
            BuildPlan();
            if (last == StormPowerEvent.Out) { SetAll(0f); _mode = Mode.Idle; return; }
            Seek(Mathf.Max(0f, s.Time - lastStart));
        }

        void Update()
        {
            if (_mode == Mode.Idle) return;
            if (!Application.isPlaying && (_bound == null || !_bound.IsPreviewing)) return;
            Tick(Time.deltaTime);
        }

        // ---- public control ------------------------------------------------------------------------------------

        /// <summary>The power goes out: houses flicker off at random moments over <see cref="outSeconds"/>.</summary>
        public void PowerOut()
        {
            BuildPlan(true);
            _outTimes = _outTimes != null && _outTimes.Length == _entries.Count ? _outTimes : new float[_entries.Count];
            var rng = new StormRandom(seed, 11);
            for (int i = 0; i < _outTimes.Length; i++) _outTimes[i] = rng.Range(0f, outSeconds);
            _mode = outSeconds <= 0f ? Mode.Idle : Mode.Out;
            _clock = 0f;
            if (outSeconds <= 0f) SetAll(0f);
            PowerWentOut?.Invoke();
        }

        float[] _outTimes;

        /// <summary>The power comes back: streets light up one after another.</summary>
        public void BeginRestore()
        {
            BuildPlan(true);
            _mode = Mode.Restore;
            _clock = 0f;
            _completedRaised = false;
            for (int i = 0; i < _groups.Count; i++) { var g = _groups[i]; g.fired = false; _groups[i] = g; }
            if (_entries.Count == 0) { _mode = Mode.Idle; Completed?.Invoke(); }
        }

        /// <summary>Everything lit, no wave running.</summary>
        public void ResetToPowered()
        {
            _mode = Mode.Idle;
            SetAll(1f);
        }

        /// <summary>Advances the running power cut or restore by <paramref name="dt"/> seconds. Update calls this; tools may too.</summary>
        public void Tick(float dt)
        {
            if (_mode == Mode.Idle) return;
            _clock += dt;
            if (_mode == Mode.Out) TickOut(); else TickRestore(raise: true);
        }

        /// <summary>Jumps the restore wave to a time since it began (used by scrubbing); raises no events.</summary>
        public void Seek(float secondsSinceRestore)
        {
            BuildPlan();
            _mode = Mode.Restore;
            _clock = secondsSinceRestore;
            TickRestore(raise: false);
            if (_clock >= _totalTime + flickerSeconds) _mode = Mode.Idle;
        }

        // ---- internals -----------------------------------------------------------------------------------------

        void SetAll(float level)
        {
            var all = StormHouseLight.All;
            for (int i = 0; i < all.Count; i++) all[i].SetLevel(level);
        }

        void TickOut()
        {
            bool done = true;
            for (int i = 0; i < _entries.Count; i++)
            {
                var e = _entries[i];
                if (e.house == null) continue;
                float u = _clock - _outTimes[i];
                if (u < 0f) { done = false; continue; }
                if (u >= 0.35f) { e.house.SetLevel(0f); continue; }
                done = false;
                e.house.SetLevel(Flicker(e.seedValue, u, 0.35f, true));
            }
            if (done) _mode = Mode.Idle;
        }

        void TickRestore(bool raise)
        {
            bool allDone = true;
            for (int i = 0; i < _entries.Count; i++)
            {
                var e = _entries[i];
                if (e.house == null) continue;
                float u = _clock - e.at;
                if (u < 0f) { e.house.SetLevel(0f); allDone = false; continue; }
                if (u >= flickerSeconds) { if (e.house.Level < 1f) e.house.SetLevel(1f); continue; }
                allDone = false;
                e.house.SetLevel(Flicker(e.seedValue, u, flickerSeconds, false));
            }
            if (raise)
            {
                for (int i = 0; i < _groups.Count; i++)
                {
                    var g = _groups[i];
                    if (g.fired || _clock < g.done + flickerSeconds) continue;
                    g.fired = true;
                    _groups[i] = g;
                    StreetRestored?.Invoke(g.name, g.count);
                }
            }
            if (allDone)
            {
                _mode = Mode.Idle;
                if (raise && !_completedRaised) { _completedRaised = true; Completed?.Invoke(); }
            }
        }

        /// <summary>Flicker curve: a few quick on and off steps, then steady. Deterministic for a house seed.</summary>
        static float Flicker(float seedValue, float u, float length, bool turningOff)
        {
            float x = u / length;
            int step = (int)(u / 0.07f);
            float h = Hash(seedValue + step * 12.9898f);
            float lit = h > 0.45f ? Mathf.Lerp(0.55f, 1f, h) : 0.08f;
            // On the way up the flicker settles toward full; on the way down toward dark.
            float envelope = turningOff ? 1f - x : x;
            float v = Mathf.Lerp(lit, envelope, x * x);
            return Mathf.Clamp01(v);
        }

        static float Hash(float x)
        {
            float s = Mathf.Sin(x * 78.233f) * 43758.5453f;
            return s - Mathf.Floor(s);
        }

        int _planKey;

        int PlanKey()
        {
            unchecked
            {
                int k = seed * 397 ^ blockSizeMeters.GetHashCode();
                k = k * 31 + secondsBetweenStreets.GetHashCode();
                k = k * 31 + secondsBetweenHouses.GetHashCode();
                if (origin != null) k = k * 31 + origin.position.GetHashCode();
                return k;
            }
        }

        void BuildPlan(bool force = false)
        {
            int planKey = PlanKey();
            if (!force && _planVersion == StormHouseLight.Version && _planKey == planKey && _entries.Count == StormHouseLight.All.Count) return;
            _planVersion = StormHouseLight.Version;
            _planKey = planKey;
            _entries.Clear();
            _groups.Clear();
            var all = StormHouseLight.All;
            if (all.Count == 0) { _totalTime = 0f; return; }
            Vector3 center = Vector3.zero;
            for (int i = 0; i < all.Count; i++) center += all[i].transform.position;
            center /= all.Count;
            var from = origin != null ? origin.position : center;

            // Group by street name, or by block when a house has no name.
            var byKey = new Dictionary<string, List<StormHouseLight>>();
            for (int i = 0; i < all.Count; i++)
            {
                var h = all[i];
                string key = !string.IsNullOrEmpty(h.street)
                    ? h.street
                    : $"Block {Mathf.FloorToInt(h.transform.position.x / blockSizeMeters)},{Mathf.FloorToInt(h.transform.position.z / blockSizeMeters)}";
                if (!byKey.TryGetValue(key, out var list)) byKey[key] = list = new List<StormHouseLight>();
                list.Add(h);
            }
            var streets = new List<KeyValuePair<string, List<StormHouseLight>>>(byKey);
            float Dist(List<StormHouseLight> l)
            {
                float best = float.MaxValue;
                foreach (var h in l) best = Mathf.Min(best, (h.transform.position - from).sqrMagnitude);
                return best;
            }
            // Nearest the power source first; ties by name so the order never depends on hash order.
            streets.Sort((a, b) =>
            {
                int c = Dist(a.Value).CompareTo(Dist(b.Value));
                return c != 0 ? c : string.CompareOrdinal(a.Key, b.Key);
            });

            var rng = new StormRandom(seed, 5);
            float t = 0f;
            float last = 0f;
            for (int g = 0; g < streets.Count; g++)
            {
                var list = streets[g].Value;
                list.Sort((a, b) =>
                {
                    int c = (a.transform.position - from).sqrMagnitude.CompareTo((b.transform.position - from).sqrMagnitude);
                    return c != 0 ? c : string.CompareOrdinal(a.name, b.name);
                });
                float streetDone = t;
                for (int j = 0; j < list.Count; j++)
                {
                    float at = t + j * secondsBetweenHouses + rng.Range(0f, 0.6f) * secondsBetweenHouses;
                    _entries.Add(new Entry { house = list[j], at = at, seedValue = rng.Range(0f, 100f), group = g });
                    streetDone = Mathf.Max(streetDone, at);
                }
                _groups.Add(new Group { name = streets[g].Key, count = list.Count, done = streetDone });
                last = Mathf.Max(last, streetDone);
                t += secondsBetweenStreets + 0f;
            }
            _totalTime = last;
        }
    }
}
