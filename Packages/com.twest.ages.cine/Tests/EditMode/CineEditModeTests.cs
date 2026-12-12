// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;
using UnityEngine;

namespace Ages.Cine.Tests
{
    /// <summary>Cooking checks that need no native library.</summary>
    public sealed class CineEditModeTests
    {
        CinematicSequence _sequence;

        [SetUp]
        public void SetUp() => _sequence = ScriptableObject.CreateInstance<CinematicSequence>();

        [TearDown]
        public void TearDown() => Object.DestroyImmediate(_sequence);

        static CineTrack FloatTrack(int binding, double to)
        {
            var channel = new CineChannel();
            channel.keys.Add(new CineKey { tick = 0, value = 0, interpolation = CineInterpolation.Linear });
            channel.keys.Add(new CineKey { tick = 24000, value = to, interpolation = CineInterpolation.Linear });
            var section = new CineSection { endTick = 24000 };
            section.channels.Add(channel);
            var track = new CineTrack { type = CineTrackType.Float, binding = binding, propertyName = "glow" };
            track.sections.Add(section);
            return track;
        }

        [Test]
        public void ValidatorChecksPass()
        {
            // Cook and link in the native library, editor audit, every window opens.
            Assert.AreEqual(0, CineValidator.RunChecks());
        }

        [Test]
        public void SequenceChecksOfferFixes()
        {
            _sequence.endTick = _sequence.startTick - 5;
            var issues = new System.Collections.Generic.List<Ages.EditorKit.AgesIssue>(Editor.CinematicChecks.Sequence(_sequence));
            Assert.IsNotEmpty(issues);
            Assert.IsTrue(issues.Exists(i => i.Fix != null), "the range problem has a one-click fix");
        }

        [Test]
        public void NameIdIsStableAndDistinct()
        {
            Assert.AreEqual(CineCooker.NameId("actor"), CineCooker.NameId("actor"));
            Assert.AreNotEqual(CineCooker.NameId("actor"), CineCooker.NameId("camera"));
        }

        [Test]
        public void CookingTwiceGivesTheSameHash()
        {
            _sequence.bindings.Add(new CineBinding { name = "actor", parent = -1 });
            _sequence.tracks.Add(FloatTrack(0, 1));
            Assert.AreEqual(CineCooker.Cook(_sequence).ContentHash, CineCooker.Cook(_sequence).ContentHash);
        }

        [Test]
        public void EditingAKeyChangesTheHash()
        {
            _sequence.bindings.Add(new CineBinding { name = "actor", parent = -1 });
            _sequence.tracks.Add(FloatTrack(0, 1));
            ulong before = CineCooker.Cook(_sequence).ContentHash;
            _sequence.tracks[0] = FloatTrack(0, 2);
            Assert.AreNotEqual(before, CineCooker.Cook(_sequence).ContentHash);
        }

        [Test]
        public void EventNamesAreRecordedByTheirId()
        {
            var section = new CineSection { endTick = 24000 };
            section.events.Add(new CineEventKey { tick = 100, eventName = "boom" });
            var track = new CineTrack { type = CineTrackType.Event };
            track.sections.Add(section);
            _sequence.tracks.Add(track);
            var cooked = CineCooker.Cook(_sequence);
            Assert.AreEqual("boom", cooked.EventNames[CineCooker.NameId("boom")]);
        }

        [Test]
        public void NestedSequenceIsCookedAsAChild()
        {
            var child = ScriptableObject.CreateInstance<CinematicSequence>();
            try
            {
                var section = new CineSection { endTick = 24000, sequence = child };
                var track = new CineTrack { type = CineTrackType.Sequence };
                track.sections.Add(section);
                _sequence.tracks.Add(track);
                Assert.AreEqual(1, CineCooker.Cook(_sequence).Children.Count);
            }
            finally { Object.DestroyImmediate(child); }
        }

        [Test]
        public void NestingInACycleIsRefused()
        {
            var section = new CineSection { endTick = 24000, sequence = _sequence };
            var track = new CineTrack { type = CineTrackType.Sequence };
            track.sections.Add(section);
            _sequence.tracks.Add(track);
            Assert.Throws<System.InvalidOperationException>(() => CineCooker.Cook(_sequence));
        }

        [Test]
        public void TicksPerSecondFollowsTheRate()
        {
            _sequence.tickRate = new Vector2Int(48000, 2);
            Assert.AreEqual(24000.0, _sequence.TicksPerSecond, 1e-9);
        }
    }
}
