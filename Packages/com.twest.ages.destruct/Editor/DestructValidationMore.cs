// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.Physics;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Destruct.Editor
{
    // Checks for material presets, cracks, hit points and loads over time, convex
    // parts of concave leaves, merging frozen debris, piece snapshots, the edit-mode
    // preview and instanced drawing. Part of DestructValidation.Run.
    public static unsafe partial class DestructValidation
    {
        static void More()
        {
            Section("presets-cracks-damage", PresetsCracksDamage);
            Section("convex-parts", ConvexParts);
            Section("merge-snapshot-drawing", MergeSnapshotDrawing);
            Section("preview", Preview);
            Sync();
        }

        static Mesh CubeMesh()
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(cube);
            return mesh;
        }

        static DestructCollectionAsset Built(Mesh mesh, int pieces, DestructMaterialPreset preset)
        {
            var recipe = new FractureRecipe();
            recipe.steps[0].pieces = pieces;
            recipe.steps[0].seed = 3;
            var asset = DestructCollectionBuild.Create(mesh, recipe, null, null, new DestructCookSettings { preset = preset });
            asset.Register();
            return asset;
        }

        static List<AgesDestructEvent> Events(AgesDestructWorld world)
        {
            var all = new List<AgesDestructEvent>();
            var buffer = new AgesDestructEvent[64];
            uint count, remaining;
            do
            {
                fixed (AgesDestructEvent* p = buffer)
                    AgesCore.Check(DestructSystem.Api.events_drain(DestructSystem.Context, world, p, (uint)buffer.Length, &count, &remaining), "events_drain");
                for (int i = 0; i < count; i++) all.Add(buffer[i]);
            } while (remaining > 0 && count > 0);
            return all;
        }

        static void Step(AgesDestructWorld world)
        {
            var step = new AgesDestructStepDesc { size = (uint)sizeof(AgesDestructStepDesc), version = AgesDestructH.AGES_DESTRUCT_STEP_DESC_VERSION, dt = 1f / 50f };
            AgesCore.Check(DestructSystem.Api.step(DestructSystem.Context, world, &step), "step");
            FirstMass(world); // drain ops
        }

        static void Strain(AgesDestructWorld world, AgesDestructObject o, uint node, float strain, bool accumulate)
        {
            var s = new AgesDestructStrain
            {
                @object = o,
                node = node,
                flags = accumulate ? AgesDestructH.AGES_DESTRUCT_STRAIN_ACCUMULATE : 0u,
                strain = strain,
            };
            AgesCore.Check(DestructSystem.Api.strain_apply(DestructSystem.Context, world, &s, 1), "strain_apply");
        }

        static bool Released(AgesDestructWorld world, AgesDestructObject o, int words, uint node) =>
            (Bits(world, o, AgesDestructH.AGES_DESTRUCT_BITS_RELEASED, words)[node / 32] & (1u << (int)(node % 32))) != 0;

        static void PresetsCracksDamage()
        {
            // Preset values reach the cook; explicit values win over the preset's.
            var glassValues = new DestructCookSettings { preset = DestructMaterialPreset.Glass }.Resolved();
            var custom = new DestructCookSettings { preset = DestructMaterialPreset.Glass, density = 1000, crackRatio = 0.5f }.Resolved();
            Check(glassValues.crackRatio > 0 && glassValues.density == 2500 && custom.density == 1000 && custom.crackRatio == 0.5f,
                  "presets: Glass sets cracks and density; values set by hand override the preset");
            foreach (DestructMaterialPreset p in Enum.GetValues(typeof(DestructMaterialPreset)))
            {
                var v = DestructMaterialPresets.For(p);
                bool ok = p == DestructMaterialPreset.Custom ? v.thresholds == null : v.thresholds.Length == 3 && v.thresholds[0] > v.thresholds[2] && v.density > 0;
                Check(ok, $"presets: {p} has thresholds from coarse to fine and a density");
            }

            var mesh = CubeMesh();
            DestructCollectionAsset glass = null, brick = null;
            ref var api = ref DestructSystem.Api;
            var ctx = DestructSystem.Context;
            var worldDesc = new AgesDestructWorldDesc { size = (uint)sizeof(AgesDestructWorldDesc), version = AgesDestructH.AGES_DESTRUCT_WORLD_DESC_VERSION };
            AgesDestructWorld world;
            AgesCore.Check(api.world_create(ctx, &worldDesc, &world), "world_create");
            try
            {
                glass = Built(mesh, 8, DestructMaterialPreset.Glass);
                brick = Built(mesh, 8, DestructMaterialPreset.Brick);
                var g = Create(world, glass, Vector3.one, 0);
                var b = Create(world, brick, Vector3.one, 0);
                FirstMass(world);
                int gw = (glass.nodeCount + 31) / 32, bw = (brick.nodeCount + 31) / 32;

                // Glass: 0.5 of its first threshold (300) cracks node 1 and holds; brick feels nothing.
                Strain(world, g, 1, 150, false);
                Strain(world, b, 1, 150, false);
                Step(world);
                var events = Events(world);
                int cracks = events.Count(e => e.kind == AgesDestructH.AGES_DESTRUCT_EVENT_CRACKED && e.@object.id == g.id && e.node == 1);
                var crackBits = Bits(world, g, AgesDestructH.AGES_DESTRUCT_BITS_CRACKED, gw);
                Check(cracks == 1 && (crackBits[0] & 2u) != 0 && !Released(world, g, gw, 1),
                      $"cracks: glass at half its threshold cracks node 1 and holds ({cracks} event)");
                Check(!events.Any(e => e.@object.id == b.id), "cracks: brick has no crack ratio, nothing happens");

                // 400 breaks glass but not brick (8000).
                Strain(world, g, 2, 400, false);
                Strain(world, b, 2, 400, false);
                Step(world);
                Check(Released(world, g, gw, 2) && !Released(world, b, bw, 2), "presets: 400 N·s breaks glass, not brick");

                // Brick has hit points: three hits of 3000 break node 3 on the third.
                Strain(world, b, 3, 3000, false);
                Step(world);
                Strain(world, b, 3, 3000, false);
                Step(world);
                var damage = new float[brick.nodeCount];
                uint count;
                fixed (float* p = damage) AgesCore.Check(api.object_node_damage(ctx, world, b, p, (uint)damage.Length, &count), "object_node_damage");
                Check(!Released(world, b, bw, 3) && Mathf.Abs(damage[3] - 0.75f) < 1e-3f, $"hit points: two brick hits of 3000 hold, damage {damage[3]:0.###}");
                Strain(world, b, 3, 3000, false);
                Step(world);
                Check(Released(world, b, bw, 3), "hit points: the third hit breaks it");

                // A load over time on glass (no hit points): 50 per second for 10 steps of 0.5 s breaks node 4 (300).
                for (int i = 0; i < 10 && !Released(world, g, gw, 4); i++)
                {
                    Strain(world, g, 4, 50 * 0.5f, true);
                    Step(world);
                }
                fixed (float* p = damage) AgesCore.Check(api.object_node_damage(ctx, world, g, p, (uint)Math.Min(damage.Length, glass.nodeCount), &count), "object_node_damage");
                Check(!Released(world, g, gw, 4), "load: 250 of 300 N·s over time holds");
                Strain(world, g, 4, 60, true);
                Step(world);
                Check(Released(world, g, gw, 4), "load: past 300 N·s in total it breaks");

                // Replication of cracks: RELEASE_CRACK marks the nodes on a replica.
                var copy = Create(world, glass, Vector3.one, AgesDestructH.AGES_DESTRUCT_OBJECT_REPLICA);
                FirstMass(world);
                var nodes = new uint[] { 1, 5 };
                fixed (uint* p = nodes)
                {
                    var crack = new AgesDestructReleaseDesc
                    {
                        size = (uint)sizeof(AgesDestructReleaseDesc),
                        version = AgesDestructH.AGES_DESTRUCT_RELEASE_DESC_VERSION,
                        @object = copy,
                        nodes = new AgesCview { data = p, count = 2, stride = sizeof(uint) },
                        flags = AgesDestructH.AGES_DESTRUCT_RELEASE_CRACK,
                    };
                    AgesCore.Check(api.object_release(ctx, world, &crack), "object_release");
                }
                var copyBits = Bits(world, copy, AgesDestructH.AGES_DESTRUCT_BITS_CRACKED, gw);
                Check(copyBits[0] == ((1u << 1) | (1u << 5)) && Bits(world, copy, AgesDestructH.AGES_DESTRUCT_BITS_RELEASED, gw).All(w => w == 0),
                      "cracks: RELEASE_CRACK cracks exactly the server's nodes on a replica");
            }
            finally
            {
                AgesCore.Check(api.world_destroy(ctx, world), "world_destroy");
                Free(glass);
                Free(brick);
            }
        }

        static void ConvexParts()
        {
            // A U: base 3x1, arms at both ends 2 high.
            var cells = new bool[3, 3, 1];
            for (int x = 0; x < 3; x++) cells[x, 0, 0] = true;
            cells[0, 1, 0] = cells[0, 2, 0] = cells[2, 1, 0] = cells[2, 2, 0] = true;
            var mesh = Voxels(cells, false);
            var recipe = new FractureRecipe { steps = new List<FractureStep>() };
            DestructCollectionAsset asset = null;
            ref var api = ref DestructSystem.Api;
            var ctx = DestructSystem.Context;
            var worldDesc = new AgesDestructWorldDesc { size = (uint)sizeof(AgesDestructWorldDesc), version = AgesDestructH.AGES_DESTRUCT_WORLD_DESC_VERSION };
            AgesDestructWorld world;
            AgesCore.Check(api.world_create(ctx, &worldDesc, &world), "world_create");
            try
            {
                asset = DestructCollectionBuild.Create(mesh, recipe, null);
                asset.Register();
                var nodes = Nodes(asset);
                uint parts = nodes[0].hull_part_count;
                Check(parts >= 2 && asset.partHulls.Length == parts, $"convex parts: the U leaf cooks into {parts} convex parts");
                Check(asset.partHulls.All(p => p.node == 0 && p.blob != null && p.blob.Length > 0) && asset.HullId(0, 1) != asset.HullId(0),
                      "convex parts: each part has its own cooked hull");
                var o = Create(world, asset, Vector3.one, 0);
                var ops = new AgesDestructOp[8];
                uint count, remaining;
                fixed (AgesDestructOp* p = ops) AgesCore.Check(api.ops_drain(ctx, world, p, 8, &count, &remaining), "ops_drain");
                var shapes = new AgesDestructBodyShape[16];
                fixed (AgesDestructBodyShape* p = shapes) AgesCore.Check(api.body_shapes(ctx, world, ops[0].body, p, 16, &count), "body_shapes");
                bool all = count == parts;
                for (int i = 0; i < count; i++)
                    all &= (shapes[i].flags & AgesDestructH.AGES_DESTRUCT_SHAPE_PART_HULL) != 0 &&
                           ((shapes[i].flags >> (int)AgesDestructH.AGES_DESTRUCT_SHAPE_PART_SHIFT) & 0xFF) == i;
                Check(all, $"convex parts: the body collides with one shape per part ({count} shapes)");
                AgesCore.Check(api.object_destroy(ctx, world, o), "object_destroy");
                FirstMass(world);

                // A convex cube: no parts, the same as before.
                var cube = Built(CubeMesh(), 4, DestructMaterialPreset.Custom);
                Check(cube.partHulls.Length == 0 && Nodes(cube).All(n => n.hull_part_count == 0), "convex parts: a cube's pieces have none");
                Free(cube);
            }
            finally
            {
                AgesCore.Check(api.world_destroy(ctx, world), "world_destroy");
                Free(asset);
                Object.DestroyImmediate(mesh);
            }
        }

        static void MergeSnapshotDrawing()
        {
            var objects = new List<GameObject>();
            DestructCollectionAsset asset = null;
            try
            {
                var physGo = new GameObject("Merge physics");
                objects.Add(physGo);
                var phys = physGo.AddComponent<AgesPhysicsWorld>();
                phys.gravityMode = AgesGravity.None;
                phys.autoSimulate = false;
                phys.Build();
                var worldGo = new GameObject("Merge world");
                objects.Add(worldGo);
                var world = worldGo.AddComponent<AgesDestructionWorld>();
                world.physicsWorld = phys;
                world.autoSimulate = false;
                world.maxDebrisBodies = 1;
                world.freezeOverCap = true;
                world.mergeFrozenDebris = true;
                world.Build();

                asset = Built(CubeMesh(), 10, DestructMaterialPreset.Custom);
                asset.material = new Material(Shader.Find("AGES/Destruction/Lit")) { name = "Pieces" };
                var a = new GameObject("A").AddComponent<AgesDestructible>();
                var b = new GameObject("B").AddComponent<AgesDestructible>();
                objects.Add(a.gameObject);
                objects.Add(b.gameObject);
                b.transform.position = new Vector3(5, 0, 0);
                a.collection = b.collection = asset;
                world.Add(a);
                world.Add(b);

                // Instanced: both in one batch, each at its own place.
                var batch = new DestructDrawBatch();
                int n = asset.nodeCount;
                int written = batch.Write(world, asset, new List<AgesDestructible> { a, b });
                var t = batch.Transforms;
                // The last node is a leaf (the root has no body of its own and writes the identity).
                Check(written == 2 && Mathf.Abs(t[n + n - 1].pos.x - t[n - 1].pos.x - 5) < 1e-4f,
                      "instanced drawing: two destructibles of one collection in one buffer, the second at its own place");
                batch.Dispose();
                var lit = Shader.Find("AGES/Destruction/Lit");
                Check(lit != null && !ShaderUtil.ShaderHasError(lit), "instanced drawing: AGES/Destruction/Lit compiles");

                // Break A apart; over the cap of 1 the rest freeze and merge into a shared static body.
                world.ApplyStrain(a.Handle, Vector3.zero, 10, 1e9f, false);
                for (int i = 0; i < 3; i++)
                {
                    phys.Simulate(1f / 50f);
                    world.Simulate(1f / 50f);
                }
                var (merged, groups) = world.MergeStats();
                var stats = world.Stats();
                Check(stats.frozen_bodies > 0 && merged == stats.frozen_bodies && groups == 1,
                      $"merge: {merged} frozen pieces in {groups} shared static body ({stats.frozen_bodies} frozen)");

                var pieces = new List<AgesDestructible.PieceSnapshot>();
                int all = a.ReleasedPieces(pieces);
                int big = a.ReleasedPieces(pieces, 1e6f);
                Check(all > 0 && big == 0, $"snapshot: {all} broken-off pieces with poses, none above 10^6 m³");
                var poses = new AgesTransform[n];
                Check(a.PieceTransforms(poses) == n, "snapshot: piece transforms readable");

                // Destroying the object takes its merged pieces out of the shared body.
                world.Remove(a);
                (merged, groups) = world.MergeStats();
                Check(merged == 0 && groups == 0, $"merge: removing the object empties the shared body ({merged}, {groups})");
                world.Teardown();
                phys.Teardown();
            }
            finally
            {
                foreach (var go in objects) Object.DestroyImmediate(go);
                if (asset != null && asset.material != null) Object.DestroyImmediate(asset.material);
                Free(asset);
            }
        }

        static void Preview()
        {
            DestructCollectionAsset asset = null;
            GameObject go = null;
            try
            {
                asset = Built(CubeMesh(), 8, DestructMaterialPreset.Wood);
                go = new GameObject("Preview");
                go.transform.position = new Vector3(1, 2, 3);
                var d = go.AddComponent<AgesDestructible>();
                d.collection = asset;
                var whole = (AgesTransform[])d.PreviewTransforms().Clone();
                d.previewExplode = 1;
                var apart = d.PreviewTransforms();
                bool same = true, moved = false;
                for (int i = 0; i < asset.nodeCount; i++)
                {
                    same &= (whole[i].pos.ToUnity() - go.transform.position).sqrMagnitude < 1e-8f;
                    moved |= (apart[i].pos.ToUnity() - whole[i].pos.ToUnity()).sqrMagnitude > 1e-4f;
                }
                Check(same && moved, "preview: outside Play mode the pieces sit whole, and Preview Explode pulls them apart");
            }
            finally
            {
                if (go != null) Object.DestroyImmediate(go);
                Free(asset);
            }
        }
    }
}
