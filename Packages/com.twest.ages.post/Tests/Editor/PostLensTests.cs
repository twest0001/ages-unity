// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Post.Rendering;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Post.Tests
{
    public sealed class PostLensTests
    {
        [Test]
        public void FocalLengthFollowsTheFieldOfView()
        {
            // A 36 mm wide sensor at a 90 degree horizontal field of view has an 18 mm focal length.
            var lens = AgesPostLensGeometry.Compute(5f, 2.8f, 36f, 1f, 1f, 1f, 1920f, 1080f);
            Assert.AreEqual(18f, lens.focalLength, 0.05f);
            Assert.AreEqual(18f / 2.8f, lens.aperture, 0.01f);
            Assert.AreEqual(36f, lens.sensorWidth, 1e-4f);
            Assert.AreEqual(36f * 1080f / 1920f, lens.sensorHeight, 1e-3f);
        }

        [Test]
        public void ImageDistanceIsBehindTheFocalPlane()
        {
            var lens = AgesPostLensGeometry.Compute(2f, 4f, 36f, 1f, 1f, 1f, 1920f, 1080f);
            Assert.Greater(lens.imageDistance, lens.focalLength);
            // Thin lens: 1/f = 1/focus + 1/image.
            Assert.AreEqual(1f / lens.focalLength, 1f / lens.focus + 1f / lens.imageDistance, 1e-5f);
        }

        [Test]
        public void SqueezeMakesTheSensorTaller()
        {
            var round = AgesPostLensGeometry.Compute(5f, 2.8f, 36f, 1f, 1f, 1f, 1920f, 1080f);
            var squeezed = AgesPostLensGeometry.Compute(5f, 2.8f, 36f, 2f, 1f, 1f, 1920f, 1080f);
            Assert.AreEqual(2f * round.sensorHeight, squeezed.sensorHeight, 1e-3f);
        }

        [Test]
        public void NoFocusOrNoFStopLeavesTheLensUndefined()
        {
            Assert.AreEqual(0f, AgesPostLensGeometry.Compute(0f, 2.8f, 36f, 1f, 1f, 1f, 1920f, 1080f).focalLength);
            Assert.AreEqual(0f, AgesPostLensGeometry.Compute(5f, 0f, 36f, 1f, 1f, 1f, 1920f, 1080f).focalLength);
        }

        [Test]
        public void FocusNearerThanTheFocalLengthIsPushedOut()
        {
            var lens = AgesPostLensGeometry.Compute(0.001f, 2.8f, 36f, 1f, 1f, 1f, 1920f, 1080f);
            Assert.Greater(lens.focus, lens.focalLength);
            Assert.IsFalse(float.IsInfinity(lens.imageDistance) || float.IsNaN(lens.imageDistance));
        }
    }
}
