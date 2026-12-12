// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using NUnit.Framework;
using UnityEngine;
using AtmosphereComponent = Ages.Sky.Components.AgesSkyAtmosphere;

namespace Ages.Sky.Tests
{
    public class SkyColorTests
    {
        [Test]
        public void ADeeperBlueDefaultKeepsBlueAndCutsRedAndGreenScattering()
        {
            var a = new SkyAtmosphereSettings
            {
                rayleighScattering = new Color(0.175f, 0.41f, 1f),
                absorptionScalePerKm = 0.002f,
                rayleighScatteringScalePerKm = 0.0331f,
            };
            SkyColor.ApplyDefaults(a);
            Assert.AreEqual(1f, a.rayleighScattering.b, 1e-6f, "blue is untouched");
            Assert.Less(a.rayleighScattering.r, 0.175f);
            Assert.Less(a.rayleighScattering.g, 0.41f);
            Assert.AreEqual(0.002f * SkyColor.OzoneScale, a.absorptionScalePerKm, 1e-7f);
            Assert.AreEqual(0.0331f, a.rayleighScatteringScalePerKm, 1e-7f, "more air would brighten the sky and wash the blue out under a tonemapper");
        }

        [Test]
        public void ANewAtmosphereGetsTheDefaultsAndAnExistingOneKeepsItsOwnValues()
        {
            if (!SkySystem.TryGetBackend(out _)) Assert.Ignore("ages_sky is not available: " + SkySystem.Error);
            var native = new SkyAtmosphereSettings();
            Assert.IsTrue(SkySystem.Defaults(native));
            var go = new GameObject("atmo");
            try
            {
                var atmosphere = go.AddComponent<AtmosphereComponent>();
                Assert.IsTrue(atmosphere.EnsureDefaults());
                var fresh = atmosphere.settings.rayleighScattering;
                Assert.AreEqual(native.rayleighScattering.r, fresh.r, 1e-6f, "the same defaults a new component gets");
                // A scene that already holds its own values (a saved component) is not touched by a later EnsureDefaults.
                atmosphere.settings.rayleighScattering = new Color(0.3f, 0.3f, 0.9f);
                atmosphere.EnsureDefaults();
                Assert.AreEqual(0.3f, atmosphere.settings.rayleighScattering.r, 1e-6f);
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void TheCloudShaderBreaksUpTheRepeatOfItsCoverageMapAtGrazingAngles()
        {
            var path = Path.GetFullPath("Packages/com.twest.ages.sky/ShaderLibrary/Clouds/ages_sky_cloud_model.hlsl");
            Assert.IsTrue(File.Exists(path), path);
            var text = File.ReadAllText(path);
            StringAssert.Contains("coverageUvB", text, "a second, rotated, larger octave of the coverage map");
            StringAssert.Contains("shapeTiles + warp", text, "the shape lookup is bent so its cells are not on a lattice");
        }
    }
}
