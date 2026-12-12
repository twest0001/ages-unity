// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections;
using System.Collections.Generic;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;

namespace Ages.Cine.Tests
{
    /// <summary>Bool, integer and byte tracks with overlapping sections follow the MovieScene blend rules.</summary>
    public sealed class CinematicBlendTests
    {
        const int Second = 24000;
        readonly List<Object> _made = new List<Object>();

        sealed class Recorder : MonoBehaviour, ICinematicPropertyTarget
        {
            public readonly Dictionary<uint, double> Values = new Dictionary<uint, double>();
            public bool TryGet(uint id, double[] values, int count) => false;
            public void Set(uint id, double[] values, int count) => Values[id] = values[0];
        }

        [TearDown]
        public void TearDown()
        {
            foreach (var o in _made) if (o) Object.Destroy(o);
            _made.Clear();
        }

        static CineSection Constant(double value, CineBlend blend = CineBlend.Absolute, int order = 0)
        {
            var c = new CineChannel { hasDefault = true, defaultValue = value };
            c.keys.Add(new CineKey { tick = 0, value = value, interpolation = CineInterpolation.Constant });
            var s = new CineSection { endTick = 2 * Second, blend = blend, order = order, row = order };
            s.channels.Add(c);
            return s;
        }

        IEnumerator Blend(CineTrackType type, double expected, params CineSection[] sections)
        {
            var seq = ScriptableObject.CreateInstance<CinematicSequence>();
            _made.Add(seq);
            seq.endTick = 2 * Second;
            seq.bindings.Add(new CineBinding { name = "a", parent = -1 });
            var track = new CineTrack { type = type, binding = 0, propertyName = "x" };
            track.sections.AddRange(sections);
            seq.tracks.Add(track);

            var go = new GameObject("blend target");
            _made.Add(go);
            var rec = go.AddComponent<Recorder>();
            var host = new GameObject("blend player");
            _made.Add(host);
            host.SetActive(false);
            var player = host.AddComponent<CinematicPlayer>();
            player.sequence = seq;
            player.playOnEnable = false;
            player.holdOnFinish = true;
            player.bindings.Add(new CinematicPlayer.Binding { name = "a", target = go });
            host.SetActive(true);
            Assert.IsNotNull(player.Instance, "the player did not join the cinematic world (library missing?)");
            player.Play();
            player.Pause();
            player.SetTime(1.0);
            for (int i = 0; i < 3; i++) yield return null;
            Assert.IsTrue(rec.Values.TryGetValue(CineCooker.NameId("x"), out double got), "nothing was written");
            Assert.AreEqual(expected, got, 1e-6, type + " blend");
        }

        [UnityTest] public IEnumerator BoolTrackOrsOverlappingSections() =>
            Blend(CineTrackType.Bool, 1, Constant(0, order: 0), Constant(1, order: 1));

        [UnityTest] public IEnumerator BoolTrackStaysOffWhenAllAreOff() =>
            Blend(CineTrackType.Bool, 0, Constant(0, order: 0), Constant(0, order: 1));

        [UnityTest] public IEnumerator IntegerTrackAveragesAbsoluteSections() =>
            Blend(CineTrackType.Integer, 15, Constant(10, order: 0), Constant(21, order: 1));

        [UnityTest] public IEnumerator IntegerTrackAddsAdditiveSections() =>
            Blend(CineTrackType.Integer, 13, Constant(10, order: 0), Constant(3, CineBlend.Additive, 1));

        [UnityTest] public IEnumerator ByteTrackStepsToTheHighestOrder() =>
            Blend(CineTrackType.Byte, 7, Constant(2, order: 0), Constant(7, order: 1));
    }
}
