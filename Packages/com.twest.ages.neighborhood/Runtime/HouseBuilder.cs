// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Sockets;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>What a build produced, for the caller.</summary>
    public struct HouseBuilt
    {
        public float frontDoorX;
        public Vector3 size;
        public int windows, doors;
    }

    /// <summary>
    /// Builds a house from a spec: walls bay by bay (wall, window, door, garage), floors, a roof and a foundation, then the
    /// attach sockets. House space: origin at the ground in the middle of the footprint, +Z is the front, +X is right.
    /// </summary>
    public static class HouseBuilder
    {
        enum Bay { Wall, Window, Door, Garage, GarageTail }

        const string SandbagTag = "sandbag", BoardTag = "board", TarpTag = "tarp", StrapTag = "strap", PumpTag = "pump";

        /// <summary>Creates a house under the parent and returns it (a new object with a <see cref="HouseAuthoring"/>).</summary>
        public static GameObject Build(HouseSpec spec, HouseKit kit, Transform parent, string name = "House")
        {
            var go = new GameObject(name);
            go.transform.SetParent(parent, false);
            var authoring = go.AddComponent<HouseAuthoring>();
            authoring.spec = spec;
            authoring.kit = kit;
            var built = BuildInto(authoring, new BuildContext(kit));
            authoring.Record(built.frontDoorX, built.size, built.windows, built.doors);
            return go;
        }

        /// <summary>Builds into an existing house object (its children must be empty).</summary>
        public static HouseBuilt BuildInto(HouseAuthoring house, BuildContext ctx)
        {
            HouseSockets.Register();
            var spec = house.spec;
            var kit = ctx.kit;
            var rng = new System.Random(spec.seed);
            var root = house.transform;
            float module = kit.moduleWidth, H = kit.floorHeight, t = kit.wallThickness;
            float W = spec.baysWide * module, D = spec.baysDeep * module;
            int floors = Mathf.Clamp(spec.floors, 1, 3);

            var wallColor = HouseKit.Pick(kit.wallColors, rng.Next());
            var roofColor = HouseKit.Pick(kit.roofColors, rng.Next());
            var doorColor = HouseKit.Pick(kit.doorColors, rng.Next());

            var walls = new GameObject("Walls").transform; walls.SetParent(root, false);
            var sockets = new GameObject("Sockets").transform; sockets.SetParent(root, false);
            var built = new HouseBuilt { size = new Vector3(W, floors * H + RoofMesh.Rise(spec.roof, D, kit.roofPitch, kit.roofOverhang), D) };

            // Foundation and floors.
            ctx.Box(root, "Foundation", new Vector3(0, -0.15f, 0), new Vector3(W + 0.3f, 0.3f, D + 0.3f), kit.sidewalkColor);
            for (int f = 1; f < floors; f++) ctx.Box(root, "Floor " + (f + 1), new Vector3(0, f * H - 0.1f, 0), new Vector3(W - 2 * t, 0.2f, D - 2 * t), wallColor);

            // Which bay is what, per side.
            var kinds = PlanBays(spec, rng, floors);

            // Walls: side 0 front (+Z), 1 back (-Z), 2 right (+X), 3 left (-X).
            for (int side = 0; side < 4; side++)
            {
                bool frontBack = side < 2;
                int bays = frontBack ? spec.baysWide : spec.baysDeep;
                float length = frontBack ? W : D - 2 * t;
                float bw = length / bays;
                Vector3 normal = side == 0 ? Vector3.forward : side == 1 ? Vector3.back : side == 2 ? Vector3.right : Vector3.left;
                Vector3 origin = side == 0 ? new Vector3(0, 0, D / 2 - t / 2) : side == 1 ? new Vector3(0, 0, -D / 2 + t / 2)
                    : side == 2 ? new Vector3(W / 2 - t / 2, 0, 0) : new Vector3(-W / 2 + t / 2, 0, 0);
                var rot = Quaternion.LookRotation(normal, Vector3.up);
                var wallRoot = new GameObject(new[] { "Front", "Back", "Right", "Left" }[side]).transform;
                wallRoot.SetParent(walls, false);
                wallRoot.localPosition = origin;
                wallRoot.localRotation = rot;

                for (int f = 0; f < floors; f++)
                {
                    for (int i = 0; i < bays; i++)
                    {
                        var kind = kinds[side][f, i];
                        if (kind == Bay.GarageTail) continue;
                        float x = -length / 2 + bw * (i + 0.5f);
                        float width = bw;
                        if (kind == Bay.Garage) { width = bw * 2; x += bw * 0.5f; }
                        var frame = new Frame(origin, rot);
                        PlacePiece(ctx, wallRoot, kind, new Vector3(x, f * H, 0), width, f, doorColor, wallColor, sockets, frame, normal, ref built);
                        if (kind == Bay.Door && side == 0 && f == 0) built.frontDoorX = origin.x + x;
                    }
                }
            }

            // Roof.
            float roofBase = floors * H;
            var roofRoot = new GameObject("Roof").transform;
            roofRoot.SetParent(root, false);
            roofRoot.localPosition = new Vector3(0, roofBase, 0);
            if (spec.roof == RoofShape.Flat)
            {
                ctx.Box(roofRoot, "Slab", new Vector3(0, 0.125f, 0), new Vector3(W + 2 * kit.roofOverhang, 0.25f, D + 2 * kit.roofOverhang), roofColor);
            }
            else
            {
                var mesh = RoofMesh.Build(spec.roof, W, D, kit.roofPitch, kit.roofOverhang);
                var rgo = new GameObject("Roof Mesh");
                rgo.transform.SetParent(roofRoot, false);
                rgo.AddComponent<MeshFilter>().sharedMesh = mesh;
                rgo.AddComponent<MeshRenderer>().sharedMaterial = ctx.Material(roofColor, 0.1f);
                rgo.AddComponent<MeshCollider>().sharedMesh = mesh;
            }

            // Tarp anchors on every roof plane.
            int plane = 0;
            foreach (var p in RoofMesh.Planes(spec.roof, W, D, kit.roofPitch, kit.roofOverhang))
            {
                plane++;
                for (int c = 0; c < p.corners.Length; c++)
                    HouseSockets.Add(sockets, $"roof.tarp {plane}.{c + 1}", HouseSockets.RoofTarp, roofBase * Vector3.up + p.corners[c], p.normal, new Vector2(0.3f, 0.3f), TarpTag);
            }

            // Tie-downs: the four ground corners, and the roof ends.
            int tie = 0;
            foreach (var sx in new[] { -1f, 1f })
                foreach (var sz in new[] { -1f, 1f })
                    HouseSockets.Add(sockets, "tiedown ground " + (++tie), HouseSockets.TieDown, new Vector3(sx * (W / 2 + 0.25f), 0.1f, sz * (D / 2 + 0.25f)), new Vector3(sx, 0.3f, sz), new Vector2(0.2f, 0.2f), StrapTag);
            float ridge = RoofMesh.Rise(spec.roof, D, kit.roofPitch, kit.roofOverhang);
            foreach (var sx in new[] { -1f, 1f })
            {
                Vector3 at = spec.roof == RoofShape.Gable ? new Vector3(sx * (W / 2 + kit.roofOverhang - 0.1f), roofBase + ridge, 0)
                    : new Vector3(sx * (W / 2 + kit.roofOverhang - 0.1f), roofBase + (spec.roof == RoofShape.Shed ? ridge : 0.25f), -(D / 2));
                HouseSockets.Add(sockets, "tiedown roof " + (sx < 0 ? "left" : "right"), HouseSockets.TieDown, at, new Vector3(sx, 0.5f, 0), new Vector2(0.2f, 0.2f), StrapTag);
            }

            // A pump drain in the low back corner of the yard.
            HouseSockets.Add(sockets, "pump.drain back", HouseSockets.PumpDrain, new Vector3(-W / 2 - 1f, 0.02f, -D / 2 - 1f), Vector3.up, new Vector2(0.6f, 0.6f), PumpTag);

            return built;
        }

        // ---- bays -------------------------------------------------------------

        static Bay[][,] PlanBays(HouseSpec spec, System.Random rng, int floors)
        {
            var kinds = new Bay[4][,];
            for (int side = 0; side < 4; side++)
            {
                int bays = side < 2 ? spec.baysWide : spec.baysDeep;
                var k = new Bay[floors, bays];
                for (int f = 0; f < floors; f++)
                    for (int i = 0; i < bays; i++)
                    {
                        double chance = f == 0 ? spec.windowChance : Math.Max(spec.windowChance, 0.85f);
                        k[f, i] = rng.NextDouble() < chance ? Bay.Window : Bay.Wall;
                    }
                // Every side shows at least one window.
                bool any = false;
                for (int f = 0; f < floors && !any; f++) for (int i = 0; i < bays; i++) if (k[f, i] == Bay.Window) { any = true; break; }
                if (!any) k[floors - 1, bays / 2] = Bay.Window;
                kinds[side] = k;
            }
            // Front: garage on the left, the door beside it, else a door at a random bay.
            var front = kinds[0];
            int doorBay;
            if (spec.garage && spec.baysWide >= 4)
            {
                front[0, 0] = Bay.Garage; front[0, 1] = Bay.GarageTail;
                doorBay = Mathf.Clamp(2 + rng.Next(0, Math.Max(1, spec.baysWide - 2)), 2, spec.baysWide - 1);
            }
            else doorBay = rng.Next(0, spec.baysWide);
            front[0, doorBay] = Bay.Door;
            if (spec.backDoor) kinds[1][0, rng.Next(0, spec.baysWide)] = Bay.Door;
            return kinds;
        }

        struct Frame
        {
            public Vector3 origin; public Quaternion rot;
            public Frame(Vector3 o, Quaternion r) { origin = o; rot = r; }
            public Vector3 P(Vector3 local) => origin + rot * local;
            public Vector3 D(Vector3 dir) => rot * dir;
        }

        static void PlacePiece(BuildContext ctx, Transform wallRoot, Bay kind, Vector3 basePos, float bw, int floor, Color doorColor, Color wallColor,
            Transform sockets, Frame frame, Vector3 normal, ref HouseBuilt built)
        {
            var kit = ctx.kit;
            float H = kit.floorHeight, t = kit.wallThickness;
            string label = kind.ToString() + " " + floor;
            GameObject prefab = kind == Bay.Window ? kit.windowPrefab : kind == Bay.Door ? kit.doorPrefab : kind == Bay.Garage ? kit.garagePrefab : kit.wallPrefab;
            if (prefab != null)
            {
                if (kit.fitPieces) ctx.InstanceFitted(prefab, wallRoot, label, basePos, Quaternion.identity, new Vector3(bw, H, t));
                else
                {
                    float sx = bw / (kit.moduleWidth * (kind == Bay.Garage ? 2f : 1f));
                    ctx.Instance(prefab, wallRoot, label, basePos, Quaternion.identity, new Vector3(sx, 1f, 1f));
                }
            }
            else
            {
                ctx.Box(wallRoot, label, basePos + new Vector3(0, H / 2, 0), new Vector3(bw, H, t), wallColor);
                if (kind == Bay.Window)
                {
                    float ww = bw * kit.windowWidthRatio;
                    ctx.Box(wallRoot, "Window trim", basePos + new Vector3(0, kit.windowSill + kit.windowHeight / 2, 0.005f), new Vector3(ww + 0.12f, kit.windowHeight + 0.12f, t + 0.02f), kit.trimColor, false);
                    ctx.Box(wallRoot, "Window glass", basePos + new Vector3(0, kit.windowSill + kit.windowHeight / 2, 0.01f), new Vector3(ww, kit.windowHeight, t + 0.04f), kit.glassColor, false);
                }
                else if (kind == Bay.Door)
                {
                    ctx.Box(wallRoot, "Door", basePos + new Vector3(0, kit.doorHeight / 2, 0.01f), new Vector3(kit.doorWidth, kit.doorHeight, t + 0.06f), doorColor, false);
                }
                else if (kind == Bay.Garage)
                {
                    ctx.Box(wallRoot, "Garage door", basePos + new Vector3(0, 1.1f, 0.01f), new Vector3(bw * 0.88f, 2.2f, t + 0.04f), kit.garageColor, false);
                }
            }

            // Sockets of the piece.
            if (kind == Bay.Window)
            {
                float ww = bw * kit.windowWidthRatio;
                var at = basePos + new Vector3(0, kit.windowSill + kit.windowHeight / 2, t / 2 + 0.06f);
                HouseSockets.Add(sockets, $"window.board {floor + 1}", HouseSockets.WindowBoard, frame.P(at), frame.D(Vector3.forward), new Vector2(ww, kit.windowHeight), BoardTag);
                built.windows++;
            }
            else if (kind == Bay.Door || kind == Bay.Garage)
            {
                built.doors++;
                int spots = kind == Bay.Garage ? 4 : 3;
                float spacing = kind == Bay.Garage ? bw * 0.8f / (spots - 1) * 1f : 0.75f;
                for (int s = 0; s < spots; s++)
                {
                    float dx = (s - (spots - 1) * 0.5f) * (kind == Bay.Garage ? spacing : 0.75f);
                    var at = new Vector3(basePos.x + dx, 0.08f, t / 2 + 0.55f);
                    HouseSockets.Add(sockets, $"door.sandbag {built.doors}.{s + 1}", HouseSockets.DoorSandbag, frame.P(at), frame.D(Vector3.forward), new Vector2(0.5f, 0.3f), SandbagTag);
                }
            }
        }
    }
}
