// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Move;
using Ages.Move.Netcode;
using Ages.Netcode;
using UnityEngine;

namespace Ages.Samples.Movement
{
    /// <summary>
    /// A server and two clients in one process over a lossy loopback. You see what
    /// client 1 sees; the white capsules are the server's truth, drawn one step to
    /// the side. "Mispredict" shoves the server's copy so client 1 has to correct.
    /// </summary>
    public sealed class PlaygroundNet : MonoBehaviour
    {
        [System.Serializable]
        public sealed class Peer
        {
            public AgesMotionWorld world;
            [Tooltip("This world's copy of the two characters.")]
            public List<AgesCharacterMotor> characters = new List<AgesCharacterMotor>();
        }

        [Tooltip("Server, client 1, client 2.")]
        public Peer[] peers = new Peer[3];
        public List<Transform> serverGhosts = new List<Transform>();
        public Vector3 ghostOffset = new Vector3(0, 0, 1.2f);
        [Range(0, 500)] public int roundTripMs = 150;
        [Range(0, 100)] public int jitterMs = 20;
        [Range(0, 300)] public int lossPermille = 50;

        LoopbackNet _net;
        AgesMoveNetSync[] _syncs;
        long _frame;
        Vector3 _shown;
        public float LargestCorrectionStep { get; private set; }
        public int Corrections => _syncs == null ? 0 : _syncs[1].Corrections;
        public int ResimulatedTicks => _syncs == null ? 0 : _syncs[1].ResimulatedTicks;

        void Start() => Open();
        void OnDestroy() => Close();

        /// <summary>Join the three worlds. Start() does this; hand-stepped tools call it themselves.</summary>
        public void Open()
        {
            if (_syncs != null) return;
            _net = new LoopbackNet(7);
            _syncs = new AgesMoveNetSync[peers.Length];
            for (int p = 0; p < peers.Length; p++)
            {
                var world = peers[p].world;
                world.automatic = false;
                world.Create();
                _syncs[p] = new AgesMoveNetSync(world, _net.Link((ulong)p), p == 0);
                for (int c = 0; c < peers[p].characters.Count; c++)
                {
                    var motor = peers[p].characters[c];
                    world.Add(motor);
                    _syncs[p].Register((ulong)c + 1, motor, (ulong)c + 1);
                }
            }
        }

        public void Close()
        {
            if (_syncs == null) return;
            foreach (var sync in _syncs) sync.Dispose();
            _syncs = null;
        }

        /// <summary>One fixed tick of everyone.</summary>
        public void Step()
        {
            if (_syncs == null) return;
            _net.RoundTripMs = roundTripMs;
            _net.JitterMs = jitterMs;
            _net.LossPermille = lossPermille;
            _net.Update(_frame * 20);
            Drive();
            foreach (var peer in peers) peer.world.Step();
            _frame++;
            var truth = peers[0].characters;
            for (int i = 0; i < truth.Count && i < serverGhosts.Count; i++)
                serverGhosts[i].position = truth[i].Position + ghostOffset;
        }

        public void Mispredict()
        {
            var server = peers[0].characters[0];
            server.Teleport(server.transform.position + server.transform.right * 0.5f);
        }

        // Each client drives its own character; the other copies follow the network.
        void Drive()
        {
            var one = peers[1].characters[0];
            var two = peers[2].characters[1];
            one.MoveVelocity(Vector3.right * ((_frame / 90) % 2 == 0 ? 2.8f : -2.8f));
            var sides = new[] { Vector3.forward, Vector3.right, Vector3.back, Vector3.left };
            two.MoveVelocity(sides[(_frame / 50) % 4] * 2.8f);
            if (_frame % 140 == 60) two.Jump();
        }

        /// <summary>Show client 1's world, and note the largest move on screen that its own velocity does not explain.</summary>
        public void Present(float alpha, float frameSeconds)
        {
            var client = peers[1].world;
            client.Present(alpha, frameSeconds);
            var mine = peers[1].characters[0];
            if (mine.visual == null || !mine.IsRegistered) return;
            Vector3 beyond = mine.visual.position - _shown - mine.State.velocity.ToUnity() * frameSeconds;
            _shown = mine.visual.position;
            if (_frame > 100) LargestCorrectionStep = Mathf.Max(LargestCorrectionStep, beyond.magnitude);
        }

        void FixedUpdate() => Step();

        void LateUpdate()
        {
            if (_syncs == null || Time.fixedDeltaTime <= 0) return;
            Present((Time.time - Time.fixedTime) / Time.fixedDeltaTime, Time.deltaTime);
        }

        void OnGUI()
        {
            GUILayout.BeginArea(new Rect(12, 12, 340, 210), GUI.skin.box);
            GUILayout.Label($"round trip {roundTripMs} ms");
            roundTripMs = (int)GUILayout.HorizontalSlider(roundTripMs, 0, 500);
            GUILayout.Label($"jitter {jitterMs} ms");
            jitterMs = (int)GUILayout.HorizontalSlider(jitterMs, 0, 100);
            GUILayout.Label($"loss {lossPermille / 10f:F1} %");
            lossPermille = (int)GUILayout.HorizontalSlider(lossPermille, 0, 300);
            if (GUILayout.Button("Force mispredict")) Mispredict();
            GUILayout.Label($"client 1: {Corrections} corrections, {ResimulatedTicks} ticks simulated again");
            GUILayout.EndArea();
        }
    }
}
