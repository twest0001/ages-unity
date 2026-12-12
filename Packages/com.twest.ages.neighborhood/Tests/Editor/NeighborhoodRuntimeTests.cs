// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using Ages.Sockets;
using NUnit.Framework;
using UnityEngine;

namespace Ages.Neighborhood.Tests
{
    public sealed class NeighborhoodRuntimeTests
    {
        GameObject _root;

        [SetUp] public void SetUp() => _root = new GameObject("test root");
        [TearDown] public void TearDown() { if (_root != null) UnityEngine.Object.DestroyImmediate(_root); }

        static HouseSpec Spec(int seed = 5, int floors = 2, int wide = 4, int deep = 3, bool garage = true, RoofShape roof = RoofShape.Gable) =>
            new HouseSpec { seed = seed, floors = floors, baysWide = wide, baysDeep = deep, garage = garage, roof = roof, backDoor = true, windowChance = 0.8f };

        [Test]
        public void LayoutIsDeterministicForASeed()
        {
            var s = new StreetSettings { seed = 99, streets = 2, lotsPerSide = 5 };
            var a = StreetLayout.Plan(s, null);
            var b = StreetLayout.Plan(s, null);
            Assert.AreEqual(a.lots.Count, b.lots.Count);
            for (int i = 0; i < a.lots.Count; i++)
            {
                Assert.AreEqual(a.lots[i].center, b.lots[i].center);
                Assert.AreEqual(a.lots[i].house.seed, b.lots[i].house.seed);
                Assert.AreEqual(a.lots[i].house.baysWide, b.lots[i].house.baysWide);
            }
        }

        [Test]
        public void DifferentSeedsGiveDifferentStreets()
        {
            var a = StreetLayout.Plan(new StreetSettings { seed = 1 }, null);
            var b = StreetLayout.Plan(new StreetSettings { seed = 2 }, null);
            Assert.IsTrue(a.lots.Zip(b.lots, (x, y) => x.house.seed != y.house.seed || x.width != y.width).Any(d => d));
        }

        [Test]
        public void LotsDoNotOverlapAndFaceTheRoad()
        {
            var plan = StreetLayout.Plan(new StreetSettings { seed = 3, streets = 3, lotsPerSide = 6 }, null);
            Assert.AreEqual(3 * 2 * 6, plan.lots.Count);
            var rects = plan.lots.Select(StreetLayout.Footprint).ToList();
            for (int i = 0; i < rects.Count; i++)
                for (int j = i + 1; j < rects.Count; j++)
                {
                    var a = rects[i]; var b = rects[j];
                    bool overlap = a.xMin < b.xMax - 0.001f && b.xMin < a.xMax - 0.001f && a.yMin < b.yMax - 0.001f && b.yMin < a.yMax - 0.001f;
                    Assert.IsFalse(overlap, $"{plan.lots[i].Name} overlaps {plan.lots[j].Name}");
                }
            foreach (var lot in plan.lots)
            {
                var road = plan.roads.First(r => r.street == lot.street);
                var front = lot.Rotation * Vector3.forward;
                var toRoad = new Vector3(0, 0, road.center.z - lot.center.z);
                Assert.Greater(Vector3.Dot(front, toRoad.normalized), 0.99f, lot.Name + " faces the road");
            }
        }

        [Test]
        public void HousesFitTheirLots()
        {
            var kit = HouseKit.Default;
            foreach (var lot in StreetLayout.Plan(new StreetSettings { seed = 11, lotsPerSide = 10 }, kit).lots)
            {
                float w = lot.house.baysWide * kit.moduleWidth, d = lot.house.baysDeep * kit.moduleWidth;
                Assert.LessOrEqual(w + 2f, lot.width + 0.01f, lot.Name);
                Assert.LessOrEqual(d + lot.setback, lot.depth, lot.Name);
            }
        }

