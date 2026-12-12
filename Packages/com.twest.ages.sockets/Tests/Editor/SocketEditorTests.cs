// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sockets.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Sockets.Tests
{
    public sealed class SocketEditorTests
    {
        [Test]
        public void AddCreatesOneUndoableSocket()
        {
            var go = new GameObject("host");
            try
            {
                var s = SocketTypes.Add(go, "tiedown");
                Assert.AreEqual("tiedown", s.socketType);
                Assert.AreEqual(1, go.GetComponents<InteractionSocket>().Length);
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void BrowserFiltersByTypeAndText()
        {
            var go = new GameObject("Front window");
            try
            {
                var s = go.AddComponent<InteractionSocket>();
                s.socketType = "window.board";
                Assert.Contains(s, SocketBrowserWindow.Collect("front", "window.board"));
                Assert.IsFalse(SocketBrowserWindow.Collect("", "tiedown").Contains(s));
                Assert.Contains(s, SocketBrowserWindow.Collect("", "(all types)"));
            }
            finally { Object.DestroyImmediate(go); }
        }

        [Test]
        public void KnownTypesIncludeSceneTypes()
        {
            var go = new GameObject("x");
            try
            {
                go.AddComponent<InteractionSocket>().socketType = "scene.only.type";
                Assert.Contains("scene.only.type", SocketTypes.Known());
            }
            finally { Object.DestroyImmediate(go); }
        }
    }
}
