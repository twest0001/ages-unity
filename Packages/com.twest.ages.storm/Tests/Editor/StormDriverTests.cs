// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Threading;
using Ages.Wind;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Storm.Tests
{
    /// <summary>Drivers apply the storm while the director previews and put the scene back when it stops.</summary>
    public class StormDriverTests
    {
        GameObject _root;
        StormDirector _d;
        StormTimeline _tl;

        [SetUp]
        public void SetUp()
        {
            _tl = StormPresets.Create(StormType.Flood, 9);
            _root = new GameObject("Test Storm");
            _d = _root.AddComponent<StormDirector>();
            _d.timeline = _tl;
            _d.playOnStart = false;
        }

        [TearDown]
        public void TearDown()
        {
            _d.EndPreview();
            Object.DestroyImmediate(_root);
            Object.DestroyImmediate(_tl);
        }

        float PeakTime => _tl.PhaseStart(2) + 60f;

        [Test]
        public void NothingChangesUntilThePreviewStarts()
        {
            var plane = new GameObject("Plane").transform;
            plane.SetParent(_root.transform);
            var w = _root.AddComponent<StormWaterDriver>();
            w.floodObjects = new[] { plane };
            _d.Scrub(PeakTime);
            Assert.AreEqual(0f, plane.position.y, 1e-5f);
        }

        [Test]
        public void WaterRisesWithTheFloodAndComesBack()
        {
            var plane = new GameObject("Plane").transform;
            plane.SetParent(_root.transform);
            plane.position = new Vector3(0f, 1f, 0f);
            var w = _root.AddComponent<StormWaterDriver>();
            w.floodObjects = new[] { plane };
            _d.BeginPreview();
            _d.Scrub(PeakTime);
            _tl.ValuesAt(PeakTime, out var v);
            Assert.Greater(v.waterLevelM, 1f);
            Assert.AreEqual(1f + v.waterLevelM, plane.position.y, 1e-3f);
            Assert.AreEqual(v.waterLevelM, w.CurrentLevelM, 1e-3f);
            _d.Scrub(0f);
            Assert.AreEqual(1f, plane.position.y, 1e-3f);
            _d.Scrub(PeakTime);
            _d.EndPreview();
            Assert.AreEqual(1f, plane.position.y, 1e-5f, "put back after the preview");
        }

        [Test]
        public void WaterScaleScalesTheLevel()
        {
            var plane = new GameObject("Plane").transform;
            plane.SetParent(_root.transform);
            var w = _root.AddComponent<StormWaterDriver>();
            w.floodObjects = new[] { plane };
            w.scale = 0.5f;
            _d.BeginPreview();
            _d.Scrub(PeakTime);
            _tl.ValuesAt(PeakTime, out var v);
            Assert.AreEqual(v.waterLevelM * 0.5f, plane.position.y, 1e-3f);
        }

        [Test]
        public void RainFallsInTheStormAndTheHelperObjectsGoAway()
        {
            var rain = _root.AddComponent<StormPrecipitationDriver>();
            _d.BeginPreview();
            _d.Scrub(PeakTime);
            Assert.IsNotNull(rain.System, "the rain system exists while previewing");
            Assert.Greater(rain.System.emission.rateOverTime.constant, rain.maxRatePerSecond * 0.5f);
            Assert.AreEqual(1, _root.transform.childCount);
            for (int i = 0; i < 30; i++) rain.ManualUpdate(0.05f);
            Assert.Greater(rain.System.particleCount, 100, "drops are in the air");
            _d.Scrub(0f);
            Assert.AreEqual(0f, rain.System.emission.rateOverTime.constant, "dry in the calm");
            _d.EndPreview();
            Assert.AreEqual(0, _root.transform.childCount, "no helper object is left behind");
        }

        [Test]
        public void HailAndIceUseTheirOwnLook()
        {
            foreach (var type in new[] { StormType.Hail, StormType.IceStorm })
            {
                Object.DestroyImmediate(_tl);
                _tl = StormPresets.Create(type, 9);
                _d.timeline = _tl;
                var rain = _root.AddComponent<StormPrecipitationDriver>();
                _d.BeginPreview();
                int peak = _tl.phases.FindIndex(p => p.kind == StormPhaseKind.Peak);
                _d.Scrub(_tl.PhaseStart(peak) + 60f);
                float speed = rain.System.main.startSpeed.constant;
                Assert.Less(speed, 31f);
                if (type == StormType.Hail) Assert.AreEqual(30f, speed, 0.01f); else Assert.AreEqual(14f, speed, 0.01f);
                _d.EndPreview();
                Object.DestroyImmediate(rain);
            }
        }

        [Test]
        public void LightningFlashesThenFadesAndPutsTheLightOut()
        {
            var l = _root.AddComponent<StormLightningDriver>();
            _d.BeginPreview();
            _d.Scrub(PeakTime);
            l.TriggerStrike(new StormStrike(PeakTime, 90f, 800f, 1f, 1));
            Thread.Sleep(90);
            l.ManualUpdate(0.1f);
            var light = _root.GetComponentInChildren<Light>();
            Assert.IsNotNull(light);
            Assert.Greater(light.intensity, 0.5f, "bright at the peak of the flash");
            Assert.IsTrue(light.enabled);
            Thread.Sleep(300);
            l.ManualUpdate(0.3f);
            Assert.IsFalse(light.enabled, "dark again after the flash");
            _d.EndPreview();
            Assert.AreEqual(0, _root.GetComponentsInChildren<Light>(true).Length, "the flash light is removed");
        }

        [Test]
        public void ThunderFollowsTheFlashByDistance()
        {
            var s = new StormStrike(0f, 0f, 3430f, 1f, 1);
            Assert.AreEqual(10f, s.ThunderDelay, 1e-4f);
        }

        [Test]
        public void WindSourcesFollowTheStormAndAreRestored()
        {
            var src = new GameObject("Source").AddComponent<WindSource>();
            src.transform.SetParent(_root.transform);
            src.type = WindSource.SourceType.Directional;
            src.speed = 3f;
            src.strength = 1f;
            var drv = _root.AddComponent<StormWindDriver>();
            drv.sources = new[] { src };
            _d.BeginPreview();
            _d.Scrub(PeakTime);
            _tl.ValuesAt(PeakTime, out var v);
            Assert.AreEqual(v.windSpeed, src.speed, 0.01f);
            Assert.Greater(src.strength, 0.5f);
            Assert.AreEqual(Quaternion.Euler(0f, v.windDirectionDeg, 0f).eulerAngles.y, src.transform.rotation.eulerAngles.y, 0.1f);
            _d.EndPreview();
            Assert.AreEqual(3f, src.speed, 1e-5f);
            Assert.AreEqual(1f, src.strength, 1e-5f);
        }

        [Test]
        public void TheWindWorldFollowsTheStormWithoutAChangeLimitAndIsRestored()
        {
            var world = _root.AddComponent<WindWorld>();
            world.speed = 3f;
            world.speedChangeRate = 10f;
            var drv = _root.AddComponent<StormWindDriver>();
            drv.world = world;
            _d.BeginPreview();
            _d.Scrub(PeakTime);
            Assert.AreEqual(_d.State.Values.windSpeed, world.speed, 0.01f);
            Assert.AreEqual(0f, world.speedChangeRate, "gusts and scrubs reach the wind world in full");
            _d.EndPreview();
            Assert.AreEqual(3f, world.speed, 1e-5f);
            Assert.AreEqual(10f, world.speedChangeRate, 1e-5f);
        }

        [Test]
        public void DriversFindTheDirectorByThemselves()
        {
            var plane = new GameObject("Plane").transform;
            var other = new GameObject("Other");
            try
            {
                var w = other.AddComponent<StormWaterDriver>();
                w.floodObjects = new[] { plane };
                _d.BeginPreview();
                _d.Scrub(PeakTime);
                Assert.Greater(plane.position.y, 0.5f);
            }
            finally { Object.DestroyImmediate(other); Object.DestroyImmediate(plane.gameObject); }
        }
    }
}
