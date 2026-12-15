// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Globalization;
using System.IO;
using System.Text.RegularExpressions;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Sky.Tests
{
    /// <summary>The far end of the cloud layer fades out before the tracing start limit (SkyCloudHorizon).</summary>
    public class SkyCloudHorizonTests
    {
        const float Limit = 350f; // km, the default tracingStartMaxDistanceKm

        [Test]
        public void NearCloudsAreUntouched()
        {
            Assert.AreEqual(1f, SkyCloudHorizon.FarFade(0f, Limit));
            Assert.AreEqual(1f, SkyCloudHorizon.FarFade(40f, Limit));
            Assert.AreEqual(1f, SkyCloudHorizon.FarFade(Limit * SkyCloudHorizon.FarFadeStart, Limit));
        }

        [Test]
        public void TheFadeEndsAtTheLimitWithoutAStep()
        {
            Assert.AreEqual(0f, SkyCloudHorizon.FarFade(Limit, Limit));
            Assert.AreEqual(0f, SkyCloudHorizon.FarFade(Limit * 2f, Limit));
            // what used to be a hard line: just short of the limit almost nothing is left
            Assert.Less(SkyCloudHorizon.FarFade(Limit * 0.98f, Limit), 0.01f);
            float previous = 1f;
            for (float d = 0f; d <= Limit * 1.1f; d += 1f)
            {
                float f = SkyCloudHorizon.FarFade(d, Limit);
                Assert.LessOrEqual(f, previous + 1e-6f, "the fade is not monotonic at " + d + " km");
                Assert.Less(previous - f, 0.02f, "the fade steps at " + d + " km");
                previous = f;
            }
        }

        [Test]
        public void AFadedCloudLeavesTheSkyBehindIt()
        {
            var lum = new Vector3(0.8f, 0.7f, 0.6f);
            var gone = SkyCloudHorizon.Apply(lum, 0.2f, 0f);
            Assert.AreEqual(Vector4.zero, (Vector4)new Vector3(gone.x, gone.y, gone.z));
            Assert.AreEqual(1f, gone.w, 1e-6f);
            var kept = SkyCloudHorizon.Apply(lum, 0.2f, 1f);
            Assert.AreEqual(new Vector4(0.8f, 0.7f, 0.6f, 0.2f), kept);
            // half faded: half the light, half the opacity, so its colour over the sky is unchanged
            var half = SkyCloudHorizon.Apply(lum, 0.2f, 0.5f);
            Assert.AreEqual(0.4f, half.x, 1e-6f);
            Assert.AreEqual(0.6f, half.w, 1e-6f);
        }

        [Test]
        public void NoLimitMeansNoFade()
        {
            Assert.AreEqual(1f, SkyCloudHorizon.FarFade(1000f, 0f));
        }

        [Test]
        public void TheShaderFadesFromTheSameFraction()
        {
            string path = Path.GetFullPath("Packages/com.twest.ages.sky/Shaders/EpicDerived/Clouds/AgesSkyCloudTracing.hlsl");
            string src = File.ReadAllText(path);
            var m = Regex.Match(src, @"#define\s+AGES_SKY_CLOUD_FAR_FADE_START\s+([0-9.]+)");
            Assert.IsTrue(m.Success, "AGES_SKY_CLOUD_FAR_FADE_START is gone from the cloud trace");
            Assert.AreEqual(SkyCloudHorizon.FarFadeStart, float.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture), 1e-6f);
            StringAssert.Contains("AgesSkyCloudFarFade(tMin, AgesSky.clouds.tracing.y)", src);
        }

        static readonly Vector4 Cloud = new Vector4(0.9f, 0.85f, 0.8f, 0.3f); // light, transmittance
        static readonly Vector4 Fog = new Vector4(0.25f, 0.3f, 0.4f, 0.1f);    // in-scattering, transmittance

        // what the sky behind a cloud shows through it: cloud light plus the cloud's transmittance times the sky
        static Vector3 Over(Vector4 cloud, Vector3 sky) => new Vector3(cloud.x + cloud.w * sky.x, cloud.y + cloud.w * sky.y, cloud.z + cloud.w * sky.z);

        [Test]
        public void AboveTheHorizonFadeTheFogPaintsTheCloudAsBefore()
        {
            var r = SkyCloudHorizon.FogOver(Cloud, Fog, 0f);
            float coverage = 1f - Cloud.w;
            Assert.AreEqual(Cloud.x * Fog.w + coverage * Fog.x, r.x, 1e-6f);
            Assert.AreEqual(Cloud.w, r.w, 1e-6f);
        }

        [Test]
        public void AtTheHorizonAFoggedOutCloudShowsTheSkyBehindIt()
        {
            var sky = new Vector3(0.7f, 0.72f, 0.65f);
            var gone = SkyCloudHorizon.FogOver(Cloud, new Vector4(0.25f, 0.3f, 0.4f, 0f), 1f);
            Assert.AreEqual(sky, Over(gone, sky), "a cloud in opaque fog still shows at the horizon");
            // a gap in the cloud and the cloud itself now look the same, so no specks
            var gap = SkyCloudHorizon.FogOver(new Vector4(0f, 0f, 0f, 1f), new Vector4(0.25f, 0.3f, 0.4f, 0f), 1f);
            Assert.AreEqual(Over(gap, sky), Over(gone, sky));
        }

        [Test]
        public void ClearAirLeavesTheCloudAlone()
        {
            var clear = new Vector4(0f, 0f, 0f, 1f);
            for (float h = 0f; h <= 1f; h += 0.25f)
                Assert.AreEqual(Cloud, SkyCloudHorizon.FogOver(Cloud, clear, h), "horizon " + h);
        }

        [Test]
        public void TheHorizonBlendHasNoStep()
        {
            var previous = SkyCloudHorizon.FogOver(Cloud, Fog, 0f);
            for (float h = 0.05f; h <= 1.0001f; h += 0.05f)
            {
                var r = SkyCloudHorizon.FogOver(Cloud, Fog, h);
                Assert.Less((r - previous).magnitude, 0.06f, "step at horizon weight " + h);
                previous = r;
            }
        }

        [Test]
        public void TheShadersUseTheSharedFogBlend()
        {
            string root = Path.GetFullPath("Packages/com.twest.ages.sky");
            StringAssert.Contains("AgesSkyCloudFogOver(", File.ReadAllText(Path.Combine(root, "ShaderLibrary/ages_sky_fog_boundary.hlsl")));
            StringAssert.Contains("return AgesSkyCloudFogOver(cloud, fog, horizon);", File.ReadAllText(Path.Combine(root, "Shaders/EpicDerived/Clouds/AgesSkyCloudCompose.hlsl")));
            StringAssert.Contains("AgesSkyCloudFogOver(float4(luminance, meanTransmittance), fog, horizon)", File.ReadAllText(Path.Combine(root, "Shaders/EpicDerived/Clouds/AgesSkyCloudTracing.hlsl")));
        }
    }
}
