// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Cine.Editor;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cine.Tests
{
    /// <summary>The curve view logic, drag and drop onto tracks, the shot lookup and the editor window. No native library needed.</summary>
    public sealed class CineEditorTests
    {
        CinematicSequence _sequence;

        [SetUp]
        public void SetUp()
        {
            _sequence = ScriptableObject.CreateInstance<CinematicSequence>();
            _sequence.bindings.Add(new CineBinding { name = "hero", parent = -1 });
            _sequence.bindings.Add(new CineBinding { name = "cam", parent = -1 });
        }

        [TearDown]
        public void TearDown() => Object.DestroyImmediate(_sequence);

        static CineChannel Channel(params (int tick, double value)[] keys)
        {
            var c = new CineChannel();
            foreach (var (t, v) in keys)
                c.keys.Add(new CineKey { tick = t, value = v, interpolation = CineInterpolation.Cubic, tangent = CineTangent.Auto });
            return c;
        }

        // ---- curve maths -----------------------------------------------------

        [Test]
        public void EvaluateHitsKeysAndHoldsOutside()
        {
            var c = Channel((0, 0), (1000, 10), (2000, 4));
            Assert.AreEqual(0, CineCurveMath.Evaluate(c, 0), 1e-9);
            Assert.AreEqual(10, CineCurveMath.Evaluate(c, 1000), 1e-9);
            Assert.AreEqual(4, CineCurveMath.Evaluate(c, 2000), 1e-9);
            Assert.AreEqual(0, CineCurveMath.Evaluate(c, -500), 1e-9);
            Assert.AreEqual(4, CineCurveMath.Evaluate(c, 5000), 1e-9);
        }

        [Test]
        public void AutoTangentIsFlatAtAPeakAndDoesNotOvershoot()
        {
            var c = Channel((0, 0), (1000, 10), (2000, 4));
            var a = new double[3]; var l = new double[3];
            CineCurveMath.Tangents(c.keys, a, l);
            Assert.AreEqual(0, l[1], 1e-9, "a peak is flat");
            for (int t = 0; t <= 2000; t += 50)
                Assert.LessOrEqual(CineCurveMath.Evaluate(c, t), 10 + 1e-9, "no overshoot at " + t);
        }

        [Test]
        public void LinearAndConstantKeysInterpolate()
        {
            var c = new CineChannel();
            c.keys.Add(new CineKey { tick = 0, value = 0, interpolation = CineInterpolation.Linear });
            c.keys.Add(new CineKey { tick = 100, value = 10, interpolation = CineInterpolation.Constant });
            c.keys.Add(new CineKey { tick = 200, value = 20, interpolation = CineInterpolation.Constant });
            Assert.AreEqual(5, CineCurveMath.Evaluate(c, 50), 1e-9);
            Assert.AreEqual(10, CineCurveMath.Evaluate(c, 150), 1e-9);
        }

        [Test]
        public void ValueRangeIsNeverEmpty()
        {
            CineCurveMath.ValueRange(new[] { Channel((0, 3), (10, 3)) }, out double lo, out double hi);
            Assert.Less(lo, 3); Assert.Greater(hi, 3);
            CineCurveMath.ValueRange(new CineChannel[0], out lo, out hi);
            Assert.Less(lo, hi);
        }

        // ---- key and handle edits -------------------------------------------

        [Test]
        public void MovingAKeyCannotPassItsNeighbours()
        {
            var c = Channel((0, 0), (100, 1), (200, 2));
            CineCurveEdit.MoveKey(c, 1, 500, 7);
            Assert.AreEqual(199, c.keys[1].tick);
            Assert.AreEqual(7, c.keys[1].value);
            CineCurveEdit.MoveKey(c, 1, -50, 7);
            Assert.AreEqual(1, c.keys[1].tick);
        }

        [Test]
        public void DraggingAHandleSetsTheTangentAndBecomesAUserKey()
        {
            var c = Channel((0, 0), (300, 3), (600, 0));
            var a = new double[3]; var l = new double[3];
            CineCurveMath.Tangents(c.keys, a, l);
            // leave handle of key 1 to (400, 5): slope (5 - 3) / 100
            CineCurveEdit.DragHandle(c, 1, true, 400, 5, a, l);
            Assert.AreEqual(CineTangent.User, c.keys[1].tangent);
            Assert.AreEqual(0.02f, c.keys[1].leaveTangent, 1e-6f);
            Assert.AreEqual(0.02f, c.keys[1].arriveTangent, 1e-6f, "a user key moves both sides");
            // the curve now rises through the key
            Assert.Greater(CineCurveMath.Evaluate(c, 350), 3);
        }

        [Test]
        public void BrokenKeysKeepTheOtherSide()
        {
            var c = Channel((0, 0), (300, 3), (600, 0));
            var a = new double[3]; var l = new double[3];
            CineCurveMath.Tangents(c.keys, a, l);
            CineCurveEdit.SetTangentMode(c, 1, CineTangent.Break, a, l);
            CineCurveEdit.DragHandle(c, 1, false, 200, 0, a, l); // arrive handle down-left: slope positive
            Assert.AreEqual(CineTangent.Break, c.keys[1].tangent);
            Assert.AreEqual(0f, c.keys[1].leaveTangent, 1e-6f);
            Assert.AreEqual(0.03f, c.keys[1].arriveTangent, 1e-6f);
        }

        [Test]
        public void HandleSidesStayOnTheirSideOfTheKey()
        {
            var c = Channel((0, 0), (300, 3), (600, 0));
            var a = new double[3]; var l = new double[3];
            CineCurveMath.Tangents(c.keys, a, l);
            CineCurveEdit.DragHandle(c, 1, true, 100, 4, a, l); // dragged to the left of the key
            Assert.Greater(c.keys[1].leaveTangent, 0, "no sign flip: it still points to the right");
        }

        [Test]
        public void AddKeyReplacesTheKeyAtThatTick()
        {
            var c = Channel((0, 0), (100, 1));
            CineCurveEdit.AddKey(c, 50, 0.5);
            CineCurveEdit.AddKey(c, 50, 0.9);
            Assert.AreEqual(3, c.keys.Count);
            Assert.AreEqual(0.9, c.keys[1].value, 1e-9);
        }

        // ---- shots ----------------------------------------------------------

        [Test]
        public void ShotIsTheHighestOrderCut()
        {
            var cuts = new CineTrack { type = CineTrackType.CameraCut };
            cuts.sections.Add(new CineSection { startTick = 0, endTick = 1000, cameraBinding = 0, order = 0 });
            cuts.sections.Add(new CineSection { startTick = 500, endTick = 1000, cameraBinding = 1, order = 1 });
            _sequence.tracks.Add(cuts);
            Assert.IsTrue(CineShots.ShotAt(_sequence, 100, out var shot, out int b));
            Assert.AreEqual("hero", shot); Assert.AreEqual(0, b);
            Assert.IsTrue(CineShots.ShotAt(_sequence, 600, out shot, out b));
            Assert.AreEqual("cam", shot);
            Assert.IsFalse(CineShots.ShotAt(_sequence, 2000, out _, out _));
        }

        // ---- drag and drop --------------------------------------------------

        [Test]
        public void DroppedClipsBecomeSectionsOneAfterAnother()
        {
            var a = new AnimationClip { name = "a" };
            var b = new AnimationClip { name = "b" };
            var audio = AudioClip.Create("beep", 22050, 1, 22050, false);
            _sequence.tracks.Add(new CineTrack { type = CineTrackType.Animation, binding = 0 });
            int added = CineDrop.DropOnTrack(_sequence, 0, new Object[] { a, audio, b }, 1000);
            Assert.AreEqual(2, added, "the audio clip does not fit an animation track");
            var s = _sequence.tracks[0].sections;
            Assert.AreEqual(1000, s[0].startTick);
            Assert.AreEqual(s[0].endTick, s[1].startTick);
            Assert.AreSame(a, s[0].animationClip);
            Assert.AreSame(b, s[1].animationClip);
            Object.DestroyImmediate(a); Object.DestroyImmediate(b); Object.DestroyImmediate(audio);
        }

        [Test]
        public void DroppingOnNothingMakesTracksPerKind()
        {
            var a = new AnimationClip { name = "a" };
            var audio = AudioClip.Create("beep", 24000, 1, 24000, false);
            var nested = ScriptableObject.CreateInstance<CinematicSequence>();
            nested.endTick = 5000;
            int tracks = CineDrop.DropOnEmpty(_sequence, new Object[] { a, audio, nested, null }, 240);
            Assert.AreEqual(3, tracks);
            var types = _sequence.tracks.Select(t => t.type).ToArray();
            CollectionAssert.AreEquivalent(new[] { CineTrackType.Animation, CineTrackType.Audio, CineTrackType.Sequence }, types);
            var seqTrack = _sequence.tracks.First(t => t.type == CineTrackType.Sequence);
            Assert.AreEqual(-1, seqTrack.binding, "a nested sequence is a master track");
            Assert.AreEqual(5000, seqTrack.sections[0].endTick - seqTrack.sections[0].startTick);
            Assert.AreSame(nested, seqTrack.sections[0].sequence);
            var audioTrack = _sequence.tracks.First(t => t.type == CineTrackType.Audio);
            Assert.AreEqual((int)_sequence.TicksPerSecond, audioTrack.sections[0].endTick - audioTrack.sections[0].startTick);
            Object.DestroyImmediate(a); Object.DestroyImmediate(audio); Object.DestroyImmediate(nested);
        }

        [Test]
        public void OverlappingDropsUseAnotherRow()
        {
            var a = new AnimationClip { name = "a" };
            a.SetCurve("", typeof(Transform), "localPosition.x", AnimationCurve.Linear(0, 0, 1, 1));
            _sequence.tracks.Add(new CineTrack { type = CineTrackType.Animation, binding = 0 });
            CineDrop.DropOnTrack(_sequence, 0, new Object[] { a }, 0);
            CineDrop.DropOnTrack(_sequence, 0, new Object[] { a }, 100);
            var s = _sequence.tracks[0].sections;
            Assert.AreEqual(0, s[0].row);
            Assert.AreEqual(1, s[1].row);
            Assert.Greater(s[1].order, s[0].order);
            Object.DestroyImmediate(a);
        }

        [Test]
        public void DropOnAnEmptySequenceCreatesABinding()
        {
            _sequence.bindings.Clear();
            var a = new AnimationClip { name = "a" };
            CineDrop.DropOnEmpty(_sequence, new Object[] { a }, 0);
            Assert.AreEqual(1, _sequence.bindings.Count);
            Assert.AreEqual(0, _sequence.tracks[0].binding);
            Object.DestroyImmediate(a);
        }

        // ---- scrub preview outside Play mode --------------------------------------

        (CinematicPlayer player, GameObject hero) PreviewScene(out int fired)
        {
            var move = new CineSection { endTick = 24000 };
            for (int c = 0; c < 9; c++) move.channels.Add(new CineChannel());
            move.channels[0].keys.Add(new CineKey { tick = 0, value = 0, interpolation = CineInterpolation.Linear });
            move.channels[0].keys.Add(new CineKey { tick = 24000, value = 10, interpolation = CineInterpolation.Linear });
            for (int c = 6; c < 9; c++) { move.channels[c].hasDefault = true; move.channels[c].defaultValue = 1; }
            _sequence.endTick = 24000;
            _sequence.tracks.Add(new CineTrack { type = CineTrackType.Transform, binding = 0, sections = { move } });
            var events = new CineSection { endTick = 24000 };
            events.events.Add(new CineEventKey { tick = 6000, eventName = "go" });
            _sequence.tracks.Add(new CineTrack { type = CineTrackType.Event, sections = { events } });

            var hero = new GameObject("preview hero");
            hero.transform.localPosition = new Vector3(2, 0, 0);
            var host = new GameObject("preview player");
            var player = host.AddComponent<CinematicPlayer>();
            player.sequence = _sequence;
            player.playOnEnable = false;
            player.bindings.Add(new CinematicPlayer.Binding { name = "hero", target = hero });
            int count = 0;
            player.eventFired.AddListener((n, i, f) => count++);
            fired = 0;
            _fired = () => count;
            return (player, hero);
        }

        System.Func<int> _fired;

        [Test]
        public void PreviewScrubsTheSceneAndStopRestoresIt()
        {
            var (player, hero) = PreviewScene(out _);
            try
            {
                Assert.IsTrue(CinematicPreview.Start(player), "the preview started");
                CinematicPreview.Scrub(0.5);
                Assert.AreEqual(5f, hero.transform.localPosition.x, 1e-3f);
                CinematicPreview.Scrub(1.0);
                Assert.AreEqual(10f, hero.transform.localPosition.x, 1e-3f);
                CinematicPreview.Scrub(0.0);
                Assert.AreEqual(0f, hero.transform.localPosition.x, 1e-3f);
                Assert.AreEqual(0, _fired(), "events do not fire in a preview");
                CinematicPreview.Stop();
                Assert.IsFalse(CinematicPreview.Active);
                Assert.AreEqual(2f, hero.transform.localPosition.x, 1e-4f, "stopping restores the original value");
            }
            finally
            {
                CinematicPreview.Stop();
                Object.DestroyImmediate(hero); Object.DestroyImmediate(player.gameObject);
            }
        }

        [Test]
        public void EditorContextDrivesThePreviewAndStaleEditsRestart()
        {
            var (player, hero) = PreviewScene(out _);
            try
            {
                CineEditorContext.SetSequence(_sequence, this);
                Assert.IsTrue(CineEditorContext.SetPreview(true, this));
                CineEditorContext.SetPlayhead(0.5, this);
                Assert.AreEqual(5f, hero.transform.localPosition.x, 1e-3f);
                // an edit makes the cooked copy stale; the next scrub shows the edited sequence
                _sequence.tracks[0].sections[0].channels[0].keys[1] = new CineKey
                { tick = 24000, value = 20, interpolation = CineInterpolation.Linear };
                _sequence.MarkEdited();
                CineEditorContext.SetPlayhead(0.5, this);
                Assert.AreEqual(10f, hero.transform.localPosition.x, 1e-3f);
                CineEditorContext.StopPreview(this);
                Assert.IsFalse(CineEditorContext.PreviewActive);
                Assert.AreEqual(2f, hero.transform.localPosition.x, 1e-4f);
            }
            finally
            {
                CineEditorContext.StopPreview(this);
                CineEditorContext.SetSequence(null, this);
                Object.DestroyImmediate(hero); Object.DestroyImmediate(player.gameObject);
            }
        }

        [Test]
        public void PreviewNeedsAScenePlayer()
        {
            CineEditorContext.SetSequence(_sequence, this);
            try { Assert.IsFalse(CineEditorContext.SetPreview(true, this), "no player uses the sequence"); }
            finally { CineEditorContext.SetSequence(null, this); }
        }

        // ---- window ---------------------------------------------------------

        [Test]
        public void WindowShowsCurvesForTheSelectedSection()
        {
            var channel = Channel((0, 0), (1000, 2), (2000, 1));
            var section = new CineSection { endTick = 2000 };
            section.channels.Add(channel);
            _sequence.tracks.Add(new CineTrack { type = CineTrackType.Float, binding = 0, propertyName = "glow", sections = { section } });
            var window = CinematicEditorWindow.Open();
            try
            {
                CinematicEditorWindow.Open(_sequence);
                window.SelectForTest(0, 0);
                Assert.IsNotNull(window.Curves);
                Assert.AreSame(section, window.Curves.Section);
                window.Curves.Select(0, 1);
                Assert.AreEqual(1, window.Curves.SelectedKey);
                window.Curves.DeleteSelected();
                Assert.AreEqual(2, channel.keys.Count, "Delete removes the selected key");
                // a drop on the lane adds sections, a drop on nothing adds tracks
                var clip = new AnimationClip { name = "dropped" };
                int added = window.DropAssets(-1, new Object[] { clip }, 240);
                Assert.AreEqual(1, added);
                Assert.AreEqual(2, _sequence.tracks.Count);
                Undo.PerformUndo();
                Object.DestroyImmediate(clip);
            }
            finally { window.Close(); }
        }
    }
}
