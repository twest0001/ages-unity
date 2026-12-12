// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Sockets.Tests
{
    public sealed class InteractionSocketTests
    {
        GameObject _root;

        [SetUp] public void SetUp() => _root = new GameObject("test root");
        [TearDown] public void TearDown() => Object.DestroyImmediate(_root);

        InteractionSocket Make(string type, Vector3 pos, int capacity = 1)
        {
            var go = new GameObject(type);
            go.transform.SetParent(_root.transform, false);
            go.transform.position = pos;
            var s = go.AddComponent<InteractionSocket>();
            s.socketType = type;
            s.capacity = capacity;
            return s;
        }

        [Test]
        public void SocketRegistersWhileEnabled()
        {
            var s = Make("a", Vector3.zero);
            Assert.Contains(s, InteractionSockets.All.ToList());
            s.enabled = false;
            Assert.IsFalse(InteractionSockets.All.Contains(s));
        }

        [Test]
        public void AttachSnapsAndFillsCapacity()
        {
            var s = Make("window.board", new Vector3(1, 2, 3));
            var item = new GameObject("board");
            item.transform.SetParent(_root.transform);
            Assert.IsTrue(s.TryAttach(item));
            Assert.AreEqual(new Vector3(1, 2, 3), item.transform.position);
            Assert.IsFalse(s.HasRoom);
            var second = new GameObject("board2");
            second.transform.SetParent(_root.transform);
            Assert.IsFalse(s.TryAttach(second));
            Assert.IsTrue(s.Detach(item));
            Assert.IsTrue(s.HasRoom);
        }

        [Test]
        public void ItemTagsAreChecked()
        {
            var s = Make("door.sandbag", Vector3.zero);
            s.acceptedItemTags.Add("sandbag");
            var item = new GameObject("x");
            item.transform.SetParent(_root.transform);
            Assert.IsFalse(s.TryAttach(item, "board"));
            Assert.IsFalse(s.TryAttach(item));
            Assert.IsTrue(s.TryAttach(item, "sandbag"));
        }

        [Test]
        public void FindNearestSkipsFullWrongTypeAndFarSockets()
        {
            var near = Make("tiedown", new Vector3(1, 0, 0));
            var far = Make("tiedown", new Vector3(5, 0, 0));
            Make("other", new Vector3(0.2f, 0, 0));
            Assert.AreSame(near, InteractionSockets.FindNearest("tiedown", Vector3.zero, 10f));
            var filler = new GameObject("f");
            filler.transform.SetParent(_root.transform);
            near.TryAttach(filler);
            Assert.AreSame(far, InteractionSockets.FindNearest("tiedown", Vector3.zero, 10f));
            Assert.IsNull(InteractionSockets.FindNearest("tiedown", Vector3.zero, 2f));
            Assert.AreSame(near, InteractionSockets.FindNearest("tiedown", Vector3.zero, 2f, needRoom: false));
        }

        [Test]
        public void FindAllIsSortedNearestFirst()
        {
            Make("a", new Vector3(3, 0, 0));
            Make("a", new Vector3(1, 0, 0));
            Make("b", new Vector3(2, 0, 0));
            var all = InteractionSockets.FindAll(null, Vector3.zero, 10f);
            Assert.AreEqual(new[] { 1f, 2f, 3f }, all.Select(s => s.transform.position.x).ToArray());
            Assert.AreEqual(2, InteractionSockets.FindAll("a", Vector3.zero, 10f).Count);
        }

        [Test]
        public void EventsFire()
        {
            var s = Make("a", Vector3.zero);
            int attached = 0, detached = 0;
            s.Attached += (_, _) => attached++;
            s.Detached += (_, _) => detached++;
            var item = new GameObject("i");
            item.transform.SetParent(_root.transform);
            s.TryAttach(item);
            s.Clear();
            Assert.AreEqual((1, 1), (attached, detached));
        }

        [Test]
        public void KnownTypesCarryTheirColor()
        {
            InteractionSockets.RegisterType("test.type", Color.red);
            Assert.AreEqual(Color.red, InteractionSockets.ColorOf("test.type"));
            Assert.Contains("test.type", InteractionSockets.KnownTypes.ToList());
        }
    }
}
