// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Ability;
using Ages.Ability.Netcode;
using Ages.Netcode;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>
    /// A server world and a client world in one process over a loopback link, with latency, loss
    /// and a "force mispredict" switch. The client drives one hero and predicts it, the server the
    /// other; the overlay shows what the client predicts next to what the server decided.
    /// </summary>
    public sealed class ArenaNetMode : MonoBehaviour
    {
        public const float FixedDt = 1f / 60f;
        const ulong ClientPeer = 1;

        [Tooltip("Content of the arena: tags, cues, effects.")] public AbilityDatabase database;
        public AttributeSchema heroSchema;
        [Tooltip("Fireball, heal, haste, stun, shield, regen.")] public List<AbilityDefinition> abilities = new List<AbilityDefinition>();
        [Range(0, 400)] public int roundTripMs = 100;
        [Range(0, 100)] public int jitterMs = 10;
        [Range(0, 20)] public int lossPercent = 5;
        [Tooltip("The server refuses every third activation the client asks for.")] public bool forceMispredict;
        public bool autoRun = true;

        sealed class Side
        {
            public AbilityWorld World;
            public AbilityReplicator Replicator;
            public readonly ArenaHero[] Heroes = new ArenaHero[2];
            public GameObject Root;
        }

        LoopbackNet _net;
        Side _server, _client;

        public int Frame { get; private set; }
        /// <summary>Client activations the server accepted and refused.</summary>
        public int Accepted { get; private set; }
        public int Rejected { get; private set; }
        public bool IsRunning => _server != null;
        /// <summary>Stops the scripted moves, so the two ends can settle.</summary>
        public bool InputsStopped { get; set; }

        void Start()
        {
            if (autoRun) Begin();
        }

        void Update()
        {
            if (autoRun && IsRunning) Tick();
        }

        void OnDisable() => End();

        public void Begin()
        {
            if (IsRunning || database == null || heroSchema == null || abilities.Count < 6) return;
            Frame = Accepted = Rejected = 0;
            InputsStopped = false;
            _net = new LoopbackNet(7);
            var schema = ArenaNetHero.Replicated(heroSchema);
            _server = Make("Server", AgesAbilityH.AGES_AB_NET_SERVER, 0, schema);
            _client = Make("Client", AgesAbilityH.AGES_AB_NET_CLIENT, ClientPeer, schema);
            _server.Replicator.AddPeer(ClientPeer);
            _client.World.Event += OnClientEvent;
        }

        Side Make(string name, int mode, ulong peer, AttributeSchema schema)
        {
            var settings = AbilityWorldSettings.Default;
            settings.netMode = mode;
            settings.autoStep = false;
            bool server = mode == AgesAbilityH.AGES_AB_NET_SERVER;
            var side = new Side { World = AbilityWorld.Create(database, settings), Root = new GameObject(name) };
            side.World.Cues.Muted = !server && !Application.isPlaying;
            side.Replicator = new AbilityReplicator(side.World, _net.Link(peer), server);
            side.Root.transform.SetParent(transform, false);
            for (int i = 0; i < 2; i++)
            {
                var go = new GameObject(name + " hero " + i);
                go.SetActive(false);
                go.transform.SetParent(side.Root.transform, false);
                go.transform.position = new Vector3(i == 0 ? -4.5f : 4.5f, 1, 0);
                var actor = ArenaNetHero.AddTo(go, schema, abilities, i);
                go.SetActive(true);
                // Hero 0 belongs to the client, hero 1 to the server.
                var identity = new ActorNetIdentity
                {
                    netId = (ulong)i + 1,
                    ownerPeer = server && i == 0 ? ClientPeer : 0,
                    role = server ? AgesAbilityH.AGES_AB_ROLE_AUTHORITY
                        : i == 0 ? AgesAbilityH.AGES_AB_ROLE_AUTONOMOUS : AgesAbilityH.AGES_AB_ROLE_SIMULATED,
                };
                actor.Register(side.World, identity);
                side.Replicator.Add(identity.netId, actor.Handle, identity.ownerPeer);
                side.Heroes[i] = go.GetComponent<ArenaHero>();
            }
            side.Heroes[0].target = side.Heroes[1].Actor;
            side.Heroes[1].target = side.Heroes[0].Actor;
            return side;
        }

        void OnClientEvent(AbilityWorld world, in AgesAbEvent e)
        {
            if (e.kind != AgesAbilityH.AGES_AB_EV_PREDICTION) return;
            if (e.i1 != 0) Accepted++;
            else Rejected++;
        }

        /// <summary>One fixed step of both ends.</summary>
        public void Tick()
        {
            if (!IsRunning) return;
            _net.RoundTripMs = roundTripMs;
            _net.JitterMs = jitterMs;
            _net.LossPermille = lossPercent * 10;
            _server.Replicator.RejectEvery = forceMispredict ? 3 : 0;
            _net.Update(Frame * 1000L / 60);
            if (!InputsStopped)
            {
                ArenaNetHero.Act(Frame, 0, _client.Heroes[0], abilities);
                ArenaNetHero.Act(Frame, 1, _server.Heroes[1], abilities);
            }
            _server.World.Step(FixedDt);
            _client.World.Step(FixedDt);
            foreach (var hero in _server.Heroes) ArenaNetHero.Revive(hero.Actor);
            _server.Replicator.Flush();
            _client.Replicator.Flush();
            Frame++;
        }

        /// <summary>What the two ends disagree about right now, or null.</summary>
        public string Difference()
        {
            for (int i = 0; i < 2; i++)
            {
                var d = ArenaNetHero.Difference(_server.Heroes[i].Actor, _client.Heroes[i].Actor);
                if (d != null) return $"hero {i} {d}";
            }
            return null;
        }

        public void End()
        {
            if (!IsRunning) return;
            foreach (var side in new[] { _client, _server })
            {
                side.Replicator.Dispose();
                if (Application.isPlaying) Destroy(side.Root);
                else DestroyImmediate(side.Root);
                side.World.Dispose();
            }
            _server = _client = null;
        }

        void OnGUI()
        {
            if (!IsRunning) return;
            GUILayout.BeginArea(new Rect(12, 12, 380, 360), GUI.skin.box);
            roundTripMs = Slider("Round trip ms", roundTripMs, 400);
            jitterMs = Slider("Jitter ms", jitterMs, 100);
            lossPercent = Slider("Loss %", lossPercent, 20);
            forceMispredict = GUILayout.Toggle(forceMispredict, "Force mispredict (every third activation)");
            GUILayout.Label($"Predictions accepted {Accepted}, rejected {Rejected}");
            for (int i = 0; i < 2; i++)
            {
                GUILayout.Label(i == 0 ? "Your hero: predicted / confirmed" : "Other hero: seen / server");
                foreach (var name in new[] { "Health", "Mana", "MoveSpeed", "Shield" })
                    GUILayout.Label($"  {name}: {_client.Heroes[i].Actor.Get(name):0.#} / {_server.Heroes[i].Actor.Get(name):0.#}");
            }
            GUILayout.EndArea();
        }

        static int Slider(string label, int value, int max)
        {
            GUILayout.BeginHorizontal();
            GUILayout.Label($"{label}: {value}", GUILayout.Width(140));
            value = Mathf.RoundToInt(GUILayout.HorizontalSlider(value, 0, max));
            GUILayout.EndHorizontal();
            return value;
        }
    }
}
