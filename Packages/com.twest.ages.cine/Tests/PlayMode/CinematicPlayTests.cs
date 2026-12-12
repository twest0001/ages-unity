// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.TestTools;

namespace Ages.Cine.Tests
{
    /// <summary>Play-mode checks: fade drawing, eased camera blends, events and restore. Need the cine library.</summary>
    public sealed class CinematicPlayTests
    {
        const int Second = 24000;
        readonly System.Collections.Generic.List<Object> _made = new System.Collections.Generic.List<Object>();

        [TearDown]
        public void TearDown()
        {
            foreach (var o in _made) if (o) Object.Destroy(o);
            _made.Clear();
        }

        T Make<T>(T o) where T : Object { _made.Add(o); return o; }

        static CineChannel Ramp(double from, double to, int ticks)
        {
            var c = new CineChannel();
            c.keys.Add(new CineKey { tick = 0, value = from, interpolation = CineInterpolation.Linear });
            c.keys.Add(new CineKey { tick = ticks, value = to, interpolation = CineInterpolation.Linear });
            return c;
        }

        CinematicPlayer Player(CinematicSequence sequence)
        {
            var go = Make(new GameObject("cine test player"));
            go.SetActive(false);
            var player = go.AddComponent<CinematicPlayer>();
            player.sequence = sequence;
            player.playOnEnable = false;
            player.holdOnFinish = false;
            go.SetActive(true);
            return player;
        }

        static IEnumerator Seek(CinematicPlayer player, double seconds)
        {
            player.Play();
            player.Pause();
            player.SetTime(seconds);
            for (int i = 0; i < 3; i++) yield return null;
        }

        [UnityTest]
        public IEnumerator FadeTrackCoversTheScreenAndClearsOnStop()
        {
            var sequence = Make(ScriptableObject.CreateInstance<CinematicSequence>());
            sequence.endTick = 4 * Second;
            var section = new CineSection { endTick = 4 * Second, completion = CineCompletion.Restore };
            section.channels.Add(Ramp(0, 1, 2 * Second));
            var track = new CineTrack { type = CineTrackType.Fade };
            track.sections.Add(section);
            sequence.tracks.Add(track);

            var player = Player(sequence);
            Assert.IsNotNull(player.Instance, "the player did not join the cinematic world (library missing?)");
            yield return Seek(player, 1.0);
            Assert.AreEqual(0.5f, player.CurrentFade, 0.05f, "half way through the ramp");
            yield return Seek(player, 2.5);
            Assert.AreEqual(1f, player.CurrentFade, 0.01f, "past the last key the fade holds");
            player.fadeColor = Color.white;
            player.Stop();
            yield return null;
            Assert.AreEqual(0f, player.CurrentFade, 0.001f, "stopping clears the fade");
        }

        [UnityTest]
        public IEnumerator EasedCameraCutBlendsPoseThenSettles()
        {
            var a = Make(new GameObject("cam a")); var cameraA = a.AddComponent<Camera>();
            var b = Make(new GameObject("cam b")); var cameraB = b.AddComponent<Camera>();
            a.transform.position = new Vector3(0, 0, 0); cameraA.fieldOfView = 40f;
            b.transform.position = new Vector3(10, 0, 0); cameraB.fieldOfView = 80f;
            cameraB.enabled = false;

            var sequence = Make(ScriptableObject.CreateInstance<CinematicSequence>());
            sequence.endTick = 6 * Second;
            sequence.bindings.Add(new CineBinding { name = "a", parent = -1 });
            sequence.bindings.Add(new CineBinding { name = "b", parent = -1 });
            var cuts = new CineTrack { type = CineTrackType.CameraCut };
            cuts.sections.Add(new CineSection { startTick = 0, endTick = 6 * Second, cameraBinding = 0, order = 0 });
            // B cuts in at 2 s and eases in for 2 s with a straight line, so weight = (t - 2) / 2.
            cuts.sections.Add(new CineSection
            {
                startTick = 2 * Second, endTick = 6 * Second, cameraBinding = 1, order = 1,
                easeInTicks = 2 * Second, easeInCurve = 0,
            });
            sequence.tracks.Add(cuts);

            var go = Make(new GameObject("cine test player"));
            go.SetActive(false);
            var player = go.AddComponent<CinematicPlayer>();
            player.sequence = sequence;
            player.playOnEnable = false;
            player.bindings.Add(new CinematicPlayer.Binding { name = "a", target = a });
            player.bindings.Add(new CinematicPlayer.Binding { name = "b", target = b });
            go.SetActive(true);
            Assert.IsNotNull(player.Instance, "the player did not join the cinematic world (library missing?)");

            yield return Seek(player, 1.0);
            Assert.IsTrue(cameraA.enabled && !cameraB.enabled, "before the cut camera A is live");
            Assert.AreEqual(0f, a.transform.position.x, 0.001f);

            yield return Seek(player, 3.0);  // top weight 0.5: halfway between the two poses
            var live = cameraA.enabled ? cameraA : cameraB;
            Assert.AreEqual(5f, live.transform.position.x, 1.0f, "mid blend: pose between the cameras");
            Assert.That(live.fieldOfView, Is.InRange(50f, 70f), "mid blend: field of view between the cameras");

            yield return Seek(player, 5.0);  // settled on B
            Assert.IsTrue(cameraB.enabled && !cameraA.enabled, "after the blend camera B is live");
            Assert.AreEqual(10f, b.transform.position.x, 0.001f, "the authored pose is back");
            Assert.AreEqual(80f, cameraB.fieldOfView, 0.01f);

            player.Stop();
            yield return null;
            Assert.AreEqual(0f, a.transform.position.x, 0.001f, "poses are not left blended after stop");
            Assert.AreEqual(40f, cameraA.fieldOfView, 0.01f);
        }

        [UnityTest]
        public IEnumerator EventFiresOnceAndFinishedIsRaised()
        {
            var sequence = Make(ScriptableObject.CreateInstance<CinematicSequence>());
            sequence.endTick = 1 * Second;
            var section = new CineSection { endTick = 1 * Second };
            section.events.Add(new CineEventKey { tick = Second / 4, eventName = "go", intValue = 7 });
            var track = new CineTrack { type = CineTrackType.Event };
            track.sections.Add(section);
            sequence.tracks.Add(track);

            var player = Player(sequence);
            Assert.IsNotNull(player.Instance);
            int fired = 0, finished = 0, payload = 0;
            player.eventFired.AddListener((n, i, f) => { if (n == "go") { fired++; payload = i; } });
            player.finished.AddListener(() => finished++);
            player.rate = 4f;
            player.Play();
            for (int i = 0; i < 120 && finished == 0; i++) yield return null;
            Assert.AreEqual(1, fired, "the event fired once");
            Assert.AreEqual(7, payload);
            Assert.AreEqual(1, finished, "finished raised once");
        }
    }
}
