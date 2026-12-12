// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Crowd.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Crowd.Tests
{
    public sealed class BakeOnSaveTests
    {
        GameObject _root;
        LaneProfile _profile;
        LaneGraphBuilder _builder;

        [SetUp]
        public void SetUp()
        {
            _root = new GameObject("bake on save test");
            _profile = ScriptableObject.CreateInstance<LaneProfile>();
            _builder = _root.AddComponent<LaneGraphBuilder>();
            for (int i = 0; i < 2; i++)
            {
                var shape = new GameObject("street " + i).AddComponent<LaneShape>();
                shape.transform.SetParent(_root.transform, false);
                shape.profile = _profile;
                shape.points[0] = new LaneShape.Point { position = new Vector3(0, 0, 40 * i) };
                shape.points[1] = new LaneShape.Point { position = new Vector3(0, 0, 40 * i + 40) };
            }
        }

        [TearDown]
        public void TearDown()
        {
            if (_builder.output != null) AssetDatabase.DeleteAsset(AssetDatabase.GetAssetPath(_builder.output));
            Object.DestroyImmediate(_root);
            Object.DestroyImmediate(_profile);
        }

        [Test]
        public void ABuilderIsBakedOnceAndAgainOnlyWhenALaneMoves()
        {
            Assert.IsTrue(_builder.IsStale);
            Assert.IsTrue(CrowdBakeOnSave.BakeIfStale(_builder));
            Assert.IsNotNull(_builder.output);
            Assert.IsTrue(_builder.output.IsCooked);
            StringAssert.StartsWith("Assets/", AssetDatabase.GetAssetPath(_builder.output));
            Assert.IsFalse(_builder.IsStale);
            Assert.IsFalse(CrowdBakeOnSave.BakeIfStale(_builder), "nothing changed, nothing baked");

            _root.transform.GetChild(1).position += Vector3.right * 3;
            Assert.IsTrue(_builder.IsStale);
            Assert.IsTrue(CrowdBakeOnSave.BakeIfStale(_builder));
        }

        [Test]
        public void BakeOnSaveCanBeTurnedOff()
        {
            _builder.bakeOnSave = false;
            Assert.IsFalse(CrowdBakeOnSave.BakeIfStale(_builder));
            Assert.IsNull(_builder.output);
        }

        [Test]
        public void ABuilderWithoutValidShapesIsSkippedWithAWarning()
        {
            Object.DestroyImmediate(_root.transform.GetChild(1).gameObject);
            Object.DestroyImmediate(_root.transform.GetChild(0).gameObject);
            UnityEngine.TestTools.LogAssert.Expect(LogType.Warning, new System.Text.RegularExpressions.Regex("was not baked on save"));
            Assert.IsFalse(CrowdBakeOnSave.BakeIfStale(_builder));
        }
    }
}
