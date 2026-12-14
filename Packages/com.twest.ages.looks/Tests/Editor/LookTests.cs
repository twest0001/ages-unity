// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Storm;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using Object = UnityEngine.Object;

namespace Ages.Looks.Tests
{
    public class LookTests
    {
        [Test]
        public void DefaultLooksTellTheStory()
        {
            var calm = LookDefaults.For(StormPhaseKind.Calm);
            var peak = LookDefaults.For(StormPhaseKind.Peak);
            var eye = LookDefaults.For(StormPhaseKind.Eye);
            var dusk = LookDefaults.For(StormPhaseKind.Aftermath);
            Assert.Less(peak.sunIntensity, calm.sunIntensity * 0.4f, "the peak is much darker than the calm");
            Assert.Greater(peak.fogDensity, calm.fogDensity * 1.3f, "thick spray at the peak");
            Assert.LessOrEqual(peak.fogDensity, calm.fogDensity * 1.75f, "but not thick enough to flatten a scene into grey");
            Assert.LessOrEqual(LookDefaults.For(StormPhaseKind.BackWall).fogDensity, calm.fogDensity * 1.75f);
            Assert.Less(peak.saturation, 0f);
            Assert.Greater(eye.sunIntensity, calm.sunIntensity, "bright sun in the eye");
            Assert.Less(eye.fogDensity, calm.fogDensity, "clear air in the eye");
            Assert.Greater(eye.skyTint.b, eye.skyTint.r, "blue sky");
            Assert.IsTrue(eye.overrideSunAngle);
            Assert.IsTrue(dusk.overrideSunAngle);
            Assert.Less(dusk.sunElevationDeg, 12f, "low evening sun");
            Assert.Greater(dusk.sunTint.r, dusk.sunTint.b, "warm light");
            Assert.Greater(dusk.bloom, calm.bloom, "windows glow");
            Assert.IsFalse(calm.overrideSunAngle);
        }

        [Test]
        public void EveryPhaseKindHasANamedDefault()
        {
            foreach (StormPhaseKind kind in System.Enum.GetValues(typeof(StormPhaseKind)))
                Assert.IsNotEmpty(LookDefaults.NameFor(kind));
            Assert.AreEqual("Calm afternoon", LookDefaults.NameFor(StormPhaseKind.Calm));
            Assert.AreEqual("Dark peak storm", LookDefaults.NameFor(StormPhaseKind.Peak));
            Assert.AreEqual("Hurricane eye, blue sky", LookDefaults.NameFor(StormPhaseKind.Eye));
            Assert.AreEqual("Dusk aftermath", LookDefaults.NameFor(StormPhaseKind.Aftermath));
        }

        [Test]
        public void LerpEndsAreExactAndTheMiddleIsBetween()
        {
            var a = LookDefaults.For(StormPhaseKind.Calm);
            var b = LookDefaults.For(StormPhaseKind.Peak);
            Assert.IsTrue(LookValues.Lerp(a, b, 0f).Approximately(a));
            Assert.IsTrue(LookValues.Lerp(a, b, 1f).Approximately(b));
            var m = LookValues.Lerp(a, b, 0.5f);
            Assert.AreEqual((a.sunIntensity + b.sunIntensity) / 2f, m.sunIntensity, 1e-4f);
            Assert.AreEqual((a.fogDensity + b.fogDensity) / 2f, m.fogDensity, 1e-4f);
            Assert.IsTrue(LookValues.Neutral.Approximately(LookValues.Neutral));
            Assert.IsFalse(a.Approximately(b));
        }

        [Test]
        public void LookSetFallsBackToTheNearestEarlierLook()
        {
            var set = ScriptableObject.CreateInstance<LookSet>();
            try
            {
                var calm = LookPreset.Create("c", LookDefaults.For(StormPhaseKind.Calm));
                var peak = LookPreset.Create("p", LookDefaults.For(StormPhaseKind.Peak));
                set.slots.Add(new LookSlot { kind = StormPhaseKind.Calm, preset = calm });
                set.slots.Add(new LookSlot { kind = StormPhaseKind.Peak, preset = peak });
                Assert.AreSame(calm, set.Get(StormPhaseKind.BuildUp));
                Assert.AreSame(peak, set.Get(StormPhaseKind.Eye));
                Assert.AreSame(peak, set.Get(StormPhaseKind.Aftermath));
                var empty = ScriptableObject.CreateInstance<LookSet>();
                Assert.IsNull(empty.Get(StormPhaseKind.Peak));
                Assert.IsTrue(empty.ValuesFor(StormPhaseKind.Peak).Approximately(LookValues.Neutral));
                Object.DestroyImmediate(empty);
                Object.DestroyImmediate(calm);
                Object.DestroyImmediate(peak);
            }
            finally { Object.DestroyImmediate(set); }
        }

        [Test]
        public void TheSetBlendsTheCurrentLookTowardTheNextOne()
        {
            var set = LookDefaults.CreateSet();
            var tl = StormPresets.Create(StormType.Thunderstorm);
            try
            {
                var mid = tl.PhaseStart(1) - 10f; // halfway through the crossfade from calm to build-up
                var s = tl.Evaluate(mid, null);
                Assert.AreEqual(StormPhaseKind.Calm, s.Kind);
                Assert.AreEqual(StormPhaseKind.BuildUp, s.NextKind);
                var v = set.Blend(s);
                var a = set.ValuesFor(StormPhaseKind.Calm);
                var b = set.ValuesFor(StormPhaseKind.BuildUp);
                Assert.IsTrue(v.Approximately(LookValues.Lerp(a, b, s.BlendToNext)));
                Assert.That(v.sunIntensity, Is.InRange(b.sunIntensity, a.sunIntensity));
                // Start and end of the storm are the pure looks.
                Assert.IsTrue(set.Blend(tl.Evaluate(1f, null)).Approximately(a));
            }
            finally { Object.DestroyImmediate(tl); foreach (var s in set.slots) Object.DestroyImmediate(s.preset); Object.DestroyImmediate(set); }
        }

