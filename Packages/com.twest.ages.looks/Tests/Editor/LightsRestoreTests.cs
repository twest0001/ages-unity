// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Storm;
using NUnit.Framework;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Looks.Tests
{
    public class LightsRestoreTests
    {
        GameObject _root;
        readonly List<StormHouseLight> _houses = new List<StormHouseLight>();
        StormLightsRestore _wave;
        Transform _origin;

        // Three streets at x = 0, 50 and 100; five houses each along z.
        [SetUp]
        public void SetUp()
        {
            _root = new GameObject("Lights Test");
            _origin = new GameObject("Power station").transform;
            _origin.SetParent(_root.transform);
            _origin.position = new Vector3(-30f, 0f, 0f);
            string[] names = { "Maple Street", "Oak Street", "Pine Street" };
            for (int s = 2; s >= 0; s--) // created far to near so the order is not an accident of creation
                for (int i = 0; i < 5; i++)
                {
                    var go = new GameObject($"{names[s]} {i}");
                    go.transform.SetParent(_root.transform);
                    go.transform.position = new Vector3(s * 50f, 0f, i * 12f);
                    var l = new GameObject("Lamp").AddComponent<Light>();
                    l.transform.SetParent(go.transform, false);
                    l.type = LightType.Point;
                    l.intensity = 4f;
                    var h = go.AddComponent<StormHouseLight>();
                    h.street = names[s];
                    _houses.Add(h);
                }
            _wave = _root.AddComponent<StormLightsRestore>();
            _wave.origin = _origin;
            _wave.followDirector = false;
        }

        [TearDown]
        public void TearDown()
        {
            Object.DestroyImmediate(_root);
            _houses.Clear();
        }

        static float Intensity(StormHouseLight h) => h.GetComponentInChildren<Light>(true).enabled ? h.GetComponentInChildren<Light>(true).intensity : 0f;

        [Test]
        public void HousesAreLitAtFirst()
        {
            Assert.AreEqual(15, StormHouseLight.All.Count);
            Assert.IsTrue(_houses.All(h => h.Level == 1f && Intensity(h) == 4f));
            Assert.IsFalse(_wave.IsRestoring);
        }

        [Test]
        public void PowerOutSwitchesEveryHouseOff()
        {
            _wave.PowerOut();
            for (int i = 0; i < 60; i++) _wave.Tick(0.1f);
            Assert.IsTrue(_houses.All(h => h.Level == 0f && !h.GetComponentInChildren<Light>(true).enabled));
        }

        [Test]
        public void RestoreLightsStreetsInOrderFromThePowerStation()
        {
            _wave.PowerOut();
            for (int i = 0; i < 60; i++) _wave.Tick(0.1f);
            var order = new List<string>();
            int completed = 0;
            _wave.StreetRestored += (name, n) => { order.Add(name); Assert.AreEqual(5, n); };
            _wave.Completed += () => completed++;
            _wave.BeginRestore();
            Assert.IsTrue(_wave.IsRestoring);
            for (int i = 0; i < 1200 && _wave.IsRestoring; i++) _wave.Tick(0.05f);
            CollectionAssert.AreEqual(new[] { "Maple Street", "Oak Street", "Pine Street" }, order);
            Assert.AreEqual(1, completed);
            Assert.IsTrue(_houses.All(h => h.Level == 1f), "everything is back");
            Assert.IsTrue(_houses.All(h => Mathf.Approximately(Intensity(h), 4f)), "at the authored brightness");
        }

        [Test]
        public void TheWaveTravelsOutward()
        {
            _wave.PowerOut();
            for (int i = 0; i < 60; i++) _wave.Tick(0.1f);
            _wave.BeginRestore();
            // After a little over one street delay only the first street has started.
            _wave.Tick(_wave.secondsBetweenStreets + 2f);
            bool anyMaple = _houses.Where(h => h.street == "Maple Street").Any(h => h.Level > 0f);
            bool anyPine = _houses.Where(h => h.street == "Pine Street").Any(h => h.Level > 0f);
            Assert.IsTrue(anyMaple);
            Assert.IsFalse(anyPine, "the farthest street is still dark");
        }

        [Test]
        public void TheSameSeedFlickersTheSameWay()
        {
            float[] Sample(int seed)
            {
                var w = _wave;
                w.seed = seed;
                w.PowerOut();
                for (int i = 0; i < 60; i++) w.Tick(0.1f);
                w.BeginRestore();
                w.Tick(2.2f);
                return _houses.Select(h => h.Level).ToArray();
            }
            var a = Sample(5);
            _wave.ResetToPowered();
            var b = Sample(5);
            CollectionAssert.AreEqual(a, b);
        }

        [Test]
        public void SeekShowsAnyMomentOfTheWaveWithoutEvents()
        {
            int events = 0;
            _wave.StreetRestored += (_, __) => events++;
            _wave.Completed += () => events++;
            _wave.Seek(0.01f);
            Assert.IsTrue(_houses.Where(h => h.street == "Pine Street").All(h => h.Level == 0f));
            _wave.Seek(_wave.RestoreDuration + 1f);
            Assert.IsTrue(_houses.All(h => h.Level == 1f));
            Assert.AreEqual(0, events);
            Assert.IsFalse(_wave.IsRestoring);
        }

        [Test]
        public void ResetPutsEveryoneBack()
        {
            _wave.PowerOut();
            _wave.ResetToPowered();
            Assert.IsTrue(_houses.All(h => h.Level == 1f));
        }

        [Test]
        public void HousesWithoutAStreetAreGroupedIntoBlocks()
        {
            foreach (var h in _houses) h.street = "";
            _wave.blockSizeMeters = 20f;
            _wave.PowerOut();
            for (int i = 0; i < 60; i++) _wave.Tick(0.1f);
            var names = new List<string>();
            _wave.StreetRestored += (n, c) => names.Add(n);
            _wave.BeginRestore();
            for (int i = 0; i < 2000 && _wave.IsRestoring; i++) _wave.Tick(0.05f);
            Assert.GreaterOrEqual(names.Count, 3);
            StringAssert.StartsWith("Block ", names[0]);
            Assert.IsTrue(_houses.All(h => h.Level == 1f));
        }

        [Test]
        public void RemovingAHouseRebuildsThePlan()
        {
            float before = _wave.RestoreDuration;
            Object.DestroyImmediate(_houses[0].gameObject);
            _houses.RemoveAt(0);
            Assert.AreEqual(14, _wave.HouseCount);
            _wave.PowerOut();
            for (int i = 0; i < 60; i++) _wave.Tick(0.1f);
            _wave.BeginRestore();
            for (int i = 0; i < 1200 && _wave.IsRestoring; i++) _wave.Tick(0.05f);
            Assert.IsTrue(_houses.All(h => h.Level == 1f));
            Assert.Greater(before, 0f);
        }

        [Test]
        public void EmissiveWindowsFollowTheLevel()
        {
            var h = _houses[0];
            var window = GameObject.CreatePrimitive(PrimitiveType.Quad);
            window.transform.SetParent(h.transform, false);
            h.glowRenderers = new[] { window.GetComponent<Renderer>() };
            h.SetLevel(0.5f);
            var block = new MaterialPropertyBlock();
            h.glowRenderers[0].GetPropertyBlock(block);
            Assert.AreEqual(h.glowColor.r * 0.5f, block.GetColor("_EmissionColor").r, 1e-3f);
            h.SetLevel(0f);
            h.glowRenderers[0].GetPropertyBlock(block);
            Assert.AreEqual(0f, block.GetColor("_EmissionColor").r, 1e-5f);
        }

        // ---- with the storm director ---------------------------------------------------------------------------

        [Test]
        public void TheDirectorsPowerEventsDriveTheLights()
        {
            var tl = StormPresets.Create(StormType.Thunderstorm);
            var go = new GameObject("Director");
            go.transform.SetParent(_root.transform);
            try
            {
                var d = go.AddComponent<StormDirector>();
                d.timeline = tl;
                d.playOnStart = false;
                _wave.followDirector = true;
                _wave.director = d;
                _wave.enabled = false; _wave.enabled = true; // rebind
                d.BeginPreview();
                d.Play();
                int peak = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                int aftermath = tl.phases.Count - 1;
                bool sawDark = false, sawRestoring = false;
                for (int i = 0; i < 100000 && d.IsPlaying; i++)
                {
                    d.Tick(0.1f);
                    _wave.Tick(0.1f);
                    float t = d.Time;
                    if (t > tl.PhaseStart(peak) + 10f && t < tl.PhaseStart(aftermath) - 1f)
                    {
                        sawDark = true;
                        Assert.IsTrue(_houses.All(h => h.Level == 0f), $"dark in the peak at {t:0}s");
                    }
                    if (t > tl.PhaseStart(aftermath) + 4f && t < tl.PhaseStart(aftermath) + 12f) sawRestoring |= _houses.Any(h => h.Level > 0f) && _houses.Any(h => h.Level < 1f);
                }
                Assert.IsTrue(sawDark);
                Assert.IsTrue(sawRestoring, "the wave is under way early in the aftermath");
                for (int i = 0; i < 400; i++) _wave.Tick(0.1f);
                Assert.IsTrue(_houses.All(h => h.Level == 1f), "everyone is back at the end");
                d.EndPreview();
            }
            finally { Object.DestroyImmediate(tl); }
        }

        [Test]
        public void ScrubbingTheStormShowsThePowerStateAtThatTime()
        {
            var tl = StormPresets.Create(StormType.Hurricane);
            var go = new GameObject("Director");
            go.transform.SetParent(_root.transform);
            try
            {
                var d = go.AddComponent<StormDirector>();
                d.timeline = tl;
                _wave.followDirector = true;
                _wave.director = d;
                _wave.enabled = false; _wave.enabled = true;
                d.BeginPreview();
                d.Scrub(5f);
                Assert.IsTrue(_houses.All(h => h.Level == 1f), "powered before the storm");
                int peak = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                d.Scrub(tl.PhaseStart(peak) + 30f);
                Assert.IsTrue(_houses.All(h => h.Level == 0f), "out at the peak");
                int eye = tl.phases.FindIndex(p => p.kind == StormPhaseKind.Eye);
                d.Scrub(tl.PhaseStart(eye) + 30f);
                Assert.IsTrue(_houses.All(h => h.Level == 0f), "still out in the eye");
                int after = tl.phases.Count - 1;
                d.Scrub(tl.PhaseStart(after) + 4f);
                Assert.IsTrue(_houses.Any(h => h.Level > 0f) && _houses.Any(h => h.Level == 0f), "part of the town is back");
                d.Scrub(tl.PhaseStart(after) + 200f);
                Assert.IsTrue(_houses.All(h => h.Level == 1f), "all back");
                d.Scrub(5f);
                Assert.IsTrue(_houses.All(h => h.Level == 1f));
                d.EndPreview();
            }
            finally { Object.DestroyImmediate(tl); }
        }
    }
}
