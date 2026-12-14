// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Sky;
using Ages.Sky.Components;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Tests
{
    /// <summary>The ambient the clear-sky capture misses: night, overcast, plain directional lights.</summary>
    public class SkyAmbientFillTests
    {
        static readonly Vector3[] s_Probe = { Vector3.up, Vector3.down, Vector3.right, Vector3.forward };

        static Color Eval(SphericalHarmonicsL2 sh, Vector3 dir)
        {
            var c = new Color[1];
            sh.Evaluate(new[] { dir }, c);
            return c[0];
        }

        static Vector3 ToLight(float elevationDeg, float azimuthDeg = 30f)
        {
            float e = elevationDeg * Mathf.Deg2Rad, a = azimuthDeg * Mathf.Deg2Rad;
            return new Vector3(Mathf.Cos(e) * Mathf.Cos(a), Mathf.Sin(e), Mathf.Cos(e) * Mathf.Sin(a));
        }

        static SkyFillSky Clear(float rho = 0.15f) => new SkyFillSky
        {
            cloudTransmittance = Color.white, groundAlbedo = rho, clearSkyScatter = 0.13f, nightSky = Color.black,
        };

        [Test]
        public void UniformRadianceMatchesUnityAmbientConvention()
        {
            // A uniform night sky over a white ground is a uniform radiance of 1 everywhere: the probe
            // must evaluate to 1 in every direction, the same as Unity's own AddAmbientLight(white).
            var sky = Clear(1f);
            sky.nightSky = Color.white;
            var sh = SkyAmbientFill.Compose(new SphericalHarmonicsL2(), ReadOnlySpan<SkyFillLight>.Empty, sky);
            var unity = new SphericalHarmonicsL2();
            unity.AddAmbientLight(Color.white);
            foreach (var d in s_Probe)
            {
                Assert.AreEqual(1f, Eval(sh, d).g, 0.02f, $"fill at {d} (c0 {sh[1, 0]:F4})");
                Assert.AreEqual(Eval(unity, d).g, Eval(sh, d).g, 0.02f, $"unity at {d}");
            }
        }

        [Test]
        public void ClearSkyWithOnlyAtmosphereLightsKeepsTheCapture()
        {
            var captured = new SphericalHarmonicsL2();
            captured.AddAmbientLight(new Color(0.1f, 0.18f, 0.35f));
            captured.AddDirectionalLight(Vector3.up, Color.white, 0.2f);
            var sun = new[] { new SkyFillLight { directionToLight = ToLight(50f), color = Color.white * 3f, inCapture = true } };
            var sh = SkyAmbientFill.Compose(captured, sun, Clear());
            for (int ch = 0; ch < 3; ch++)
                for (int i = 0; i < 9; i++)
                    Assert.AreEqual(captured[ch, i], sh[ch, i], 1e-6f, $"coefficient {ch},{i}");
        }

        [Test]
        public void NightProbeIsNotZeroUnderAPlainMoonLight()
        {
            // The bug: sun below the horizon, the capture is black, the moon is a plain directional light.
            var moonColor = new Color(0.58f, 0.68f, 1f) * 1.4f;
            var moon = new[] { new SkyFillLight { directionToLight = ToLight(46f), color = moonColor, inCapture = false } };
            var sky = Clear();
            sky.nightSky = SkyAmbientFill.NightSkyRadiance(1f);
            var sh = SkyAmbientFill.Compose(new SphericalHarmonicsL2(), moon, sky);

            var up = Eval(sh, Vector3.up);
            // Clear moonlit sky: about 13% of the normal illuminance, × sqrt(sin h), on a horizontal surface.
            float expected = 0.13f * Mathf.Sqrt(Mathf.Sin(46f * Mathf.Deg2Rad)) * moonColor.b;
            Assert.AreEqual(expected, up.b, expected * 0.3f, "moonlit sky irradiance on an upward surface");
            Assert.Greater(up.b, up.r, "the sky takes the moon light's colour");
            Assert.Greater(Eval(sh, Vector3.right).g, 0f, "sides lit");
            // Ground lit by the moon and its sky, albedo 0.15: rho (E sin h + D) seen from below.
            float sinH = Mathf.Sin(46f * Mathf.Deg2Rad);
            float bounce = 0.15f * (moonColor.g * sinH + 0.13f * Mathf.Sqrt(sinH) * moonColor.g);
            Assert.AreEqual(bounce, Eval(sh, Vector3.down).g, bounce * 0.3f, "ground bounce");
        }

        [Test]
        public void MoonlessNightKeepsTheNightSkyFloor()
        {
            var sky = Clear();
            sky.nightSky = SkyAmbientFill.NightSkyRadiance(1f);
            var sh = SkyAmbientFill.Compose(new SphericalHarmonicsL2(), ReadOnlySpan<SkyFillLight>.Empty, sky);
            float expected = SkyAmbientFill.NightSkyLux / Mathf.PI * SkyAmbientFill.NightSkyTint.g;
            Assert.AreEqual(expected, Eval(sh, Vector3.up).g, expected * 0.1f, "0.002 lux from the night sky");
        }

        [Test]
        public void OvercastIsGreyBrighterOverheadAndDimmedByTheClouds()
        {
            var captured = new SphericalHarmonicsL2();
            captured.AddAmbientLight(new Color(0.1f, 0.2f, 0.45f));   // clear blue sky the capture still shows
            var sun = new[] { new SkyFillLight { directionToLight = ToLight(60f), color = Color.white * 3f, inCapture = true } };
            var sky = Clear();
            sky.cloudCover = 1f;
            sky.cloudTransmittance = SkyAmbientFill.CloudTransmittance(0.02f, 1000f, 0.85f, Color.white);
            var sh = SkyAmbientFill.Compose(captured, sun, sky);

            var up = Eval(sh, Vector3.up);
            Assert.AreEqual(up.r, up.b, up.r * 0.03f, "overcast light is grey, the blue clear sky is gone");
            float expected = sky.cloudTransmittance.r * 3f * Mathf.Sin(60f * Mathf.Deg2Rad);
            Assert.AreEqual(expected, up.r, expected * 0.15f, "transmitted irradiance on an upward surface");
            Assert.Greater(up.r, Eval(sh, Vector3.right).r, "CIE overcast: brighter overhead than at the horizon");
            Assert.Greater(Eval(sh, Vector3.right).r, Eval(sh, Vector3.down).r, "ground bounce dimmest");
        }

        [Test]
        public void PartialCoverBlendsCaptureAndOvercast()
        {
            var captured = new SphericalHarmonicsL2();
            captured.AddAmbientLight(new Color(0.1f, 0.2f, 0.45f));
            var sun = new[] { new SkyFillLight { directionToLight = ToLight(60f), color = Color.white * 3f, inCapture = true } };
            float Blue(float cover)
            {
                var sky = Clear();
                sky.cloudCover = cover;
                sky.cloudTransmittance = SkyAmbientFill.CloudTransmittance(0.04f, 6000f, 0.85f, Color.white);
                var up = Eval(SkyAmbientFill.Compose(captured, sun, sky), Vector3.up);
                return up.b / up.r;
            }
            Assert.Greater(Blue(0f), Blue(0.5f));
            Assert.Greater(Blue(0.5f), Blue(1f));
        }

        [Test]
        public void CloudTransmittanceFallsWithThickness()
        {
            Assert.AreEqual(1f, SkyAmbientFill.CloudTransmittance(0f, 5000f, 0.85f, Color.white).g, 1e-6f);
            float stratus = SkyAmbientFill.CloudTransmittance(0.02f, 1000f, 0.85f, Color.white).g;
            float storm = SkyAmbientFill.CloudTransmittance(0.04f, 6000f, 0.85f, Color.white).g;
            Assert.That(stratus, Is.InRange(0.2f, 0.5f), "1 km stratus deck lets about a third through");
            Assert.That(storm, Is.InRange(0.02f, 0.1f), "storm tower lets a few percent through");
            Assert.Less(SkyAmbientFill.CloudTransmittance(0.02f, 1000f, 0.85f, new Color(0.8f, 0.8f, 0.8f)).g, stratus, "grey cloud absorbs");
        }

        [Test]
        public void FillNeverDarkensTheClearSky()
        {
            var captured = new SphericalHarmonicsL2();
            captured.AddAmbientLight(new Color(0.08f, 0.15f, 0.35f));
            var lights = new[]
            {
                new SkyFillLight { directionToLight = ToLight(35f), color = Color.white * 2f, inCapture = true },
                new SkyFillLight { directionToLight = ToLight(70f, 200f), color = new Color(0.6f, 0.7f, 1f), inCapture = false },
            };
            var sky = Clear();
            sky.nightSky = SkyAmbientFill.NightSkyRadiance(1f);
            var sh = SkyAmbientFill.Compose(captured, lights, sky);
            foreach (var d in s_Probe)
                for (int ch = 0; ch < 3; ch++)
                    Assert.GreaterOrEqual(Eval(sh, d)[ch], Eval(captured, d)[ch] - 1e-5f, $"{d} channel {ch}");
        }

        [Test]
        public void LightBelowTheHorizonAddsNoSkylight()
        {
            var down = new[] { new SkyFillLight { directionToLight = ToLight(-16f), color = Color.white * 3f, inCapture = false } };
            var sh = SkyAmbientFill.Compose(new SphericalHarmonicsL2(), down, Clear());
            foreach (var d in s_Probe) Assert.AreEqual(0f, Eval(sh, d).g, 1e-6f, d.ToString());
        }

        [Test]
        public void SceneLightsIncludeRuntimeDontSaveLights()
        {
            // A moon made at runtime is often HideFlags.DontSave; FindObjectsByType skips those, so the night stayed black.
            var moon = new GameObject("fill test moon") { hideFlags = HideFlags.DontSave };
            var point = new GameObject("fill test point");
            try
            {
                moon.AddComponent<Light>().type = LightType.Directional;
                point.AddComponent<Light>().type = LightType.Point;
                var found = new System.Collections.Generic.List<Light>();
                AgesSkyEnvironment.SceneDirectionalLights(found);
                Assert.IsTrue(found.Contains(moon.GetComponent<Light>()), "DontSave directional light found");
                Assert.IsFalse(found.Contains(point.GetComponent<Light>()), "point lights left out");
                foreach (var l in found) Assert.IsTrue(l.gameObject.scene.IsValid(), $"{l.name} is in a scene, not an asset");
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(moon);
                UnityEngine.Object.DestroyImmediate(point);
            }
        }

        [Test]
        public void EnvironmentDefaultsTurnTheFillOn()
        {
            var f = new SkyAmbientFillSettings();
            Assert.IsTrue(f.enabled && f.overcast && f.sceneLights);
            Assert.AreEqual(SkyAmbientFill.NightSkyLux, f.nightSkyLux);
            var go = new GameObject("fill test light");
            try
            {
                var l = go.AddComponent<Light>();
                l.type = LightType.Directional;
                l.color = Color.white;
                l.intensity = 2f;
                l.useColorTemperature = false;
                Assert.AreEqual(2f, AgesSkyEnvironment.LinearColor(l).g, 1e-4f);
            }
            finally { UnityEngine.Object.DestroyImmediate(go); }
        }
    }
}
