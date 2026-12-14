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

        const float Ln2 = 0.69314718f;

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
            Assert.Greater(SkyHaze.OpacityAt(s, 2000f), 0.3f, "the far distance still hazes");
        }

        [Test]
        public void OpacityFollowsDensityStartAndHeight()
        {
            var s = Dense(0.01f);
            // The shader's level ray: transmittance 2^(-density * ln 2 * distance).
            Assert.AreEqual(1f - Mathf.Pow(2f, -0.01f * Ln2 * 20f), SkyHaze.OpacityAt(s, 20f), 1e-5f);
            s.startDistanceM = 10f;
            Assert.AreEqual(1f - Mathf.Pow(2f, -0.01f * Ln2 * 10f), SkyHaze.OpacityAt(s, 20f), 1e-5f);
            Assert.Less(SkyHaze.OpacityAt(s, 20f, 100f), SkyHaze.OpacityAt(s, 20f), "fog thins with height");
        }

        [Test]
        public void DenseFogIsFlaggedOnlyInSmallScenes()
        {
            var s = Dense(0.05f);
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
        [Test]
        public void SlantedRaysFollowTheShaderLineIntegral()
        {
            var s = Dense(0.01f);
            var eye = new Vector3(3f, 12f, -4f);
            Assert.AreEqual(SkyHaze.OpacityAt(s, 100f, 2f), SkyHaze.Opacity(s, 10f, eye, eye + new Vector3(60f, 0f, 80f)), 1e-5f,
                            "a level ray is OpacityAt");
            float level = SkyHaze.Opacity(s, 0f, Vector3.zero, new Vector3(100f, 0f, 0f));
            float up = SkyHaze.Opacity(s, 0f, Vector3.zero, new Vector3(80f, 60f, 0f));
            float down = SkyHaze.Opacity(s, 0f, new Vector3(0f, 60f, 0f), new Vector3(80f, 0f, 0f));
            Assert.Less(up, level, "a ray climbing out of the fog sees less of it");
            Assert.AreEqual(up, down, 1e-4f, "the same path either way round");

            // Exact integral of density * 2^(-k h) along the slanted ray, with the shader's 2^(-x) transmittance.
            float k = s.heightFalloffPerM, rise = 60f, length = 100f;
            float exact = 0.01f * length * (1f - Mathf.Pow(2f, -k * rise)) / (k * rise);
            Assert.AreEqual(1f - Mathf.Pow(2f, -exact), up, 1e-4f);
        }

        [Test]
        public void EndCutoffAndMaxOpacityAreHonoured()
        {
            var s = Dense(0.01f);
            float far = SkyHaze.Opacity(s, 0f, Vector3.zero, new Vector3(500f, 0f, 0f));
            s.endDistanceM = 100f;
            Assert.AreEqual(SkyHaze.Opacity(s, 0f, Vector3.zero, new Vector3(100f, 0f, 0f)),
                            SkyHaze.Opacity(s, 0f, Vector3.zero, new Vector3(500f, 0f, 0f)), 1e-5f, "nothing past the end distance");
            s.endDistanceM = 0f;
            s.maxOpacity = 0.3f;
            Assert.AreEqual(0.3f, SkyHaze.Opacity(s, 0f, Vector3.zero, new Vector3(500f, 0f, 0f)), 1e-5f);
            s.maxOpacity = 1f;
            s.cutoffDistanceM = 400f;
            Assert.AreEqual(0f, SkyHaze.Opacity(s, 0f, Vector3.zero, new Vector3(500f, 0f, 0f)), 1e-6f, "past the cutoff: no fog");
            Assert.Greater(far, 0.5f);
        }

        [Test]
        public void BoundaryFogIsWorldAnchored()
        {
            var s = Dense(0f);
            s.boundary = new SkyFogBoundarySettings
            {
                enabled = true, center = new Vector3(1000f, 0f, -500f), halfSizeM = new Vector2(100f, 100f),
                falloffM = 50f, densityPerM = 0.01f, heightFalloffPerM = 0f, maxOpacity = 1f,
            };
            var c = s.boundary.center;
            Assert.AreEqual(0f, SkyHaze.Opacity(s, 0f, c, c + new Vector3(90f, 0f, -90f)), 1e-6f, "clear inside the box");

            // From the centre out to 300 m: half the 50 m ramp, then 150 m at full density.
            float expected = 1f - Mathf.Exp(-0.01f * (25f + 150f));
            Assert.AreEqual(expected, SkyHaze.Opacity(s, 0f, c, c + new Vector3(300f, 0f, 0f)), 1e-4f);
            Assert.AreEqual(expected, SkyHaze.Opacity(s, 0f, c + new Vector3(300f, 0f, 0f), c), 1e-4f, "the same from outside looking in");

            // The same wall wherever the camera is: from a camera beside the box, the same 300 m point.
            var side = c + new Vector3(0f, 0f, 60f);
            Assert.Greater(SkyHaze.Opacity(s, 0f, side, c + new Vector3(300f, 0f, 60f)), 0.8f);
            Assert.AreEqual(0f, SkyHaze.Opacity(s, 0f, side, c + new Vector3(-80f, 0f, 60f)), 1e-6f);

            // Thinner with height, and off when disabled.
            s.boundary.heightFalloffPerM = 0.05f;
            Assert.Less(SkyHaze.Opacity(s, 0f, c + new Vector3(0f, 200f, 0f), c + new Vector3(300f, 200f, 0f)), 0.01f);
            s.boundary.enabled = false;
            Assert.AreEqual(0f, SkyHaze.Opacity(s, 0f, c, c + new Vector3(300f, 0f, 0f)), 1e-6f);
        }

        [Test]
        public void BoundaryHorizonColourIsPacked()
        {
            var b = new SkyFogBoundarySettings { enabled = true, horizonColor = 0.75f };
            SkyFogBoundary.Pack(b, 0f, Vector3.zero, out _, out _, out var c, out var d, 6f);
            Assert.AreEqual(0.75f, d.x, 1e-6f);
            Assert.AreEqual(6f * Mathf.Deg2Rad, c.w, 1e-6f);
            b.horizonColor = 3f;
            SkyFogBoundary.Pack(b, 0f, Vector3.zero, out _, out _, out _, out d);
            Assert.AreEqual(1f, d.x, 1e-6f, "clamped");
            SkyFogBoundary.Pack(null, 0f, Vector3.zero, out _, out _, out _, out d);
            Assert.AreEqual(0f, d.x);
        }
    }
}
