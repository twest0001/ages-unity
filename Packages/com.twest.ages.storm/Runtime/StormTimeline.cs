// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>
    /// A storm as data: a list of phases, each moving the weather from one set of values to another, plus how
    /// gusts and lightning behave. Evaluate it at any time; nothing here depends on the scene.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Storm Director/Storm Timeline", fileName = "StormTimeline")]
    [AgesDefaultAsset("Storm Director")]
    [Icon("Packages/com.twest.ages.storm/Editor/Icons/StormTimeline.png")]
    [HelpURL("Packages/com.twest.ages.storm/Documentation~/index.md")]
    public sealed class StormTimeline : ScriptableObject
    {
        [Tooltip("The storm type this timeline started from. Changing the type in the Storm Director window rebuilds the phases.")]
        public StormType stormType = StormType.Thunderstorm;
        [Tooltip("Seed of the gusts and lightning. The same seed gives the same storm every time and on every machine.")]
        public int seed = 1234;
        [Tooltip("Run the storm again from the start when it ends.")]
        public bool loop;
        public List<StormPhase> phases = new List<StormPhase>();
        [Tooltip("How gusts are scheduled.")]
        public StormGustSettings gusts = new StormGustSettings();
        [Tooltip("Where and how far lightning strikes.")]
        public StormLightningSettings lightning = new StormLightningSettings();

        /// <summary>Changes whenever an edit may have changed the storm; the director rebuilds its schedule when it sees a new number.</summary>
        [NonSerialized] public int version;
        void OnValidate() => version++;

        public float TotalDuration
        {
            get { float t = 0f; for (int i = 0; i < phases.Count; i++) t += Mathf.Max(0.01f, phases[i].durationSeconds); return t; }
        }

        /// <summary>Start time of a phase in seconds.</summary>
        public float PhaseStart(int index)
        {
            float t = 0f;
            for (int i = 0; i < index && i < phases.Count; i++) t += Mathf.Max(0.01f, phases[i].durationSeconds);
            return t;
        }

        /// <summary>The phase values at a time, with no gust.</summary>
        public void ValuesAt(float time, out StormValues values) => Evaluate(time, null, out _, out values);

        /// <summary>Everything the storm is doing at <paramref name="time"/>; the gust comes from <paramref name="schedule"/>.</summary>
        public StormState Evaluate(float time, StormSchedule schedule)
        {
            Evaluate(time, schedule, out var state, out _);
            return state;
        }

        bool Evaluate(float time, StormSchedule schedule, out StormState state, out StormValues baseValues)
        {
            state = default;
            baseValues = StormValues.Calm;
            if (phases.Count == 0) return false;
            float total = TotalDuration;
            state.Finished = time >= total;
            time = Mathf.Clamp(time, 0f, total);
            int idx = 0;
            float start = 0f;
            for (int i = 0; i < phases.Count; i++)
            {
                float d = Mathf.Max(0.01f, phases[i].durationSeconds);
                idx = i;
                if (time < start + d || i == phases.Count - 1) break;
                start += d;
            }
            var p = phases[idx];
            float dur = Mathf.Max(0.01f, p.durationSeconds);
            float u = Mathf.Clamp01((time - start) / dur);
            float eased = p.ease != null && p.ease.length > 0 ? Mathf.Clamp01(p.ease.Evaluate(u)) : u;
            var v = StormValues.Lerp(p.from, p.to, eased);
            int next = Mathf.Min(idx + 1, phases.Count - 1);
            float blend = 0f;
            float cf = Mathf.Min(p.crossfadeSeconds, dur);
            if (next != idx && cf > 0.001f)
            {
                float x = Mathf.Clamp01((time - (start + dur - cf)) / cf);
                blend = x * x * (3f - 2f * x);
                if (blend > 0f) v = StormValues.Lerp(v, phases[next].from, blend);
            }
            baseValues = v;
            state.Time = time;
            state.PhaseIndex = idx;
            state.NextPhaseIndex = next;
            state.Kind = p.kind;
            state.NextKind = phases[next].kind;
            state.Precipitation = blend > 0.5f ? phases[next].precipitationKind : p.precipitationKind;
            state.PhaseProgress = u;
            state.BlendToNext = blend;
            state.SteadyWindSpeed = v.windSpeed;
            state.SecondsToNextGust = -1f;
            if (schedule != null)
            {
                int gi = schedule.GustIndexAt(time);
                if (gi >= 0)
                {
                    var g = schedule.Gusts[gi];
                    float env = g.Envelope(time);
                    if (env > 0f)
                    {
                        state.GustEnvelope = env;
                        v.windSpeed *= 1f + (g.Peak - 1f) * env;
                        v.windDirectionDeg += g.DirectionOffsetDeg * env;
                    }
                }
                int ni = gi + 1;
                if (ni < schedule.Gusts.Count) state.SecondsToNextGust = schedule.Gusts[ni].Start - time;
            }
            state.Values = v;
            return true;
        }

        /// <summary>Problems a user can fix, each with a plain-words message.</summary>
        public IEnumerable<string> Problems()
        {
            if (phases.Count == 0) { yield return "The timeline has no phases. Pick a storm type to fill it."; yield break; }
            for (int i = 0; i < phases.Count; i++)
            {
                var p = phases[i];
                if (p.durationSeconds < 1f) yield return $"Phase {i + 1} ({p.name}) is shorter than 1 second.";
                if (p.crossfadeSeconds > p.durationSeconds) yield return $"Phase {i + 1} ({p.name}) blends into the next phase for longer than it lasts.";
            }
        }

        /// <summary>A copy of every setting of this timeline, so presets and tests can compare or restore.</summary>
        public StormTimeline Clone()
        {
            var c = CreateInstance<StormTimeline>();
            JsonUtility.FromJsonOverwrite(JsonUtility.ToJson(this), c);
            c.name = name;
            return c;
        }
    }
}
