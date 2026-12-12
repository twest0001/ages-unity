// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Post.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Post.Tests
{
    /// <summary>Every post preset applies in an empty scene without an error, and can be undone.</summary>
    public sealed class PostPresetTests
    {
        static IEnumerable<string> Names => AgesPresets.For(PostPresetMenus.Package).Select(e => e.Name);

        [SetUp]
        public void EmptyScene() => EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

        [Test]
        public void HasPresets() => Assert.GreaterOrEqual(AgesPresets.For(PostPresetMenus.Package).Count, 2);

        [Test]
        public void EveryPresetApplies([ValueSource(nameof(Names))] string name)
        {
            var entry = AgesPresets.For(PostPresetMenus.Package).First(e => e.Name == name);
            int before = Object.FindObjectsByType<GameObject>(FindObjectsSortMode.None).Length;
            Assert.True(AgesPresets.Apply(entry), name + " threw");
            Assert.Greater(Object.FindObjectsByType<GameObject>(FindObjectsSortMode.None).Length, before, name + " added nothing");
            Undo.PerformUndo();
            Assert.AreEqual(before, Object.FindObjectsByType<GameObject>(FindObjectsSortMode.None).Length, name + " left objects behind after Undo");
        }
    }
}
