// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Muscle authoring; needs no native library.
using System;
using NUnit.Framework;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Flesh.Tests
{
    sealed class FleshBuilderTests
    {
        FleshAsset _asset;

        [SetUp]
        public void Create()
        {
            _asset = ScriptableObject.CreateInstance<FleshAsset>();
            // One tet along the muscle and one far away from it.
            _asset.positions = new[]
            {
                new Vector3(0, 0, 0), new Vector3(0.1f, 0, 0), new Vector3(0, 0, 0.1f), new Vector3(0, 0.2f, 0),
                new Vector3(2, 0, 0), new Vector3(2.1f, 0, 0), new Vector3(2, 0, 0.1f), new Vector3(2, 0.2f, 0),
            };
            _asset.tets = new[] { 0, 1, 2, 3, 4, 5, 6, 7 };
        }

        [TearDown]
        public void Destroy() => Object.DestroyImmediate(_asset);

        [Test]
        public void AddMusclePicksEndsAndTetsNearTheLine()
        {
            var muscle = FleshBuilder.AddMuscle(_asset, "biceps", Vector3.zero, new Vector3(0, 0.2f, 0), 0.11f);
            CollectionAssert.AreEqual(new[] { 0, 1, 2 }, muscle.originVertices);
            CollectionAssert.AreEqual(new[] { 3 }, muscle.insertionVertices);
            CollectionAssert.AreEqual(new[] { 0 }, muscle.tets);
            Assert.AreSame(muscle, _asset.muscles[0]);
        }

        [Test]
        public void AddMuscleRefusesAnEndThatReachesNothing()
        {
            Assert.Throws<InvalidOperationException>(
                () => FleshBuilder.AddMuscle(_asset, "far", Vector3.zero, new Vector3(0, 5, 0), 0.11f));
            Assert.AreEqual(0, _asset.muscles.Count);
        }
    }
}
