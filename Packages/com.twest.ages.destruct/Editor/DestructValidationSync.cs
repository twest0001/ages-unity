// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Physics;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Destruct.Editor
{
    // Checks for co-op: a hit on frozen debris packed into a shared static body
    // reaches the right destruction body and shape, and debris poses synced from a
    // host to two clients put every client piece where the host's is. Part of
    // DestructValidation.Run.
    public static unsafe partial class DestructValidation
    {
        static void Sync()
        {
            Section("merged-hit", MergedHit);
            Section("pose-sync", PoseSync);
        }

        sealed class Peer
        {
            public AgesPhysicsWorld phys;
            public AgesDestructionWorld world;
            public AgesDestructible d;
        }

        static Peer MakePeer(string name, DestructCollectionAsset asset, bool replica, AgesGravity gravity, List<GameObject> objects)
        {
            var peer = new Peer();
            var physGo = new GameObject(name + " physics");
            objects.Add(physGo);
            peer.phys = physGo.AddComponent<AgesPhysicsWorld>();
            peer.phys.gravityMode = gravity;
            peer.phys.autoSimulate = false;
            peer.phys.Build();
            var worldGo = new GameObject(name + " world");
            objects.Add(worldGo);
            peer.world = worldGo.AddComponent<AgesDestructionWorld>();
            peer.world.physicsWorld = peer.phys;
            peer.world.autoSimulate = false;
            peer.world.Build();
            peer.d = new GameObject(name).AddComponent<AgesDestructible>();
            objects.Add(peer.d.gameObject);
            peer.d.replica = replica;
            peer.d.collection = asset;
            peer.world.Add(peer.d);
            return peer;
        }

        static void StepPeer(Peer p)
        {
            p.phys.Simulate(1f / 50f);
            p.world.Simulate(1f / 50f);
        }

        static void TeardownPeer(Peer p)
        {
            if (p == null) return;
            if (p.world != null) p.world.Teardown();
            if (p.phys != null) p.phys.Teardown();
        }

        static void MergedHit()
        {
            var objects = new List<GameObject>();
            DestructCollectionAsset asset = null;
            Peer peer = null;
            try
            {
                asset = Built(CubeMesh(), 10, DestructMaterialPreset.Custom);
                var physGo = new GameObject("Merged hit physics");
                objects.Add(physGo);
                var phys = physGo.AddComponent<AgesPhysicsWorld>();
                phys.gravityMode = AgesGravity.None;
                phys.autoSimulate = false;
                phys.Build();
                var worldGo = new GameObject("Merged hit world");
                objects.Add(worldGo);
                var world = worldGo.AddComponent<AgesDestructionWorld>();
                world.physicsWorld = phys;
                world.autoSimulate = false;
                world.maxDebrisBodies = 1;
                world.freezeOverCap = true;
                world.mergeFrozenDebris = true;
                world.Build();
                peer = new Peer { phys = phys, world = world };
                var a = new GameObject("Pile").AddComponent<AgesDestructible>();
                objects.Add(a.gameObject);
                a.collection = asset;
                world.Add(a);

                world.ApplyStrain(a.Handle, Vector3.zero, 10, 1e9f, false);
                for (int i = 0; i < 3; i++) StepPeer(peer);
                var (merged, groups) = world.MergeStats();
                Check(merged > 0 && groups == 1, $"merged hit: {merged} frozen pieces packed into {groups} shared body");

                // A ball flies into the pile along -x.
                var preset = phys.Settings != null ? phys.Settings.Resolve(null, 0, true) : AgesCollisionSettings.BuiltIn(true);
                var shape = new AgesPhysShapeDesc
                {
                    local = new AgesTransform { rot = new AgesQuat { w = 1 }, scale = new AgesVec3 { x = 1, y = 1, z = 1 } },
                    geom = AgesPhysH.AGES_PHYS_GEOM_SPHERE,
                    flags = AgesPhysH.AGES_PHYS_SHAPE_SIM | AgesPhysH.AGES_PHYS_SHAPE_QUERY | AgesPhysH.AGES_PHYS_SHAPE_NOTIFY,
                    radius = 0.2f,
                    filter = preset.ToNative(),
                };
                var desc = new AgesPhysBodyDesc
                {
                    size = (uint)sizeof(AgesPhysBodyDesc),
                    version = AgesPhysH.AGES_PHYS_BODY_DESC_VERSION,
                    type = AgesPhysH.AGES_PHYS_BODY_DYNAMIC,
                    transform = new AgesTransform
                    {
                        pos = new AgesVec3 { x = 2.5f },
                        rot = new AgesQuat { w = 1 },
                        scale = new AgesVec3 { x = 1, y = 1, z = 1 },
                    },
                    linear_velocity = new AgesVec3 { x = -10 },
                    shape_count = 1,
                    shapes = &shape,
                };
                AgesPhysBody ball;
                AgesCore.Check(PhysSystem.Api.bodies_create(PhysSystem.Context, phys.Handle, &desc, 1, &ball), "bodies_create");

                int onMerged = 0, wrongShape = 0;
                var hitBodies = new HashSet<ulong>();
                for (int i = 0; i < 30; i++)
                {
                    StepPeer(peer);
                    foreach (var c in world.LastContacts)
                    {
                        if (!world.Bridge.IsMerged(c.body.id)) continue;
                        onMerged++;
                        hitBodies.Add(c.body.id);
                        if (c.shape >= world.Bridge.ShapeCount(c.body.id)) wrongShape++;
                    }
                }
                AgesPhysBodyState state;
                AgesCore.Check(PhysSystem.Api.bodies_get_state(PhysSystem.Context, phys.Handle, &ball, 1, &state), "bodies_get_state");
                Check(onMerged > 0 && wrongShape == 0,
                      $"merged hit: the ball's contacts on the shared body reach {hitBodies.Count} piece bodies, every shape in range ({onMerged} contacts)");
                Check(state.linear_velocity.x > -10f + 1f, $"merged hit: the shared static body stopped the ball (vx {state.linear_velocity.x:0.##})"); // AGES-AXIS-OK: along the throw
                (merged, _) = world.MergeStats();
                Check(merged > 0 && world.Stats().frozen_bodies == merged, "merged hit: hit pieces stay merged (the library did not move them)");
                AgesCore.Check(PhysSystem.Api.bodies_destroy(PhysSystem.Context, phys.Handle, &ball, 1), "bodies_destroy");
            }
            finally
            {
                TeardownPeer(peer);
                foreach (var go in objects) Object.DestroyImmediate(go);
                Free(asset);
            }
        }

        static bool SamePieces(List<AgesDestructible.PieceSnapshot> want, List<AgesDestructible.PieceSnapshot> got, float tolerance, out float worst)
        {
            worst = 0;
            if (want.Count != got.Count) return false;
            for (int i = 0; i < want.Count; i++)
            {
                if (want[i].node != got[i].node) return false;
                worst = Mathf.Max(worst, Vector3.Distance(want[i].position, got[i].position));
                worst = Mathf.Max(worst, Quaternion.Angle(want[i].rotation, got[i].rotation) * Mathf.Deg2Rad);
            }
            return worst <= tolerance;
        }

        static void PoseSync()
        {
            var objects = new List<GameObject>();
            DestructCollectionAsset asset = null;
            Peer host = null, a = null, b = null;
            try
            {
                asset = Built(CubeMesh(), 12, DestructMaterialPreset.Custom);
                host = MakePeer("Host", asset, false, AgesGravity.UnityGravity, objects);
                a = MakePeer("Client A", asset, true, AgesGravity.UnityGravity, objects);
                b = MakePeer("Client B", asset, true, AgesGravity.UnityGravity, objects);
                var clients = new[] { a, b };
                var bits = new uint[host.d.BitWords];

                void Send()
                {
                    host.d.ReleasedBits(bits);
                    var poses = host.d.Poses();
                    foreach (var c in clients)
                    {
                        c.d.ApplyReleasedBits(bits);
                        c.d.ApplyPoses(poses);
                    }
                }

                // Before anything breaks a pose names only the whole object, which has not moved.
                var whole = host.d.Poses().ToArray();
                Check(whole.Length == 1 && a.d.ApplyPoses(whole) == 1, "pose sync: one pose for the whole object before it breaks");

                host.world.ApplyStrain(host.d.Handle, Vector3.zero, 10, 1e9f, false);
                for (int frame = 0; frame < 30; frame++)
                {
                    StepPeer(host);
                    foreach (var c in clients) StepPeer(c);
                    if (frame % 10 == 9) Send();
                }
                for (int frame = 0; frame < 5; frame++)
                {
                    StepPeer(host);
                    foreach (var c in clients) StepPeer(c);
                }
                Send();

                var want = new List<AgesDestructible.PieceSnapshot>();
                var got = new List<AgesDestructible.PieceSnapshot>();
                host.d.ReleasedPieces(want);
                Check(want.Count > 4, $"pose sync: the host broke the cube into {want.Count} pieces");
                for (int i = 0; i < clients.Length; i++)
                {
                    clients[i].d.ReleasedPieces(got);
                    Check(SamePieces(want, got, 1e-3f, out float worst),
                          $"pose sync: client {(char)('A' + i)} has the host's {want.Count} pieces where the host has them (worst {worst:0.#####})");
                }
                var again = host.d.Poses().ToArray();
                Check(a.d.ApplyPoses(again) == again.Length, "pose sync: every host pose names a client body");

                // One more step everywhere: the clients' physics bodies were moved too,
                // so the pieces stay together instead of jumping back.
                StepPeer(host);
                foreach (var c in clients) StepPeer(c);
                host.d.ReleasedPieces(want);
                for (int i = 0; i < clients.Length; i++)
                {
                    clients[i].d.ReleasedPieces(got);
                    Check(SamePieces(want, got, 0.05f, out float worst),
                          $"pose sync: a step later client {(char)('A' + i)} still follows the host (worst {worst:0.####})");
                }
            }
            finally
            {
                TeardownPeer(a);
                TeardownPeer(b);
                TeardownPeer(host);
                foreach (var go in objects) Object.DestroyImmediate(go);
                Free(asset);
            }
        }
    }
}
