// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Post.Editor;
using NUnit.Framework;

namespace Ages.Post.Tests
{
    /// <summary>Depth of field and convolution bloom on synthetic images; these need a GPU.</summary>
    public class PostGpuTests
    {
        // The library must be open before default settings are read.
        [NUnit.Framework.SetUp] public void OpenLibrary() { AgesPostGpuChecks.OpenLibrary(); }

        [Test] public void ValidatorsPass() => AgesPostValidators.RunAll();
        [Test] public void DepthOfFieldKeepsTheFocusPlane() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldFocusPlane());
        [Test] public void DepthOfFieldBlursNearAndFar() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldBlursOutOfFocus());
        [Test] public void DepthOfFieldScattersBrightPointsAsSprites() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldScatterSprite());
        [Test] public void DepthOfFieldSpritesAreOccludedBySharpObjects() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldScatterOcclusion());
        [Test] public void DepthOfFieldForegroundEdgeShowsTheBackground() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldForegroundHoleFilling());
        [Test] public void DepthOfFieldBokehFollowsTheBlades() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldBokehShape());
        [Test] public void DepthOfFieldSqueezeNarrowsTheBokeh() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldSqueeze());
        [Test] public void DepthOfFieldSwirlShapesTheEdges() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldSwirl());
        [Test] public void DepthOfFieldBarrelCutsOffCentreBokeh() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldBarrel());
        [Test] public void DepthOfFieldKeepsAFocusedSubject() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldKeepsFocusedSubject());
        [Test] public void BloomTransformRoundTrips() => Assert.IsNull(AgesPostGpuChecks.BloomTransformRoundTrip());
        [Test] public void BloomSpreadsLightAndKeepsEnergy() => Assert.IsNull(AgesPostGpuChecks.BloomSpreadsAndKeepsEnergy());
        [Test] public void ExposureFirstFrameMatchesTheSettledFrame() => Assert.IsNull(AgesPostGpuChecks.ExposureFirstFrameMatchesSettled());
        [Test] public void ExposureSnapJumpsToTheTarget() => Assert.IsNull(AgesPostGpuChecks.ExposureSnapJumpsToTarget());
        [Test] public void BloomOffIsTheIdentity() => Assert.IsNull(AgesPostGpuChecks.BloomOffIsIdentity());
    }
}