        [Test]
        public void PolesAreSpacedAndEveryThirdHasATransformer()
        {
            var s = new StreetSettings { seed = 4, lotsPerSide = 8, poleSpacing = 30, transformerEvery = 3 };
            var poles = StreetLayout.Plan(s, null).poles;
            Assert.GreaterOrEqual(poles.Count, 3);
            Assert.AreEqual(30f, poles[1].position.x - poles[0].position.x, 0.001f);
            Assert.IsTrue(poles[0].transformer);
            Assert.IsFalse(poles[1].transformer);
            Assert.IsFalse(poles[2].transformer);
            if (poles.Count > 3) Assert.IsTrue(poles[3].transformer);
        }

        [Test]
        public void MixIsStableAndSpreads()
        {
            Assert.AreEqual(StreetLayout.Mix(1, 2, 3, 4), StreetLayout.Mix(1, 2, 3, 4));
            Assert.AreNotEqual(StreetLayout.Mix(1, 2, 3, 4), StreetLayout.Mix(1, 2, 3, 5));
            Assert.GreaterOrEqual(StreetLayout.Mix(-5, 0), 0);
        }

        [Test]
        public void HouseBuildsEverySocketType()
        {
            var house = HouseBuilder.Build(Spec(), null, _root.transform);
            var authoring = house.GetComponent<HouseAuthoring>();
            foreach (var type in new[] { HouseSockets.WindowBoard, HouseSockets.RoofTarp, HouseSockets.DoorSandbag, HouseSockets.TieDown, HouseSockets.PumpDrain })
                Assert.Greater(authoring.Sockets(type).Count, 0, type);
            Assert.AreEqual(authoring.WindowCount, authoring.Sockets(HouseSockets.WindowBoard).Count, "one board socket per window");
        }

        [Test]
        public void SandbagSpotsMatchDoors()
        {
            var house = HouseBuilder.Build(Spec(garage: true), null, _root.transform).GetComponent<HouseAuthoring>();
            // Front door, back door (3 spots each) and the garage door (4 spots).
            Assert.AreEqual(3 + 3 + 4, house.Sockets(HouseSockets.DoorSandbag).Count);
            Assert.AreEqual(3, house.DoorCount);
            var noGarage = HouseBuilder.Build(Spec(garage: false), null, _root.transform).GetComponent<HouseAuthoring>();
            Assert.AreEqual(3 + 3, noGarage.Sockets(HouseSockets.DoorSandbag).Count);
        }

        [TestCase(RoofShape.Gable, 8)]
        [TestCase(RoofShape.Shed, 4)]
        [TestCase(RoofShape.Flat, 4)]
        public void TarpAnchorsFollowTheRoofPlanes(RoofShape shape, int expected)
        {
            var house = HouseBuilder.Build(Spec(roof: shape), null, _root.transform).GetComponent<HouseAuthoring>();
            var tarps = house.Sockets(HouseSockets.RoofTarp);
            Assert.AreEqual(expected, tarps.Count);
            foreach (var t in tarps) Assert.Greater(Vector3.Dot(t.Normal, Vector3.up), 0.3f, "roof anchors face upward");
        }

        [Test]
        public void WindowAndDoorSocketsFaceAwayFromTheHouse()
        {
            var house = HouseBuilder.Build(Spec(), null, _root.transform).GetComponent<HouseAuthoring>();
            foreach (var s in house.Sockets(HouseSockets.WindowBoard).Concat(house.Sockets(HouseSockets.DoorSandbag)))
            {
                var outward = new Vector3(s.transform.localPosition.x, 0, s.transform.localPosition.z).normalized;
                Assert.Greater(Vector3.Dot(s.Normal, outward), 0.3f, s.name);
            }
        }

