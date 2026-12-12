// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Reflection;
using Ages.Sky.Components;
using Ages.Sky.Editor;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Sky.Tests
{
    public class SkyCloudQualityTests
    {
        [Test]
        public void CloudQualityFieldExplainsWhatReducesNoise()
        {
            var field = typeof(AgesVolumetricClouds).GetField(nameof(AgesVolumetricClouds.cloudQuality));
            var tooltip = field.GetCustomAttribute<TooltipAttribute>();
            Assert.IsNotNull(tooltip, "the Cloud quality field has no tooltip");
            StringAssert.Contains("Noise", tooltip.tooltip);
            Assert.AreEqual(SkyCloudQuality.FromQualitySettings, new GameObject("c").AddComponent<AgesVolumetricClouds>().cloudQuality);
        }

        [Test]
        public void TheDropdownAndFilterAreOnTheCloudsInspectorOnly() =>
            Assert.DoesNotThrow(() => AgesSkyValidators.CloudInspectorHasQualityControls());

        [Test]
        public void LevelsGrowFromLowToCinematicAndHighIsTheDesktopDefault()
        {
            if (!SkySystem.TryGetBackend(out _)) Assert.Ignore("ages_sky is not available: " + SkySystem.Error);
            Assert.DoesNotThrow(() => AgesSkyValidators.CloudQualityLevels());
        }

        [Test]
        public void AStillCameraConvergesToLowCloudNoise()
        {
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null) Assert.Ignore("needs a GPU");
            if (!SkySystem.TryGetBackend(out _)) Assert.Ignore("ages_sky is not available: " + SkySystem.Error);
            Assert.DoesNotThrow(() => AgesSkyValidators.CloudsConvergeWhenStill());
        }
    }
}
