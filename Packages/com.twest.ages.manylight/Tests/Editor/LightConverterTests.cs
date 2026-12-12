// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.ManyLight.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.ManyLight.Tests
{
    public sealed class LightConverterTests
    {
        GameObject _point, _spot, _sun;

        [SetUp]
        public void SetUp()
        {
            _point = new GameObject("p", typeof(Light));
            _point.GetComponent<Light>().type = LightType.Point;
            _point.GetComponent<Light>().range = 7f;
            _spot = new GameObject("s", typeof(Light));
            _spot.GetComponent<Light>().type = LightType.Spot;
            _spot.GetComponent<Light>().spotAngle = 60f;
            _sun = new GameObject("d", typeof(Light));
            _sun.GetComponent<Light>().type = LightType.Directional;
        }

        [TearDown]
        public void TearDown()
        {
            Object.DestroyImmediate(_point);
            Object.DestroyImmediate(_spot);
            Object.DestroyImmediate(_sun);
        }

        [Test]
        public void ConvertsPointAndSpotLightsAndLeavesTheSunAlone()
        {
            int before = AgesLightConverter.Convertible().Count;
            Assert.GreaterOrEqual(before, 2);
            int converted = AgesLightConverter.ConvertOpenScenes();
            Assert.AreEqual(before, converted);
            var source = _point.GetComponent<AgesManyLightSource>();
            Assert.IsNotNull(source);
            Assert.AreEqual(AgesManyLightType.Point, source.type);
            Assert.AreEqual(7f, source.range);
            Assert.IsFalse(_point.GetComponent<Light>().enabled, "the Unity light is off so nothing is lit twice");
            Assert.AreEqual(AgesManyLightType.Spot, _spot.GetComponent<AgesManyLightSource>().type);
            Assert.AreEqual(30f, _spot.GetComponent<AgesManyLightSource>().outerAngle, 1e-3f);
            Assert.IsNull(_sun.GetComponent<AgesManyLightSource>());
            Assert.AreEqual(0, AgesLightConverter.ConvertOpenScenes(), "a second run finds nothing");
        }

        [Test]
        public void OneUndoStepRevertsTheWholeConversion()
        {
            Undo.IncrementCurrentGroup();
            AgesLightConverter.Convert(new[] { _point.GetComponent<Light>(), _spot.GetComponent<Light>() });
            Assert.IsNotNull(_point.GetComponent<AgesManyLightSource>());
            Undo.PerformUndo();
            Assert.IsNull(_point.GetComponent<AgesManyLightSource>());
            Assert.IsNull(_spot.GetComponent<AgesManyLightSource>());
            Assert.IsTrue(_point.GetComponent<Light>().enabled);
        }
    }
}