        [Test]
        public void WindowSocketsSitOnTheWallSurface()
        {
            var kit = HouseKit.Default;
            var spec = Spec();
            var house = HouseBuilder.Build(spec, kit, _root.transform).GetComponent<HouseAuthoring>();
            float hw = spec.baysWide * kit.moduleWidth / 2, hd = spec.baysDeep * kit.moduleWidth / 2;
            foreach (var s in house.Sockets(HouseSockets.WindowBoard))
            {
                var p = s.transform.localPosition;
                bool onFrontBack = Mathf.Abs(Mathf.Abs(p.z) - hd) < 0.2f && Mathf.Abs(p.x) < hw;
                bool onSide = Mathf.Abs(Mathf.Abs(p.x) - hw) < 0.2f && Mathf.Abs(p.z) < hd;
                Assert.IsTrue(onFrontBack || onSide, $"{s.name} at {p}");
                Assert.Greater(p.y, kit.windowSill);
            }
        }

        [Test]
        public void SameSpecBuildsTheSameHouse()
        {
            var a = HouseBuilder.Build(Spec(seed: 8), null, _root.transform).GetComponent<HouseAuthoring>();
            var b = HouseBuilder.Build(Spec(seed: 8), null, _root.transform).GetComponent<HouseAuthoring>();
            Assert.AreEqual(a.WindowCount, b.WindowCount);
            Assert.AreEqual(a.Sockets().Select(s => s.transform.localPosition).ToArray(), b.Sockets().Select(s => s.transform.localPosition).ToArray());
        }

        [Test]
        public void RebuildReplacesTheOldPartsWithoutLeakingSockets()
        {
            var house = HouseBuilder.Build(Spec(), null, _root.transform).GetComponent<HouseAuthoring>();
            int before = house.Sockets().Count;
            house.Rebuild();
            house.Rebuild();
            Assert.AreEqual(before, house.Sockets().Count);
            Assert.AreEqual(before, _root.GetComponentsInChildren<InteractionSocket>(true).Length);
        }

        [Test]
        public void MoreFloorsMakeTheHouseTallerAndAddWindows()
        {
            var one = HouseBuilder.Build(Spec(floors: 1), null, _root.transform).GetComponent<HouseAuthoring>();
            var three = HouseBuilder.Build(Spec(floors: 3), null, _root.transform).GetComponent<HouseAuthoring>();
            Assert.Greater(three.Size.y, one.Size.y + 4f);
            Assert.Greater(three.WindowCount, one.WindowCount);
        }

        [Test]
        public void GeneratorBuildsLotsRoadsAndPower()
        {
            var go = new GameObject("gen");
            go.transform.SetParent(_root.transform);
            var gen = go.AddComponent<NeighborhoodGenerator>();
            gen.settings = new StreetSettings { seed = 12, streets = 1, lotsPerSide = 3 };
            Assert.AreEqual(6, gen.Generate());
            Assert.AreEqual(6, go.GetComponentsInChildren<Lot>().Length);
            Assert.AreEqual(6, go.GetComponentsInChildren<HouseAuthoring>().Length);
            Assert.IsNotNull(go.transform.Find("Roads"));
            Assert.IsNotNull(go.transform.Find("Power"));
            var counts = gen.CountSockets();
            foreach (var type in HouseSockets.All) Assert.Greater(counts.TryGetValue(type, out int n) ? n : 0, 0, type);
            Assert.GreaterOrEqual(go.GetComponentsInChildren<LineRenderer>().Length, 3, "power lines");
            gen.Clear();
            Assert.AreEqual(0, go.transform.childCount);
            Assert.AreEqual(0, gen.CountSockets().Count);
        }

        [Test]
        public void GeneratingTwiceGivesTheSameStreet()
        {
            var go = new GameObject("gen");
            go.transform.SetParent(_root.transform);
            var gen = go.AddComponent<NeighborhoodGenerator>();
            gen.settings = new StreetSettings { seed = 33, lotsPerSide = 2 };
            gen.Generate();
            var first = gen.CountSockets();
            var positions = go.GetComponentsInChildren<Lot>().Select(l => l.transform.position).ToArray();
            gen.Generate();
            Assert.AreEqual(first.OrderBy(k => k.Key).ToArray(), gen.CountSockets().OrderBy(k => k.Key).ToArray());
            Assert.AreEqual(positions, go.GetComponentsInChildren<Lot>().Select(l => l.transform.position).ToArray());
        }

