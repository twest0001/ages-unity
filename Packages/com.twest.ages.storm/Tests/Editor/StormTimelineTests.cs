// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Storm.Tests
{
    public class StormTimelineTests
    {
        static readonly StormType[] Types = StormPresets.Types;

        [TestCaseSource(nameof(Types))]
        public void EveryStormTypeHasOrderedPhases(StormType type)
        {
            var tl = StormPresets.Create(type);
            try
            {
                Assert.GreaterOrEqual(tl.phases.Count, 5, "calm, build-up, peak, back wall, aftermath at least");
                Assert.GreaterOrEqual(tl.TotalDuration, 300f);
                Assert.IsEmpty(tl.Problems().ToList());
                for (int i = 1; i < tl.phases.Count; i++)
                    Assert.GreaterOrEqual((int)tl.phases[i].kind, (int)tl.phases[i - 1].kind, $"{type}: phase kinds go calm to aftermath");
                Assert.AreEqual(StormPhaseKind.Calm, tl.phases[0].kind);
                Assert.AreEqual(StormPhaseKind.Aftermath, tl.phases[tl.phases.Count - 1].kind);
                Assert.AreEqual(StormPowerEvent.Restore, tl.phases[tl.phases.Count - 1].power, "the grid comes back in the aftermath");
                Assert.AreEqual(type, tl.stormType);
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [TestCaseSource(nameof(Types))]
        public void ValuesMoveSmoothly(StormType type)
        {
            var tl = StormPresets.Create(type);
            try
            {
                float total = tl.TotalDuration;
                tl.ValuesAt(0f, out var prev);
                for (float t = 0.25f; t <= total; t += 0.25f)
                {
                    tl.ValuesAt(t, out var v);
                    Assert.Less(Mathf.Abs(v.windSpeed - prev.windSpeed), 1.2f, $"{type} wind jumps at {t}s");
                    Assert.Less(Mathf.Abs(v.precipitation - prev.precipitation), 0.1f, $"{type} rain jumps at {t}s");
                    Assert.Less(Mathf.Abs(v.cloudCoverage - prev.cloudCoverage), 0.1f, $"{type} clouds jump at {t}s");
                    Assert.Less(Mathf.Abs(v.waterLevelM - prev.waterLevelM), 0.2f, $"{type} water jumps at {t}s");
                    prev = v;
                }
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void HurricaneHasACalmEyeAndTheWindTurnsAround()
        {
            var tl = StormPresets.Create(StormType.Hurricane);
            try
            {
                int eye = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Eye);
                Assert.GreaterOrEqual(eye, 0);
                float mid = tl.PhaseStart(eye) + tl.phases[eye].durationSeconds * 0.5f;
                var s = tl.Evaluate(mid, null);
                Assert.Less(s.Values.windSpeed, 10f, "calm in the eye");
                Assert.Less(s.Values.precipitation, 0.05f);
                Assert.Less(s.Values.cloudCoverage, 0.2f, "blue sky");
                int peak = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                int back = tl.phases.FindIndex(p => p.kind == StormPhaseKind.BackWall);
                float front = tl.phases[peak].from.windDirectionDeg, rear = tl.phases[back].from.windDirectionDeg;
                Assert.Greater(Mathf.Abs(Mathf.DeltaAngle(front, rear)), 120f, "the back wall blows from the other side");
                Assert.Greater(tl.phases[peak].to.windSpeed, 35f);
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void FloodRaisesTheWaterAndLeavesItHigh()
        {
            var tl = StormPresets.Create(StormType.Flood);
            try
            {
                float maxLevel = 0f;
                for (float t = 0f; t < tl.TotalDuration; t += 1f) { tl.ValuesAt(t, out var v); maxLevel = Mathf.Max(maxLevel, v.waterLevelM); }
                Assert.Greater(maxLevel, 2f);
                tl.ValuesAt(tl.PhaseStart(tl.phases.Count - 1) + 1f, out var after);
                Assert.Greater(after.waterLevelM, 1.5f, "water stays high into the aftermath");
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void HailAndIceStormsSayWhatFalls()
        {
            var hail = StormPresets.Create(StormType.Hail);
            var ice = StormPresets.Create(StormType.IceStorm);
            try
            {
                int hp = hail.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                int ip = ice.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                Assert.AreEqual(PrecipitationKind.Hail, hail.Evaluate(hail.PhaseStart(hp) + 30f, null).Precipitation);
                Assert.AreEqual(PrecipitationKind.Ice, ice.Evaluate(ice.PhaseStart(ip) + 30f, null).Precipitation);
                Assert.AreEqual(StormPowerEvent.Out, ice.phases[ip].power);
            }
            finally { Object.DestroyImmediate(hail); Object.DestroyImmediate(ice); }
        }

        [Test]
        public void EvaluateReportsPhaseBlendAndFinish()
        {
            var tl = StormPresets.Create(StormType.Thunderstorm);
            try
            {
                var s0 = tl.Evaluate(0f, null);
                Assert.AreEqual(0, s0.PhaseIndex);
                Assert.AreEqual(0f, s0.BlendToNext, 1e-4f);
                float endOfCalm = tl.PhaseStart(1);
                var s1 = tl.Evaluate(endOfCalm - 1f, null);
                Assert.Greater(s1.BlendToNext, 0.5f, "blending into the build-up before the phase ends");
                Assert.AreEqual(1f, s1.WeightOf(StormPhaseKind.Calm) + s1.WeightOf(StormPhaseKind.BuildUp), 1e-4f);
                Assert.IsFalse(tl.Evaluate(tl.TotalDuration - 1f, null).Finished);
                Assert.IsTrue(tl.Evaluate(tl.TotalDuration + 5f, null).Finished);
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void CloneKeepsEverything()
        {
            var tl = StormPresets.Create(StormType.Hurricane, 99);
            var c = tl.Clone();
            try
            {
                Assert.AreEqual(tl.phases.Count, c.phases.Count);
                Assert.AreEqual(99, c.seed);
                Assert.AreEqual(tl.TotalDuration, c.TotalDuration, 1e-3f);
            }
            finally { Object.DestroyImmediate(tl); Object.DestroyImmediate(c); }
        }
    }

    public class StormScheduleTests
    {
        [Test]
        public void SameSeedGivesTheSameStorm()
        {
            var tl = StormPresets.Create(StormType.Thunderstorm, 5);
            try
            {
                var a = StormSchedule.Build(tl, 77);
                var b = StormSchedule.Build(tl, 77);
                var c = StormSchedule.Build(tl, 78);
                Assert.AreEqual(a.Gusts.Count, b.Gusts.Count);
                for (int i = 0; i < a.Gusts.Count; i++)
                {
                    Assert.AreEqual(a.Gusts[i].Start, b.Gusts[i].Start);
                    Assert.AreEqual(a.Gusts[i].Peak, b.Gusts[i].Peak);
                }
                Assert.AreEqual(a.Strikes.Count, b.Strikes.Count);
                for (int i = 0; i < a.Strikes.Count; i++) Assert.AreEqual(a.Strikes[i].Time, b.Strikes[i].Time);
                bool differs = a.Gusts.Count != c.Gusts.Count || a.Gusts.Zip(c.Gusts, (x, y) => x.Start != y.Start).Any(d => d);
                Assert.IsTrue(differs, "another seed gives other gust times");
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void GustsAreOrderedAndDoNotOverlap()
        {
            var tl = StormPresets.Create(StormType.Gale);
            try
            {
                var s = StormSchedule.Build(tl, 3);
                Assert.Greater(s.Gusts.Count, 10);
                for (int i = 0; i < s.Gusts.Count; i++)
                {
                    var g = s.Gusts[i];
                    Assert.GreaterOrEqual(g.Start, 0f);
                    Assert.Less(g.Start, tl.TotalDuration);
                    Assert.Greater(g.Peak, 1f);
                    if (i > 0) Assert.GreaterOrEqual(g.Start, s.Gusts[i - 1].End, "no overlap");
                    Assert.AreEqual(0f, g.Envelope(g.Start - 0.1f));
                    Assert.AreEqual(0f, g.Envelope(g.End + 0.1f));
                    Assert.AreEqual(1f, g.Envelope(g.Start + g.Duration * 0.25f), 1e-3f, "peak a quarter in");
                }
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void PeakHasMoreGustsAndLightningThanCalm()
        {
            var tl = StormPresets.Create(StormType.Thunderstorm);
            try
            {
                var s = StormSchedule.Build(tl, 11);
                float calmEnd = tl.PhaseStart(1) - 20f, peakStart = tl.PhaseStart(2), peakEnd = tl.PhaseStart(3) - 20f;
                int calmGusts = s.Gusts.Count(g => g.Start < calmEnd);
                int peakGusts = s.Gusts.Count(g => g.Start >= peakStart && g.Start < peakEnd);
                Assert.Greater(peakGusts / (peakEnd - peakStart), calmGusts / calmEnd, "more gusts a second at the peak");
                Assert.AreEqual(0, s.Strikes.Count(k => k.Time < 40f), "no lightning in the calm");
                Assert.Greater(s.Strikes.Count(k => k.Time >= peakStart && k.Time < peakEnd), 5);
                foreach (var k in s.Strikes)
                {
                    Assert.GreaterOrEqual(k.DistanceM, tl.lightning.distanceRangeM.x);
                    Assert.LessOrEqual(k.DistanceM, tl.lightning.distanceRangeM.y);
                    Assert.That(k.Flashes, Is.InRange(1, 3));
                    Assert.AreEqual(k.DistanceM / 343f, k.ThunderDelay, 1e-4f);
                }
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void AGustRaisesTheWindAndTurnsIt()
        {
            var tl = StormPresets.Create(StormType.Gale);
            try
            {
                var s = StormSchedule.Build(tl, 3);
                var g = s.Gusts[s.Gusts.Count / 2];
                float t = g.Start + g.Duration * 0.25f;
                var with = tl.Evaluate(t, s);
                var without = tl.Evaluate(t, null);
                Assert.Greater(with.Values.windSpeed, without.Values.windSpeed);
                Assert.AreEqual(1f, with.GustEnvelope, 1e-3f);
                Assert.AreEqual(without.Values.windSpeed, with.SteadyWindSpeed, 1e-4f);
                var before = tl.Evaluate(g.Start - 3f, s);
                Assert.AreEqual(g.Start - (g.Start - 3f), before.SecondsToNextGust, 0.5f, "countdown to the next gust");
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void IndexLookupsFindTheRightEntry()
        {
            var tl = StormPresets.Create(StormType.Gale);
            try
            {
                var s = StormSchedule.Build(tl, 3);
                Assert.AreEqual(-1, s.GustIndexAt(-1f));
                for (int i = 0; i < s.Gusts.Count; i++)
                {
                    Assert.AreEqual(i, s.GustIndexAt(s.Gusts[i].Start));
                    Assert.AreEqual(i + 1, s.NextGustIndex(s.Gusts[i].Start));
                }
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void RandomIsSeededAndSpreadOut()
        {
            var a = new StormRandom(1, 0);
            var b = new StormRandom(1, 0);
            var c = new StormRandom(2, 0);
            float sum = 0f;
            bool differs = false;
            for (int i = 0; i < 1000; i++)
            {
                float x = a.Value(), y = b.Value(), z = c.Value();
                Assert.AreEqual(x, y);
                Assert.That(x, Is.InRange(0f, 0.99999f));
                if (x != z) differs = true;
                sum += x;
            }
            Assert.IsTrue(differs);
            Assert.AreEqual(0.5f, sum / 1000f, 0.05f);
        }
    }
}
