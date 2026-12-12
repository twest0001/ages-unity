// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Post.Editor;
using NUnit.Framework;

namespace Ages.Post.Tests
{
    /// <summary>Depth of field and convolution bloom on synthetic images; these need a GPU.</summary>
    public class PostGpuTests
    {
        [Test] public void DepthOfFieldKeepsTheFocusPlane() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldFocusPlane());
        [Test] public void DepthOfFieldBlursNearAndFar() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldBlursOutOfFocus());
        [Test] public void DepthOfFieldKeepsAFocusedSubject() => Assert.IsNull(AgesPostGpuChecks.DepthOfFieldKeepsFocusedSubject());
        [Test] public void BloomTransformRoundTrips() => Assert.IsNull(AgesPostGpuChecks.BloomTransformRoundTrip());
        [Test] public void BloomSpreadsLightAndKeepsEnergy() => Assert.IsNull(AgesPostGpuChecks.BloomSpreadsAndKeepsEnergy());
        [Test] public void BloomOffIsTheIdentity() => Assert.IsNull(AgesPostGpuChecks.BloomOffIsIdentity());
    }
}