        [Test]
        public void TheSunGlidesFromTheSceneAngleToALooksAngle()
        {
            var set = LookDefaults.CreateSet();
            try
            {
                var s = new StormState { Kind = StormPhaseKind.Peak, NextKind = StormPhaseKind.Eye, BlendToNext = 0f };
                var v0 = set.Blend(s, 33f, 100f);
                Assert.AreEqual(33f, v0.sunElevationDeg, 1e-3f); // starts at the scene angle
                s.BlendToNext = 0.5f;
                var v1 = set.Blend(s, 33f, 100f);
                Assert.IsTrue(v1.overrideSunAngle);
                Assert.That(v1.sunElevationDeg, Is.InRange(33f, 62f));
                s.BlendToNext = 1f;
                Assert.AreEqual(62f, set.Blend(s, 33f, 100f).sunElevationDeg, 1e-3f);
            }
            finally { foreach (var sl in set.slots) Object.DestroyImmediate(sl.preset); Object.DestroyImmediate(set); }
        }

        [Test]
        public void TheBlenderGradesThroughAGlobalVolumeAndPutsItBack()
        {
            var tl = StormPresets.Create(StormType.Thunderstorm);
            var set = LookDefaults.CreateSet();
            var go = new GameObject("Looks");
            try
            {
                var d = go.AddComponent<StormDirector>();
                d.timeline = tl;
                d.playOnStart = false;
                var b = go.AddComponent<LookBlender>();
                b.looks = set;
                b.driveSky = false;
                d.BeginPreview();
                d.Scrub(tl.PhaseStart(2) + 60f); // the peak
                var volume = go.GetComponentInChildren<Volume>(true);
                Assert.IsNotNull(volume, "a global volume carries the grade");
                Assert.IsTrue(volume.isGlobal);
                Assert.IsTrue(volume.sharedProfile.TryGet(out ColorAdjustments grade));
                Assert.Less(grade.saturation.value, -15f, "drained color at the peak");
                Assert.Less(grade.postExposure.value, -0.1f);
                Assert.IsTrue(volume.sharedProfile.TryGet(out Vignette vig));
                Assert.Greater(vig.intensity.value, 0.3f);
                Assert.Less(b.Current.sunIntensity, 0.45f);
                d.Scrub(0f);
                Assert.Greater(b.Current.sunIntensity, 0.9f, "bright again in the calm");
                d.EndPreview();
                Assert.IsNull(go.GetComponentInChildren<Volume>(true), "the volume is removed");
            }
            finally
            {
                Object.DestroyImmediate(go);
                Object.DestroyImmediate(tl);
                foreach (var s in set.slots) Object.DestroyImmediate(s.preset);
                Object.DestroyImmediate(set);
            }
        }

        [Test]
        public void StrengthZeroLeavesTheSceneAsAuthored()
        {
            var tl = StormPresets.Create(StormType.Thunderstorm);
            var set = LookDefaults.CreateSet();
            var go = new GameObject("Looks");
            try
            {
                var d = go.AddComponent<StormDirector>();
                d.timeline = tl;
                var b = go.AddComponent<LookBlender>();
                b.looks = set; b.driveSky = false; b.strength = 0f;
                d.BeginPreview();
                d.Scrub(tl.PhaseStart(2) + 60f);
                Assert.AreEqual(1f, b.Current.sunIntensity, 1e-3f);
                Assert.AreEqual(0f, b.Current.saturation, 1e-3f);
                d.EndPreview();
            }
            finally
            {
                Object.DestroyImmediate(go);
                Object.DestroyImmediate(tl);
                foreach (var s in set.slots) Object.DestroyImmediate(s.preset);
                Object.DestroyImmediate(set);
            }
        }

        [Test]
        public void ThePostOnlyChangeLeavesTheSkyClean()
        {
            var go = new GameObject("Looks");
            try
            {
                var fog = go.AddComponent<Ages.Sky.Components.AgesHeightFog>();
                var clouds = go.AddComponent<Ages.Sky.Components.AgesVolumetricClouds>();
                var atmosphere = go.AddComponent<Ages.Sky.Components.AgesSkyAtmosphere>();
                Assume.That(fog.EnsureDefaults() && clouds.EnsureDefaults() && atmosphere.EnsureDefaults(), "native sky library");
                var b = go.AddComponent<LookBlender>();
                b.drivePost = false;
                var v = LookValues.Neutral;
                v.fogDensity = 2f;
                b.Apply(v);
                int fogVersion = fog.Version, cloudVersion = clouds.Version, atmosphereVersion = atmosphere.Version;

                v.exposure -= 0.5f; v.saturation -= 10f; // post only
                b.Apply(v);
                Assert.AreEqual(fogVersion, fog.Version, "fog untouched by a grade change");
                Assert.AreEqual(cloudVersion, clouds.Version);
                Assert.AreEqual(atmosphereVersion, atmosphere.Version);

                v.fogDensity = 3f;
                b.Apply(v);
                Assert.Greater(fog.Version, fogVersion, "a fog change is sent");
                Assert.AreEqual(cloudVersion, clouds.Version, "the clouds did not change");
                b.Restore();
            }
            finally { Object.DestroyImmediate(go); }
        }
    }
}
