// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using System.Reflection;
using Ages.EditorKit;
using Ages.Pcg.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.TestTools;

namespace Ages.Pcg.Tests
{
    public sealed class PcgPresetTests
    {
        static readonly string[] Methods = { nameof(PcgPresets.ForestScatter), nameof(PcgPresets.RocksAlongSpline), nameof(PcgPresets.FencedPath), nameof(PcgPresets.Village) };

        [SetUp]
        public void EmptyScene() => EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        [Test]
        public void EveryPresetIsListedWithAMenuItem()
        {
            var entries = AgesPresets.For(PcgPresets.Package);
            Assert.GreaterOrEqual(entries.Count, 4);
            foreach (var e in entries)
            {
                var item = e.Method.GetCustomAttributes<MenuItem>().FirstOrDefault();
                Assert.NotNull(item, e.Name + " has no menu item");
                Assert.AreEqual(e.Menu, item.menuItem);
            }
        }

        [Test]
        public void EveryPresetAppliesAndGenerates([ValueSource(nameof(Methods))] string method)
        {
            var apply = typeof(PcgPresets).GetMethod(method);
            apply.Invoke(null, null); // an error log fails the test
            var generator = PcgPresets.Last;
            Assert.NotNull(generator);
            Assert.NotNull(generator.graph);
            Assert.NotNull(generator.gameObject.scene.GetRootGameObjects().FirstOrDefault(g => g == generator.gameObject));
            Assert.True(generator.TryGetInfo(out var info), "the generator did not reach the library");
            Assert.AreEqual(0, info.error_count, "node errors in " + method);
            Assert.IsTrue(info.instance_count > 0, method + " generated nothing");
        }

        [Test]
        public void ApplyingTwiceKeepsTheGraphAndUndoRemovesTheGroup()
        {
            PcgPresets.Village();
            var first = PcgPresets.Last;
            Undo.IncrementCurrentGroup();
            PcgPresets.Village();
            Assert.AreEqual(first.graph, PcgPresets.Last.graph);
            int count = Object.FindObjectsByType<ProceduralGenerator>(FindObjectsSortMode.None).Length;
            Assert.AreEqual(2, count);
            Undo.PerformUndo();
            Assert.AreEqual(1, Object.FindObjectsByType<ProceduralGenerator>(FindObjectsSortMode.None).Length);
        }
    }
}
