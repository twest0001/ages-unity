// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Storm.Tests
{
    public class StormDirectorTests
    {
        GameObject _go;
        StormDirector _d;
        StormTimeline _tl;

        [SetUp]
        public void SetUp()
        {
            _tl = StormPresets.Create(StormType.Thunderstorm, 21);
            _go = new GameObject("Test Director");
            _d = _go.AddComponent<StormDirector>();
            _d.timeline = _tl;
            _d.playOnStart = false;
        }

        [TearDown]
        public void TearDown()
        {
            Object.DestroyImmediate(_go);
            Object.DestroyImmediate(_tl);
        }

        List<string> Run(StormDirector d, float step = 0.05f)
        {
            var log = new List<string>();
            d.PhaseStarted += (p, i) => log.Add($"phase {i} {p.name}");
            d.PowerChanged += e => log.Add("power " + e);
            d.GustCountdown += (g, k) => log.Add($"countdown {g.Start:0.00} {k}");
            d.GustStarted += g => log.Add($"gust {g.Start:0.00}");
            d.GustEnded += g => log.Add($"gust end {g.Start:0.00}");
            d.Strike += s => log.Add($"strike {s.Time:0.00}");
            d.Thunder += s => log.Add($"thunder {s.Time:0.00}");
            d.StormFinished += () => log.Add("finished");
            d.Play();
            for (int i = 0; i < 40000 && d.IsPlaying; i++) d.Tick(step);
            return log;
        }

        [Test]
        public void PlayingRaisesEveryPhaseOnceInOrderAndFinishes()
        {
            var log = Run(_d);
            var phases = log.Where(l => l.StartsWith("phase")).ToList();
            Assert.AreEqual(_tl.phases.Count, phases.Count);
            for (int i = 0; i < phases.Count; i++) StringAssert.StartsWith($"phase {i} ", phases[i]);
            Assert.AreEqual(1, log.Count(l => l == "finished"));
            Assert.AreEqual("finished", log.Last(l => !l.StartsWith("thunder") && !l.StartsWith("gust end")), "finished is last of the main events");
            Assert.IsFalse(_d.IsPlaying);
        }

        [Test]
        public void PowerGoesOutAtThePeakAndComesBackInTheAftermath()
        {
            var log = Run(_d);
            var power = log.Where(l => l.StartsWith("power")).ToList();
            CollectionAssert.AreEqual(new[] { "power Out", "power Restore" }, power);
            Assert.Less(log.IndexOf("power Out"), log.IndexOf("power Restore"));
        }

        [Test]
        public void EveryGustCountsDownFiveToZeroBeforeItStarts()
        {
            var log = Run(_d);
            var sched = _d.Schedule;
            Assert.Greater(sched.Gusts.Count, 5);
            foreach (var g in sched.Gusts)
            {
                string key = $"{g.Start:0.00}";
                var seq = log.Where(l => l.StartsWith("countdown " + key + " ")).Select(l => int.Parse(l.Split(' ')[2])).ToList();
                CollectionAssert.AreEqual(new[] { 5, 4, 3, 2, 1, 0 }.Where(k => g.Start - k >= 0f).ToArray(), seq, "gust at " + key);
                int first = log.IndexOf("countdown " + key + " 5");
                int start = log.IndexOf("gust " + key);
                Assert.Greater(start, -1);
                if (first >= 0) Assert.Less(first, start);
                Assert.Less(start, log.IndexOf("gust end " + key) == -1 ? int.MaxValue : log.IndexOf("gust end " + key));
            }
        }

        [Test]
        public void StrikesAndThunderMatchTheSchedule()
        {
            var log = Run(_d);
            int strikes = log.Count(l => l.StartsWith("strike"));
            Assert.AreEqual(_d.Schedule.Strikes.Count, strikes);
            Assert.LessOrEqual(log.Count(l => l.StartsWith("thunder")), strikes);
            foreach (var s in _d.Schedule.Strikes)
            {
                string key = $"{s.Time:0.00}";
                int a = log.IndexOf("strike " + key);
                int b = log.IndexOf("thunder " + key);
                if (b >= 0) Assert.Less(a, b, "thunder follows the flash");
            }
        }

        [Test]
        public void ScrubRaisesNoEventsAndEvaluatesThatMoment()
        {
            int events = 0;
            _d.PhaseStarted += (_, __) => events++;
            _d.GustStarted += _ => events++;
            _d.Strike += _ => events++;
            _d.PowerChanged += _ => events++;
            _d.Scrub(200f);
            _d.Scrub(10f);
            Assert.AreEqual(0, events);
            Assert.AreEqual(10f, _d.Time, 1e-4f);
            Assert.AreEqual(0, _d.State.PhaseIndex);
            _d.Scrub(_tl.PhaseStart(2) + 5f);
            Assert.AreEqual(2, _d.State.PhaseIndex);
            Assert.AreEqual(StormPhaseKind.Peak, _d.State.Kind);
        }

        [Test]
        public void TheSameSeedPlaysTheSameStormTwice()
        {
            var log1 = Run(_d);
            var go2 = new GameObject("Second");
            try
            {
                var d2 = go2.AddComponent<StormDirector>();
                d2.timeline = _tl;
                var log2 = Run(d2, 0.07f);
                CollectionAssert.AreEqual(log1.Where(l => l.StartsWith("strike") || l.StartsWith("gust ")).ToList(),
                    log2.Where(l => l.StartsWith("strike") || l.StartsWith("gust ")).ToList());
            }
            finally { Object.DestroyImmediate(go2); }
        }

        [Test]
        public void ADifferentSceneSeedChangesTheGusts()
        {
            var before = _d.Schedule.Gusts.Select(g => g.Start).ToList();
            _d.useTimelineSeed = false;
            _d.seed = 4242;
            var after = _d.Schedule.Gusts.Select(g => g.Start).ToList();
            Assert.AreEqual(4242, _d.EffectiveSeed);
            CollectionAssert.AreNotEqual(before, after);
        }

        [Test]
        public void EditingTheTimelineRebuildsTheSchedule()
        {
            int before = _d.Schedule.Strikes.Count;
            foreach (var p in _tl.phases) { var f = p.from; f.lightningPerMinute = 0f; p.from = f; var t = p.to; t.lightningPerMinute = 0f; p.to = t; }
            _tl.version++; // OnValidate does this when edited in the Inspector
            Assert.AreEqual(0, _d.Schedule.Strikes.Count);
            Assert.Greater(before, 0);
        }

        [Test]
        public void LoopingStartsAgain()
        {
            _tl.loop = true;
            _d.timeScale = 100f;
            int starts = 0;
            _d.PhaseStarted += (p, i) => { if (i == 0) starts++; };
            _d.Play();
            for (int i = 0; i < 400; i++) _d.Tick(0.5f);
            Assert.GreaterOrEqual(starts, 2);
            Assert.IsTrue(_d.IsPlaying);
        }

        [Test]
        public void PlayDoesNothingWithoutATimeline()
        {
            _d.timeline = null;
            _d.Play();
            Assert.IsFalse(_d.IsPlaying);
            _d.Tick(1f);
            Assert.AreEqual(0f, _d.Duration);
        }

        [Test]
        public void NextGustIsReported()
        {
            _d.Scrub(0f);
            var g = _d.NextGust;
            Assert.IsTrue(g.HasValue);
            Assert.AreEqual(g.Value.Start, _d.State.SecondsToNextGust, 0.01f);
        }
    }
}
