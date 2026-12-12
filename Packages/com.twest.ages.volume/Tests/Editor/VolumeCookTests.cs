// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Volumetrics.Tests
{
    public sealed class VolumeCookTests
    {
        static float[] Ball(int n)
        {
            var v = new float[n * n * n];
            for (int z = 0, i = 0; z < n; z++)
            for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++, i++)
                v[i] = Mathf.Clamp01(1f - (new Vector3(x, y, z) / n * 2f - Vector3.one).magnitude);
            return v;
        }

        [Test]
        public void CookedAssetReportsItsShape()
        {
            var bytes = VolumeSystem.CookDensity(new Vector3Int(32, 32, 32), 0.1f, new[] { Ball(32), Ball(32) }, 12f);
            var asset = ScriptableObject.CreateInstance<AgesSparseVolumeAsset>();
            asset.SetCooked(bytes);
            Assert.IsTrue(asset.IsCooked);
            Assert.AreEqual(new Vector3Int(32, 32, 32), asset.Voxels);
            Assert.AreEqual(2, asset.FrameCount);
            Assert.AreEqual(0.1f, asset.VoxelSizeMeters, 1e-6f);
            Assert.AreNotEqual(0UL, asset.AssetId);
            UnityEngine.Object.DestroyImmediate(asset);
        }

        [Test]
        public void CookRejectsMismatchedFrames()
        {
            Assert.Throws<ArgumentException>(() =>
                VolumeSystem.CookDensity(new Vector3Int(16, 16, 16), 0.1f, new[] { new float[10] }));
            Assert.Throws<ArgumentException>(() =>
                VolumeSystem.CookDensity(new Vector3Int(16, 16, 16), 0.1f, new float[0][]));
        }

        [Test]
        public void EmptyVolumeStillCooks()
        {
            var bytes = VolumeSystem.CookDensity(new Vector3Int(16, 16, 16), 0.1f, new[] { new float[16 * 16 * 16] });
            Assert.GreaterOrEqual(bytes.Length, 256);
        }
    }
}
