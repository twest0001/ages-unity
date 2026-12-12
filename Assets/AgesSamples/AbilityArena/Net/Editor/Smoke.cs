// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// ABL-C-7: the Arena net mode, first over the loopback (900 frames), then with a Netcode for
// GameObjects host and client in this one editor process (600 frames of play, then settle).
// -batchmode -nographics -executeMethod Ages.Ability.Netcode.Tests.Smoke.Run
// No -quit: the run needs Play mode and exits by itself.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using Ages.Samples.AbilityArena;
using Ages.Samples.AbilityArena.EditorTools;
using Unity.Netcode;
using Unity.Netcode.Transports.UTP;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Ability.Netcode.Tests
{
    public static class Smoke
    {
        const string Root = "Assets/AgesSamples/AbilityArena";
        const string Content = Root + "/Content";
        const string RunningKey = "Ages.Ability.Netcode.Smoke";
        const string BuiltKey = "Ages.Ability.Netcode.Smoke.Built";
        const string StartKey = "Ages.Ability.Netcode.Smoke.Start";
        const int PlayFrames = 600, SettleFrames = 180, TimeoutSeconds = 240;
        const ushort Port = 7787;

        static int s_step, s_frame, s_lastPlayerFrame = -1, s_waited;
        static readonly List<string> s_errors = new List<string>();
        static AbilityDatabase s_database;
        static AttributeSchema s_schema;
        static List<AbilityDefinition> s_abilities;
        static NetworkManager s_host, s_client;
        static GameObject s_template;
        static ulong[] s_ids;
        static ArenaHero[] s_server, s_remote;
        static int s_accepted, s_rejected, s_settled;
        static string s_difference;

        public static void Run()
        {
            // The sample's assets are generated; make them if this checkout has none.
            bool built = !File.Exists(Content + "/ArenaDatabase.asset");
            if (built) ArenaBuilder.Build();
            SessionState.SetBool(BuiltKey, built);
            SessionState.SetBool(RunningKey, true);
            SessionState.SetFloat(StartKey, (float)EditorApplication.timeSinceStartup);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            Hook();
            EditorApplication.EnterPlaymode();
        }

        // Entering Play mode reloads the scripts, so the hook is set again from here.
        [InitializeOnLoadMethod]
        static void Hook()
        {
            if (!SessionState.GetBool(RunningKey, false)) return;
            EditorApplication.update -= Update;
            EditorApplication.update += Update;
        }

        static void Update()
        {
            try
            {
                if (EditorApplication.timeSinceStartup - SessionState.GetFloat(StartKey, 0) > TimeoutSeconds)
                {
                    Fail($"timed out in step {s_step} at frame {s_frame}");
                    return;
                }
                if (!EditorApplication.isPlaying || Time.frameCount == s_lastPlayerFrame) return;
                s_lastPlayerFrame = Time.frameCount;
                Step();
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Fail(e.Message);
            }
        }

        static void Step()
        {
            switch (s_step)
            {
                case 0:
                    Application.logMessageReceived += OnLog;
                    Application.runInBackground = true;
                    Time.captureDeltaTime = ArenaNetMode.FixedDt;
                    Load();
                    if (!Loopback()) return;
                    StartNgo();
                    s_step = 1;
                    break;
                case 1: // until the client is in
                    if (!s_client.IsConnectedClient || s_host.ConnectedClientsIds.Count < 2)
                    {
                        if (++s_waited > 3000) Fail("the client never connected");
                        return;
                    }
                    Spawn();
                    s_waited = 0;
                    s_step = 2;
                    break;
                case 2: // until both ends have both heroes and the grants have arrived
                    if (!Find() || ++s_waited < 30) return;
                    s_step = 3;
                    break;
                case 3:
                    Play();
                    break;
            }
        }

        static void Load()
        {
            T At<T>(string name) where T : Object =>
                AssetDatabase.LoadAssetAtPath<T>($"{Content}/{name}.asset") ?? throw new InvalidOperationException(name + " is missing");
            s_database = At<AbilityDatabase>("ArenaDatabase");
            s_schema = At<AttributeSchema>("HeroAttributes");
            s_abilities = new[] { "Fireball", "Heal", "Haste", "Stun", "Shield", "Regen" }.Select(At<AbilityDefinition>).ToList();
        }

        static bool Loopback()
        {
            var mode = new GameObject("Loopback net mode").AddComponent<ArenaNetMode>();
            mode.autoRun = false;
            mode.database = s_database;
            mode.heroSchema = s_schema;
            mode.abilities = s_abilities;
            mode.forceMispredict = true;
            mode.Begin();
            string difference = null;
            int settled = 0;
            for (int f = 0; f < PlayFrames + 300; f++)
            {
                if (f == PlayFrames) mode.InputsStopped = true;
                mode.Tick();
                if (f < PlayFrames + 240) continue;
                var d = mode.Difference();
                if (d == null) settled++;
                else difference = d;
            }
            bool ok = mode.Accepted > 0 && mode.Rejected > 0 && settled > 0 && s_errors.Count == 0;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} ABL-C-7 loopback net mode, 100 ms and 5% loss: " +
                      $"{mode.Accepted} predictions accepted, {mode.Rejected} rejected, {settled}/60 final frames equal" +
                      (settled == 0 ? ", " + difference : ""));
            mode.End();
            Object.Destroy(mode.gameObject);
            if (!ok) Fail("loopback net mode");
            return ok;
        }

        static void StartNgo()
        {
            // A template under an inactive parent acts as the network prefab; it never runs itself.
            var holder = new GameObject("Prefabs");
            holder.SetActive(false);
            Object.DontDestroyOnLoad(holder);
            s_template = new GameObject("Net hero");
            s_template.transform.SetParent(holder.transform, false);
            var network = s_template.AddComponent<NetworkObject>();
            var hash = typeof(NetworkObject).GetField("GlobalObjectIdHash", BindingFlags.Instance | BindingFlags.NonPublic);
            hash.SetValue(network, 0xA6E50001u); // normally set when a prefab asset is saved
            ArenaNetHero.AddTo(s_template, ArenaNetHero.Replicated(s_schema), s_abilities, 0);
            s_template.AddComponent<AbilityNetActor>();

            s_host = Manager("Host");
            s_client = Manager("Client");
            if (!s_host.StartHost()) throw new InvalidOperationException("StartHost failed");
            if (!s_client.StartClient()) throw new InvalidOperationException("StartClient failed");
        }

        static NetworkManager Manager(string name)
        {
            var go = new GameObject(name);
            var manager = go.AddComponent<NetworkManager>();
            var transport = go.AddComponent<UnityTransport>();
            transport.SetConnectionData("127.0.0.1", Port);
            manager.NetworkConfig = new NetworkConfig { NetworkTransport = transport, EnableSceneManagement = false, TickRate = 60 };
            manager.NetworkConfig.Prefabs.Add(new NetworkPrefab { Prefab = s_template });
            var driver = go.AddComponent<AbilityNetDriver>();
            driver.database = s_database;
            return manager;
        }

        static void Spawn()
        {
            s_ids = new ulong[2];
            for (int i = 0; i < 2; i++)
            {
                var go = Object.Instantiate(s_template);
                go.transform.position = new Vector3(i == 0 ? -4.5f : 4.5f, 1, 0);
                var network = go.GetComponent<NetworkObject>();
                // Hero 0 is the client's, hero 1 the host's.
                if (i == 0) network.SpawnWithOwnership(s_client.LocalClientId);
                else network.Spawn();
                s_ids[i] = network.NetworkObjectId;
            }
        }

        static ArenaHero[] Heroes(NetworkManager manager)
        {
            var heroes = new ArenaHero[2];
            for (int i = 0; i < 2; i++)
            {
                if (!manager.SpawnManager.SpawnedObjects.TryGetValue(s_ids[i], out var network)) return null;
                heroes[i] = network.GetComponent<ArenaHero>();
                if (heroes[i] == null || !heroes[i].Actor.IsRegistered) return null;
            }
            heroes[0].target = heroes[1].Actor;
            heroes[1].target = heroes[0].Actor;
            return heroes;
        }

        static bool Find()
        {
            s_server = Heroes(s_host);
            s_remote = Heroes(s_client);
            if (s_server != null && s_remote != null) return true;
            if (s_waited > 600) Fail("the heroes did not spawn on both ends");
            s_waited++;
            return false;
        }

        static void Play()
        {
            var server = s_host.GetComponent<AbilityNetDriver>();
            if (s_frame == 0)
            {
                s_client.GetComponent<AbilityNetDriver>().World.Event += OnClientEvent;
                server.Replicator.RejectEvery = 3;
            }
            if (s_frame < PlayFrames)
            {
                ArenaNetHero.Act(s_frame, 0, s_remote[0], s_abilities); // predicted on the client
                ArenaNetHero.Act(s_frame, 1, s_server[1], s_abilities); // the host's own
            }
            else if (s_frame == PlayFrames) server.Replicator.RejectEvery = 0;
            foreach (var hero in s_server) ArenaNetHero.Revive(hero.Actor);
            // Regeneration keeps the server moving, so the ends must agree on some of the last frames.
            if (s_frame >= PlayFrames + SettleFrames - 60)
            {
                var d = ArenaNetHero.Difference(s_server[0].Actor, s_remote[0].Actor) ??
                        ArenaNetHero.Difference(s_server[1].Actor, s_remote[1].Actor);
                if (d == null) s_settled++;
                else s_difference = d;
            }
            if (++s_frame < PlayFrames + SettleFrames) return;

            var stats = server.Replicator.Stats;
            var back = s_client.GetComponent<AbilityNetDriver>().Replicator.Stats;
            bool ok = s_accepted > 0 && s_rejected > 0 && s_settled > 0 && s_errors.Count == 0 &&
                      stats.Errors == 0 && back.Errors == 0 && back.StatesApplied > 0;
            Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} ABL-C-7 NGO host and client, {PlayFrames} frames: " +
                      $"{s_accepted} predictions accepted, {s_rejected} rejected, {s_settled}/60 final frames equal" +
                      (s_settled == 0 ? ", " + s_difference : "") +
                      $"; client sent {back.MessagesSent} messages in {back.MessagePackets} packets, server " +
                      $"{stats.MessagesSent} in {stats.MessagePackets}; state to owner {stats.OwnerStates} x " +
                      $"{(stats.OwnerStates > 0 ? stats.OwnerBytes / stats.OwnerStates : 0)} B, errors " +
                      $"{stats.Errors}+{back.Errors}, log errors {s_errors.Count}");
            if (!ok)
            {
                Fail("NGO net mode");
                return;
            }
            Finish(0);
        }

        static void OnClientEvent(AbilityWorld world, in AgesAbEvent e)
        {
            if (e.kind != AgesAbilityH.AGES_AB_EV_PREDICTION) return;
            if (e.i1 != 0) s_accepted++;
            else s_rejected++;
        }

        static void OnLog(string message, string stack, LogType type)
        {
            // The editor's own search indexer can throw while it starts up in a fresh project.
            if (stack != null && stack.Contains("UnityEditor.Search.")) return;
            if (type == LogType.Error || type == LogType.Exception || type == LogType.Assert) s_errors.Add(message);
        }

        static void Fail(string why)
        {
            Debug.Log($"AGES-FAIL ABL-C-7 {why}" + (s_errors.Count > 0 ? "; first error: " + s_errors[0] : ""));
            Finish(1);
        }

        static void Finish(int code)
        {
            if (code == 0) Debug.Log("AGES-PASS ABL-C-7");
            EditorApplication.update -= Update;
            Application.logMessageReceived -= OnLog;
            SessionState.SetBool(RunningKey, false);
            if (s_client != null) s_client.Shutdown();
            if (s_host != null) s_host.Shutdown();
            if (SessionState.GetBool(BuiltKey, false))
            {
                AssetDatabase.DeleteAsset(Content);
                AssetDatabase.DeleteAsset(Root + "/AbilityArena.unity");
            }
            EditorApplication.Exit(code);
        }
    }
}