        [Test]
        public void LotsAreMarkedForStreamingWhenTheBridgeIsInstalled()
        {
            var unit = Type.GetType("Ages.Stream.StreamUnit, Ages.Stream.Runtime");
            if (unit == null) Assert.Ignore("AGES World Streaming is not in this project.");
            Assert.IsTrue(NeighborhoodHooks.StreamingAvailable);
            var go = new GameObject("gen");
            go.transform.SetParent(_root.transform);
            var gen = go.AddComponent<NeighborhoodGenerator>();
            gen.settings = new StreetSettings { lotsPerSide = 2 };
            gen.Generate();
            Assert.IsTrue(gen.lots.All(l => l.GetComponent(unit) != null), "every lot is a stream unit");
            gen.streamLots = false;
            gen.Generate();
            Assert.IsTrue(gen.lots.All(l => l.GetComponent(unit) == null));
        }

        [Test]
        public void PartsFromAKitAreUsedAndScaledToTheBay()
        {
            var kit = ScriptableObject.CreateInstance<HouseKit>();
            var windowPiece = GameObject.CreatePrimitive(PrimitiveType.Cube);
            windowPiece.name = "KitWindow";
            try
            {
                kit.windowPrefab = windowPiece;
                var house = HouseBuilder.Build(Spec(), kit, _root.transform);
                Assert.Greater(house.GetComponentsInChildren<Transform>().Count(t => t.name.StartsWith("Window ")), 0, "window pieces come from the kit prefab");
            }
            finally { UnityEngine.Object.DestroyImmediate(windowPiece); UnityEngine.Object.DestroyImmediate(kit); }
        }

        [Test]
        public void FittedPiecesFillTheBayWithThePivotAtTheBottom()
        {
            var prefab = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            prefab.transform.localScale = new Vector3(3f, 1f, 5f);
            try
            {
                var ctx = new BuildContext(null);
                var piece = ctx.InstanceFitted(prefab, _root.transform, "piece", new Vector3(10, 0, 0), Quaternion.identity, new Vector3(2f, 2.8f, 0.2f));
                Assert.IsTrue(BuildContext.TryLocalBounds(piece, piece.transform, out var b));
                Assert.AreEqual(2f, b.size.x, 0.01f);
                Assert.AreEqual(2.8f, b.size.y, 0.01f);
                Assert.AreEqual(0.2f, b.size.z, 0.01f);
                Assert.AreEqual(0f, b.min.y, 0.01f);
                Assert.AreEqual(0f, b.center.x, 0.01f);
                Assert.AreEqual(0f, b.center.z, 0.01f);
                Assert.AreEqual(new Vector3(10, 0, 0), piece.transform.localPosition);
            }
            finally { UnityEngine.Object.DestroyImmediate(prefab); }
        }

        [Test]
        public void RoofMeshesAreClosedEnoughToHaveNormalsAndBounds()
        {
            foreach (var shape in new[] { RoofShape.Gable, RoofShape.Shed })
            {
                var m = RoofMesh.Build(shape, 8f, 6f, 28f, 0.5f);
                Assert.IsNotNull(m);
                Assert.Greater(m.vertexCount, 10);
                Assert.AreEqual(m.vertexCount, m.normals.Length);
                Assert.Greater(m.bounds.size.y, 1f);
                Assert.AreEqual(9f, m.bounds.size.x, 0.01f);
                // Every triangle's winding agrees with its stored normal.
                var v = m.vertices; var n = m.normals; var t = m.triangles;
                for (int i = 0; i < t.Length; i += 3)
                    Assert.Greater(Vector3.Dot(Vector3.Cross(v[t[i + 1]] - v[t[i]], v[t[i + 2]] - v[t[i]]), n[t[i]]), 0f);
            }
            Assert.IsNull(RoofMesh.Build(RoofShape.Flat, 8f, 6f, 28f, 0.5f));
        }
    }
}
