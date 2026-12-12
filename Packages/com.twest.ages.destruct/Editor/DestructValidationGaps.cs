// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.Physics;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Destruct.Editor
{
    // Checks for concave and compound sources, runtime building, object scale,
    // replication (forced release and node bitmasks), the debris budget and the
    // two-way PhysX coupling. Part of DestructValidation.Run.
    public static unsafe partial class DestructValidation
    {
        static void Gaps()
        {
            Section("concave", Concave);
            Section("compound", Compound);
            Section("scale-replication-budget", Replication);
            Section("physx-two-way", TwoWay);
            More();
        }

        static void Section(string name, Action body)
        {
            try { body(); }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check(false, name + ": no exception");
            }
        }

        // A closed surface around filled unit cells, faces wound like Unity's own meshes.
        static Mesh Voxels(bool[,,] cells, bool materialPerAxis)
        {
            int nx = cells.GetLength(0), ny = cells.GetLength(1), nz = cells.GetLength(2);
            bool At(int x, int y, int z) => x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz && cells[x, y, z];
            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var tris = new[] { new List<int>(), new List<int>(), new List<int>() };
            void Quad(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 n, int material)
            {
                int i = positions.Count;
                positions.AddRange(new[] { a, b, c, d });
                normals.AddRange(new[] { n, n, n, n });
                tris[materialPerAxis ? material : 0].AddRange(new[] { i, i + 1, i + 2, i, i + 2, i + 3 });
            }
            for (int z = 0; z < nz; z++)
            for (int y = 0; y < ny; y++)
            for (int x = 0; x < nx; x++)
            {
                if (!cells[x, y, z]) continue;
                float X = x, Y = y, Z = z;
                if (!At(x + 1, y, z)) Quad(new Vector3(X + 1, Y, Z), new Vector3(X + 1, Y + 1, Z), new Vector3(X + 1, Y + 1, Z + 1), new Vector3(X + 1, Y, Z + 1), Vector3.right, 0);
                if (!At(x - 1, y, z)) Quad(new Vector3(X, Y, Z), new Vector3(X, Y, Z + 1), new Vector3(X, Y + 1, Z + 1), new Vector3(X, Y + 1, Z), Vector3.left, 0);
                if (!At(x, y + 1, z)) Quad(new Vector3(X, Y + 1, Z), new Vector3(X, Y + 1, Z + 1), new Vector3(X + 1, Y + 1, Z + 1), new Vector3(X + 1, Y + 1, Z), Vector3.up, 1);
                if (!At(x, y - 1, z)) Quad(new Vector3(X, Y, Z), new Vector3(X + 1, Y, Z), new Vector3(X + 1, Y, Z + 1), new Vector3(X, Y, Z + 1), Vector3.down, 1);
                if (!At(x, y, z + 1)) Quad(new Vector3(X, Y, Z + 1), new Vector3(X + 1, Y, Z + 1), new Vector3(X + 1, Y + 1, Z + 1), new Vector3(X, Y + 1, Z + 1), Vector3.forward, 2);
                if (!At(x, y, z - 1)) Quad(new Vector3(X, Y, Z), new Vector3(X, Y + 1, Z), new Vector3(X + 1, Y + 1, Z), new Vector3(X + 1, Y, Z), Vector3.back, 2);
            }
            var mesh = new Mesh { name = "Voxels" };
            mesh.SetVertices(positions);
            mesh.SetNormals(normals);
            mesh.SetUVs(0, positions.Select(p => new Vector2(p.x, p.z)).ToList());
            int count = materialPerAxis ? 3 : 1;
            mesh.subMeshCount = count;
            for (int s = 0; s < count; s++) mesh.SetTriangles(tris[s], s);
            mesh.RecalculateBounds();
            return mesh;
        }

        static AgesDestructNode[] Nodes(DestructCollectionAsset asset)
        {
            asset.Register();
            var nodes = new AgesDestructNode[asset.nodeCount];
            uint found = 0;
            fixed (AgesDestructNode* n = nodes)
                AgesCore.Check(DestructSystem.Api.asset_nodes(DestructSystem.Context, asset.AssetId, n, (uint)nodes.Length, &found), "asset_nodes");
            return nodes;
        }

        static void Free(DestructCollectionAsset asset)
        {
            if (asset == null) return;
            if (asset.renderMesh != null) Object.DestroyImmediate(asset.renderMesh);
            Object.DestroyImmediate(asset);
        }

        static void Concave()
        {
            // A 4x4x4 block with a closed 2x2x2 cavity, three materials: the shape
            // that used to fail with "is concave".
            var cells = new bool[4, 4, 4];
            for (int x = 0; x < 4; x++)
            for (int y = 0; y < 4; y++)
            for (int z = 0; z < 4; z++)
                cells[x, y, z] = !(x is >= 1 and <= 2 && y is >= 1 and <= 2 && z is >= 1 and <= 2);
            var mesh = Voxels(cells, true);
            var interior = new Material(Shader.Find("Hidden/InternalErrorShader")) { name = "Interior" };
            var outer = new Material(interior) { name = "Outer" };
            var recipe = new FractureRecipe();
            recipe.steps[0].pieces = 16;
            recipe.steps[0].seed = 7;
            DestructCollectionAsset asset = null, again = null;
            try
            {
                asset = DestructCollectionBuild.Create(mesh, recipe, outer, interior);
                Check(asset.IsBuilt && asset.nodeCount > 8, $"concave: hollow block fractured at runtime, {asset.nodeCount} nodes");
                var nodes = Nodes(asset);
                Check((nodes[0].flags & AgesDestructH.AGES_DESTRUCT_NODE_CONCAVE) != 0, "concave: root marked concave");
                Check(asset.interiorMaterialId == 3, $"concave: cut faces get material id 3 after 3 source submeshes ({asset.interiorMaterialId})");
                var ids = asset.submeshMaterials ?? Array.Empty<int>();
                Check(ids.Contains(0) && ids.Contains(1) && ids.Contains(2) && ids.Contains(3),
                      $"concave: every source material and the interior kept ({string.Join(",", ids)})");
                int interiorSubmesh = Array.IndexOf(ids, 3);
                Check(interiorSubmesh >= 0 && asset.MaterialForSubmesh(interiorSubmesh) == interior, "concave: cut faces drawn with the interior material");
                again = DestructCollectionBuild.Create(mesh, recipe, outer, interior);
                Check(asset.cooked.SequenceEqual(again.cooked), "concave: same mesh and recipe, same bytes");
            }
            finally
            {
                Free(asset);
                Free(again);
                Object.DestroyImmediate(mesh);
                Object.DestroyImmediate(outer);
                Object.DestroyImmediate(interior);
            }
        }

        static void Compound()
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var cubeMesh = cube.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(cube);
            var asset = ScriptableObject.CreateInstance<DestructCollectionAsset>();
            asset.name = "Compound";
            asset.sourceMesh = cubeMesh;
            asset.parts.Add(new DestructSourcePart { mesh = cubeMesh, position = new Vector3(0, 1.5f, 0), scale = new Vector3(0.5f, 2, 0.5f) });
            asset.recipe.steps[0].pieces = 6;
            try
            {
                DestructCollectionBuild.Rebuild(asset);
                var nodes = Nodes(asset);
                int parts = nodes.Count(n => n.parent == 0);
                Check((nodes[0].flags & AgesDestructH.AGES_DESTRUCT_NODE_CONCAVE) != 0 && parts == 2,
                      $"compound: cube and a part give a compound root with {parts} parts");
                Check(asset.nodeCount > 6, $"compound: both parts fractured, {asset.nodeCount} nodes");
            }
            finally
            {
                Free(asset);
            }
        }

        static AgesDestructObject Create(AgesDestructWorld world, DestructCollectionAsset asset, Vector3 scale, uint flags)
        {
            var pose = DestructConvert.Pose(Vector3.zero, Quaternion.identity);
            pose.scale = scale.ToAges();
            var desc = new AgesDestructObjectDesc
            {
                size = (uint)sizeof(AgesDestructObjectDesc),
                version = AgesDestructH.AGES_DESTRUCT_OBJECT_DESC_VERSION,
                asset_id = asset.AssetId,
                transform = pose,
                flags = flags,
                damage_scale = 1,
            };
            AgesDestructObject created;
            AgesCore.Check(DestructSystem.Api.object_create(DestructSystem.Context, world, &desc, &created), "object_create");
            return created;
        }

        static float FirstMass(AgesDestructWorld world)
        {
            var ops = new AgesDestructOp[256];
            uint count, remaining;
            float mass = -1;
            do
            {
                fixed (AgesDestructOp* p = ops)
                    AgesCore.Check(DestructSystem.Api.ops_drain(DestructSystem.Context, world, p, (uint)ops.Length, &count, &remaining), "ops_drain");
                for (int i = 0; i < count; i++)
                    if (ops[i].kind == AgesDestructH.AGES_DESTRUCT_OP_BODY_CREATE && mass < 0) mass = ops[i].mass;
            } while (remaining > 0 && count > 0);
            return mass;
        }

        static uint[] Bits(AgesDestructWorld world, AgesDestructObject o, int kind, int words)
        {
            var bits = new uint[words];
            uint count = 0;
            fixed (uint* p = bits)
                AgesCore.Check(DestructSystem.Api.object_node_bits(DestructSystem.Context, world, o, kind, p, (uint)words, &count), "object_node_bits");
            return bits;
        }

        static void Replication()
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var cubeMesh = cube.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(cube);
            var recipe = new FractureRecipe();
            recipe.steps[0].pieces = 12;
            var asset = DestructCollectionBuild.Create(cubeMesh, recipe, null);
            asset.Register();
            ref var api = ref DestructSystem.Api;
            var ctx = DestructSystem.Context;
            var worldDesc = new AgesDestructWorldDesc { size = (uint)sizeof(AgesDestructWorldDesc), version = AgesDestructH.AGES_DESTRUCT_WORLD_DESC_VERSION };
            AgesDestructWorld server, client;
            AgesCore.Check(api.world_create(ctx, &worldDesc, &server), "world_create");
            AgesCore.Check(api.world_create(ctx, &worldDesc, &client), "world_create");
            try
            {
                // Scale: twice the size in each axis is eight times the mass.
                var small = Create(server, asset, Vector3.one, 0);
                float m1 = FirstMass(server);
                AgesCore.Check(api.object_destroy(ctx, server, small), "object_destroy");
                FirstMass(server);
                var big = Create(server, asset, Vector3.one * 2, 0);
                float m2 = FirstMass(server);
                Check(m1 > 0 && Mathf.Abs(m2 / m1 - 8) < 0.01f, $"scale: object at scale 2 has 8x the mass ({m1:0.###} -> {m2:0.###} kg)");

                // Server breaks by strain; the client copy (replica) applies the bitmask.
                var copy = Create(client, asset, Vector3.one * 2, AgesDestructH.AGES_DESTRUCT_OBJECT_REPLICA);
                FirstMass(client);
                var strain = new AgesDestructStrain
                {
                    node = AgesDestructH.AGES_DESTRUCT_INDEX_NONE,
                    position = new Vector3(0.5f, 0.5f, 0.5f).ToAges(),
                    radius = 0.8f,
                    strain = 1e9f,
                };
                AgesCore.Check(api.strain_apply(ctx, server, &strain, 1), "strain_apply");
                AgesCore.Check(api.strain_apply(ctx, client, &strain, 1), "strain_apply");
                var step = new AgesDestructStepDesc { size = (uint)sizeof(AgesDestructStepDesc), version = AgesDestructH.AGES_DESTRUCT_STEP_DESC_VERSION, dt = 1f / 50f };
                AgesCore.Check(api.step(ctx, server, &step), "step");
                AgesCore.Check(api.step(ctx, client, &step), "step");
                int words = (asset.nodeCount + 31) / 32;
                var serverBits = Bits(server, big, AgesDestructH.AGES_DESTRUCT_BITS_RELEASED, words);
                var before = Bits(client, copy, AgesDestructH.AGES_DESTRUCT_BITS_RELEASED, words);
                Check(serverBits.Any(w => w != 0) && before.All(w => w == 0), "replication: server breaks, replica ignores strain");
                var nodes = new List<uint>();
                for (int n = 0; n < asset.nodeCount; n++)
                    if ((serverBits[n / 32] & (1u << (n % 32))) != 0) nodes.Add((uint)n);
                var arr = nodes.ToArray();
                fixed (uint* p = arr)
                {
                    var release = new AgesDestructReleaseDesc
                    {
                        size = (uint)sizeof(AgesDestructReleaseDesc),
                        version = AgesDestructH.AGES_DESTRUCT_RELEASE_DESC_VERSION,
                        @object = copy,
                        nodes = new AgesCview { data = p, count = (ulong)arr.Length, stride = sizeof(uint) },
                    };
                    AgesCore.Check(api.object_release(ctx, client, &release), "object_release");
                }
                var after = Bits(client, copy, AgesDestructH.AGES_DESTRUCT_BITS_RELEASED, words);
                Check(after.SequenceEqual(serverBits), $"replication: client bitmask equals the server's after object_release ({nodes.Count} nodes)");

                // Budget: at most 2 broken-off bodies stay dynamic.
                var budget = new AgesDestructBudgetDesc
                {
                    size = (uint)sizeof(AgesDestructBudgetDesc),
                    version = AgesDestructH.AGES_DESTRUCT_BUDGET_DESC_VERSION,
                    max_dynamic_bodies = 2,
                    flags = AgesDestructH.AGES_DESTRUCT_BUDGET_FREEZE_OVER_CAP,
                };
                AgesCore.Check(api.world_set_budget(ctx, server, &budget), "world_set_budget");
                AgesCore.Check(api.step(ctx, server, &step), "step");
                var stats = new AgesDestructWorldStats { size = (uint)sizeof(AgesDestructWorldStats), version = AgesDestructH.AGES_DESTRUCT_WORLD_STATS_VERSION };
                AgesCore.Check(api.world_stats(ctx, server, &stats), "world_stats");
                Check(stats.frozen_bodies > 0 && stats.dynamic_bodies <= 2 + 1,
                      $"budget: cap 2 freezes the rest ({stats.dynamic_bodies} dynamic, {stats.frozen_bodies} frozen of {stats.bodies})");
            }
            finally
            {
                AgesCore.Check(api.world_destroy(ctx, server), "world_destroy");
                AgesCore.Check(api.world_destroy(ctx, client), "world_destroy");
                Free(asset);
            }
        }

        // A PhysX box at 5 m/s meets a resting AGES box of the same mass: the AGES box
        // moves off and the PhysX box slows, about half each.
        static void TwoWay()
        {
            var oldMode = UnityEngine.Physics.simulationMode;
            var objects = new List<GameObject>();
            try
            {
                UnityEngine.Physics.simulationMode = SimulationMode.Script;
                var worldGo = new GameObject("Two-way world");
                objects.Add(worldGo);
                var world = worldGo.AddComponent<AgesPhysicsWorld>();
                world.gravityMode = AgesGravity.None;
                world.Build();
                var prop = GameObject.CreatePrimitive(PrimitiveType.Cube);
                objects.Add(prop);
                prop.transform.position = Vector3.zero;
                var rb = prop.AddComponent<Rigidbody>();
                rb.useGravity = false;
                rb.mass = 1;
                rb.linearDamping = 0;
                rb.linearVelocity = new Vector3(5, 0, 0);
                var mirror = worldGo.AddComponent<AgesPhysXMirror>();
                mirror.Mirror();

                var shape = new AgesPhysShapeDesc
                {
                    local = DestructConvert.Pose(Vector3.zero, Quaternion.identity),
                    geom = AgesPhysH.AGES_PHYS_GEOM_BOX,
                    flags = AgesPhysH.AGES_PHYS_SHAPE_SIM | AgesPhysH.AGES_PHYS_SHAPE_QUERY | AgesPhysH.AGES_PHYS_SHAPE_NOTIFY,
                    p0 = new Vector3(0.5f, 0.5f, 0.5f).ToAges(),
                    filter = AgesCollisionSettings.BuiltIn(true).ToNative(),
                };
                var desc = new AgesPhysBodyDesc
                {
                    size = (uint)sizeof(AgesPhysBodyDesc),
                    version = AgesPhysH.AGES_PHYS_BODY_DESC_VERSION,
                    type = AgesPhysH.AGES_PHYS_BODY_DYNAMIC,
                    flags = AgesPhysH.AGES_PHYS_BODY_EXPLICIT_MASS | AgesPhysH.AGES_PHYS_BODY_NO_GRAVITY,
                    transform = DestructConvert.Pose(new Vector3(1.6f, 0, 0), Quaternion.identity),
                    mass = 1,
                    shape_count = 1,
                    shapes = &shape,
                };
                AgesPhysBody debris;
                AgesCore.Check(PhysSystem.Api.bodies_create(PhysSystem.Context, world.Handle, &desc, 1, &debris), "bodies_create");

                const float dt = 1f / 60f;
                for (int i = 0; i < 60; i++)
                {
                    world.Simulate(dt);
                    UnityEngine.Physics.Simulate(dt);
                }
                AgesPhysBodyState state;
                AgesCore.Check(PhysSystem.Api.bodies_get_state(PhysSystem.Context, world.Handle, &debris, 1, &state), "bodies_get_state");
                float debrisSpeed = state.linear_velocity.x;
                float propSpeed = rb.linearVelocity.x;
                Check(debrisSpeed > 1f, $"two-way: PhysX body pushes AGES debris ({debrisSpeed:0.00} m/s)");
                Check(propSpeed < 4.5f, $"two-way: AGES debris pushes the PhysX body back ({propSpeed:0.00} m/s from 5)");
                float momentum = debrisSpeed + propSpeed;
                Check(momentum > 3.5f && momentum < 6f, $"two-way: momentum about kept ({momentum:0.00} of 5 kg·m/s)");
            }
            finally
            {
                foreach (var go in objects) Object.DestroyImmediate(go);
                UnityEngine.Physics.simulationMode = oldMode;
            }
        }
    }
}
