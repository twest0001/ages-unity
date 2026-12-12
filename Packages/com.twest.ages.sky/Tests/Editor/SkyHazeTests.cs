// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Sky.Components;
using Ages.Sky.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Sky.Tests
{
    /// <summary>A new fog keeps a courtyard crisp, and a dense one gets a one-click fix.</summary>
    public sealed class SkyHazeTests
    {
        [SetUp]
        public void EmptyScene() => EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        static SkyHeightFogSettings Dense(float density) => new SkyHeightFogSettings
        {
            densityPerM = density, heightFalloffPerM = 0.02f, secondHeightFalloffPerM = 0.02f, maxOpacity = 1f,
        };

        [Test]
        public void NewFogIsGentleAtHumanDistances()
        {
            var s = new SkyHeightFogSettings();
            Assert.IsTrue(SkySystem.Defaults(s));
            Assert.AreEqual(SkyHaze.HumanScaleDensityPerM, s.densityPerM);
            Assert.Less(SkyHaze.OpacityAt(s, 50f), 0.03f, "50 m is crisp");
            Assert.Greater(SkyHaze.OpacityAt(s, 2000f), 0.5f, "the far distance still hazes");
        }

        [Test]
        public void OpacityFollowsDensityStartAndHeight()
        {
            var s = Dense(0.01f);
            Assert.AreEqual(1f - Mathf.Exp(-0.2f), SkyHaze.OpacityAt(s, 20f), 1e-5f);
            s.startDistanceM = 10f;
            Assert.AreEqual(1f - Mathf.Exp(-0.1f), SkyHaze.OpacityAt(s, 20f), 1e-5f);
            Assert.Less(SkyHaze.OpacityAt(s, 20f, 100f), SkyHaze.OpacityAt(s, 20f), "fog thins with height");
        }

        [Test]
        public void DenseFogIsFlaggedOnlyInSmallScenes()
        {
            var s = Dense(0.03f);
            Assert.IsTrue(SkyHaze.TooDenseForScene(s, 40f));
            Assert.IsFalse(SkyHaze.TooDenseForScene(s, 5000f), "a landscape may want it");
            Assert.IsFalse(SkyHaze.TooDenseForScene(s, 0f), "no geometry, no judgement");
            Assert.IsFalse(SkyHaze.TooDenseForScene(Dense(SkyHaze.HumanScaleDensityPerM), 40f));
        }

        [Test]
        public void EveryFoggyPresetKeepsACourtyardReadable()
        {
            foreach (var kind in new[] { SkyPresetKind.EarthClear, SkyPresetKind.EarthHazy, SkyPresetKind.MarsLike, SkyPresetKind.FoggyValley })
            {
                var a = new SkyAtmosphereSettings(); var f = new SkyHeightFogSettings(); var c = new SkyCloudSettings();
                Assert.IsTrue(SkyPresets.Fill(kind, a, f, c));
                Assert.IsFalse(SkyHaze.TooDenseForScene(f, 40f), kind + " is milky at 20 m");
            }
        }

        [Test]
        public void InspectorOffersAFixForDenseFogInACourtyard()
        {
            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            floor.transform.localScale = new Vector3(30f, 1f, 40f);
            var go = new GameObject("Fog");
            var fog = go.AddComponent<AgesHeightFog>();
            fog.EnsureDefaults();
            fog.settings.densityPerM = 0.03f;

            var issue = SkyHazeCheck.For(fog).FirstOrDefault();
            Assert.NotNull(issue, "dense fog around a 40 m scene");
            Assert.NotNull(issue.Fix);
            Undo.IncrementCurrentGroup();
            issue.Fix();
            Assert.AreEqual(SkyHaze.HumanScaleDensityPerM, fog.settings.densityPerM);
            Assert.IsEmpty(SkyHazeCheck.For(fog).ToList());
            Undo.PerformUndo();
            Assert.AreEqual(0.03f, fog.settings.densityPerM, "the fix is one Undo step");
        }
    }
}
