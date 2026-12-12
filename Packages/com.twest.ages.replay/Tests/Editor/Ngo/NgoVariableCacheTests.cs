// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Replay.Ngo;
using NUnit.Framework;
using Unity.Netcode;
using UnityEngine;

namespace Ages.Replay.Tests
{
    public class NgoVariableCacheTests
    {
        class BaseState : NetworkBehaviour
        {
            public NetworkVariable<int> health = new NetworkVariable<int>();
        }

        sealed class DerivedState : BaseState
        {
            public NetworkVariable<byte> team = new NetworkVariable<byte>();
            [ReplayIgnore] public NetworkVariable<int> secret = new NetworkVariable<int>();
            public int plain;
        }

        [Test]
        public void FieldsAreBaseFirstAndSkipIgnoredOnes()
        {
            var names = NgoVariableCache.FieldsOf(typeof(DerivedState)).Select(f => f.Name).ToArray();
            CollectionAssert.AreEqual(new[] { "health", "team" }, names);
            Assert.AreSame(NgoVariableCache.FieldsOf(typeof(DerivedState)), NgoVariableCache.FieldsOf(typeof(DerivedState)),
                           "cached");
        }

        [Test]
        public void LayoutStartsWithTheTransformThenOneChannelPerBehaviour()
        {
            var go = new GameObject("ngo layout", typeof(NetworkObject), typeof(DerivedState));
            try
            {
                var layout = NgoVariableCache.BuildLayout(go, 512);
                Assert.AreEqual(2, layout.Count);
                Assert.AreEqual(ReplayChannelKind.Transform, layout[0].kind);
                Assert.AreEqual(ReplayChannelKind.VarBytes, layout[1].kind);
                Assert.AreEqual(512, layout[1].size);
                Assert.AreEqual(NgoVariableCache.ChannelName(typeof(DerivedState), 0), layout[1].name);
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }
    }
}
