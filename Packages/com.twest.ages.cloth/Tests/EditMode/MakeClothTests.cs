// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.Cloth.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Cloth.Tests
{
    /// <summary>Make Cloth on generated quads: welding, pinning, presets, revert and undo.</summary>
    public sealed class MakeClothTests
    {
        readonly List<GameObject> _objects = new List<GameObject>();
        readonly List<string> _assets = new List<string>();

        [TearDown]
        public void TearDown()
        {
            foreach (var go in _objects)
                if (go) Object.DestroyImmediate(go);
            _objects.Clear();
            foreach (var path in _assets) AssetDatabase.DeleteAsset(path);
            _assets.Clear();
        }

        /// <summary>A vertical grid in the XY plane. splitSeam duplicates the vertices of one column (a hard edge).</summary>
        static Mesh Grid(int nx, int ny, float width, float height, bool splitSeam)
        {
            var vertices = new List<Vector3>();
            var uvs = new List<Vector2>();
            var triangles = new List<int>();
            int columns = nx + 1;
            for (int y = 0; y <= ny; y++)
                for (int x = 0; x <= nx; x++)
                {
                    vertices.Add(new Vector3(x / (float)nx * width - width * 0.5f, -y / (float)ny * height, 0));
                    uvs.Add(new Vector2(x / (float)nx, 1 - y / (float)ny));
                }
            for (int y = 0; y < ny; y++)
                for (int x = 0; x < nx; x++)
                {
                    int a = y * columns + x, b = a + 1, c = a + columns, d = c + 1;
                    triangles.AddRange(new[] { a, b, c, b, d, c });
                }
            if (splitSeam)
            {
                // Right half uses its own copy of the middle column.
                int mid = nx / 2;
                var copy = new Dictionary<int, int>();
                for (int y = 0; y <= ny; y++)
                {
                    copy[y * columns + mid] = vertices.Count;
                    vertices.Add(vertices[y * columns + mid]);
                    uvs.Add(uvs[y * columns + mid]);
                }
                for (int t = 0; t + 2 < triangles.Count; t += 3)
                {
                    bool right = false;
                    for (int k = 0; k < 3; k++) right |= triangles[t + k] < columns * (ny + 1) && triangles[t + k] % columns > mid;
                    if (!right) continue;
                    for (int k = 0; k < 3; k++)
                        if (copy.TryGetValue(triangles[t + k], out int c)) triangles[t + k] = c;
                }
            }
            var mesh = new Mesh { name = "TestGrid" };
            mesh.SetVertices(vertices);
            mesh.SetUVs(0, uvs);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            return mesh;
        }

        GameObject Hanging(string name, Mesh mesh, Vector3 position, string material = "TestFabric")
        {
            var go = new GameObject(name);
            _objects.Add(go);
            go.transform.position = position;
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            var mr = go.AddComponent<MeshRenderer>();
            mr.sharedMaterial = new Material(Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard")) { name = material };
            return go;
        }

        MakeClothResult Make(GameObject go, MakeClothOptions o)
        {
            var r = MakeCloth.MakeAll(new[] { go }, o)[0];
            Assert.IsTrue(r.Ok, r.error);
            _assets.Add(AssetDatabase.GetAssetPath(r.asset));
            return r;
        }

        static MakeClothOptions NoWind()
        {
            var o = MakeClothOptions.Default;
            o.hookWind = false;
            return o;
        }

        [Test]
        public void MakingTheSamePieceAgainReplacesItsAssetInsteadOfNumberingACopy()
        {
            var first = Hanging("ReusedCurtain", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            var r1 = Make(first, NoWind());
            string path = AssetDatabase.GetAssetPath(r1.asset);
            StringAssert.EndsWith("/ReusedCurtainCloth.asset", path);
            // A rebuilt scene: the old objects are gone, the same piece is made again.
            Object.DestroyImmediate(r1.clothObject);
            Object.DestroyImmediate(first);
            var second = Hanging("ReusedCurtain", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            var r2 = Make(second, NoWind());
            Assert.AreEqual(path, AssetDatabase.GetAssetPath(r2.asset), "no \"ReusedCurtainCloth 1.asset\"");
            Assert.AreEqual(1, AssetDatabase.FindAssets("ReusedCurtainCloth t:AgesClothAsset").Length);
            // While another cloth in the scene still uses it, the new piece gets its own file.
            var third = Hanging("ReusedCurtain", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            var r3 = Make(third, NoWind());
            Assert.AreNotEqual(path, AssetDatabase.GetAssetPath(r3.asset));
            Assert.IsNotNull(r2.cloth.asset, "the first one keeps its data");
        }

        [Test]
        public void HangingGridPinsTopRowAndFreesTheRest()
        {
            var go = Hanging("Curtain", Grid(12, 20, 2, 3, false), new Vector3(0, 3, 0));
            var r = Make(go, NoWind());
            var lod = r.asset.lods[0];
            Assert.AreEqual(13 * 21, lod.positions.Length);
            var max = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
            Assert.AreEqual(ClothMaps.MaxDistance, AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE);
            for (int i = 0; i < max.Length; i++)
            {
                bool top = lod.positions[i].y > -0.2f;
                if (top) Assert.AreEqual(0, max[i], 1e-6f, "top vertex " + i);
                else Assert.Greater(max[i], 0, "free vertex " + i);
            }
            Assert.GreaterOrEqual(r.pinned, 13);
            Assert.Less(r.pinned, lod.positions.Length / 4);
            Assert.IsTrue(r.asset.IsCooked, r.asset.CookError);
        }

        [Test]
        public void SplitVerticesAreWelded()
        {
            var go = Hanging("Curtain", Grid(10, 10, 1, 2, true), new Vector3(0, 3, 0));
            var r = Make(go, NoWind());
            Assert.AreEqual(11 * 11, r.asset.lods[0].positions.Length);
            Assert.Greater(r.asset.render.VertexCount, 11 * 11);
        }

        [Test]
        public void OriginalIsSwitchedOffAndTheMaterialIsKept()
        {
            var go = Hanging("Curtain", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            var material = go.GetComponent<MeshRenderer>().sharedMaterial;
            var options = NoWind();
            options.singleSided = true;
            var r = Make(go, options);
            Assert.IsFalse(go.GetComponent<MeshRenderer>().enabled);
            var smr = r.clothObject.GetComponent<SkinnedMeshRenderer>();
            Assert.AreSame(material, smr.sharedMaterial);
            Assert.AreEqual(r.asset, r.cloth.asset);
            Assert.IsTrue(AssetDatabase.GetAssetPath(r.asset).StartsWith(Ages.EditorKit.AgesPaths.Root + "/"), AssetDatabase.GetAssetPath(r.asset));
            Assert.IsFalse(MakeCloth.CanMake(go), "already cloth");
            Assert.AreSame(r.clothObject.GetComponent<AgesMadeCloth>(), MakeCloth.FindMade(go));
        }

        [Test]
        public void ClothIsTwoSidedByDefaultThroughACopyOfTheMaterial()
        {
            var a = Hanging("CurtainA", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0), "TwoSidedTestFabric");
            var original = a.GetComponent<MeshRenderer>().sharedMaterial;
            Assert.AreEqual((float)UnityEngine.Rendering.CullMode.Back, original.GetFloat("_Cull"), "test material starts single-sided");
            var r = Make(a, NoWind());
            var used = r.clothObject.GetComponent<SkinnedMeshRenderer>().sharedMaterial;
            string path = AssetDatabase.GetAssetPath(used);
            _assets.Add(path);
            Assert.AreNotSame(original, used);
            Assert.AreEqual((float)UnityEngine.Rendering.CullMode.Off, used.GetFloat("_Cull"));
            Assert.AreEqual(original.shader, used.shader);
            StringAssert.StartsWith(Ages.EditorKit.AgesPaths.Root + "/", path, "the copy is saved below the AGES folder");
            Assert.AreEqual((float)UnityEngine.Rendering.CullMode.Back, original.GetFloat("_Cull"), "the original is untouched");
        }

        [Test]
        public void ReducedSimulationMeshStaysWithinTheBudgetAndKeepsTheOutline()
        {
            var grid = Grid(60, 80, 2, 3, false); // 4941 vertices
            var coarse = ClothDecimator.Decimate(grid, null, 400, 0.001f);
            Assert.IsNotNull(coarse);
            Assert.LessOrEqual(coarse.vertexCount, 460);
            Assert.GreaterOrEqual(coarse.vertexCount, 200, "close to the budget, not far below it");
            var b = coarse.bounds;
            Assert.AreEqual(2f, b.size.x, 0.25f, "the outline keeps its width");
            Assert.AreEqual(3f, b.size.y, 0.3f, "and its height");
            Assert.IsNull(ClothDecimator.Decimate(grid, null, 10000, 0.001f), "nothing to do when the mesh is within budget");
            Object.DestroyImmediate(coarse);

            var go = Hanging("FineCurtain", grid, new Vector3(0, 3, 0));
            var o = NoWind();
            o.maxSimVertices = 400;
            var r = Make(go, o);
            Assert.LessOrEqual(r.vertices, 460);
            Assert.AreEqual(4941, r.renderVertices);
            Assert.IsTrue(r.asset.IsCooked, r.asset.CookError);
            Assert.Greater(r.pinned, 3);
            o.fullResolution = true;
            Revert(go);
            var full = Make(go, o);
            Assert.AreEqual(4941, full.vertices, "full resolution simulates every vertex");
        }

        static void Revert(GameObject go) => MakeCloth.Revert(new[] { go });

        [Test]
        public void NearbyGeometryPinsVertices()
        {
            var go = Hanging("Banner", Grid(16, 16, 2, 3, false), new Vector3(0, 3, 0));
            // A pole just in front of the cloth, a third of the way down, touching its surface.
            var pole = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            _objects.Add(pole);
            Object.DestroyImmediate(pole.GetComponent<Collider>());
            pole.transform.position = new Vector3(0, 3 - 0.9f, 0.03f);
            pole.transform.rotation = Quaternion.Euler(0, 0, 90);
            pole.transform.localScale = new Vector3(0.04f, 0.25f, 0.04f);
            var plain = NoWind();
            plain.pinNearGeometry = false;
            var without = Make(go, plain);
            MakeCloth.Revert(new[] { go });
            var with = Make(go, NoWind());
            Assert.Greater(with.nearPinned, 0);
            Assert.Greater(with.pinned, without.pinned);
        }

        [Test]
        public void LongContactLineIsTheOnlyPin()
        {
            var go = Hanging("Swag", Grid(16, 16, 3, 1.5f, false), new Vector3(0, 3, 0));
            var pole = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            _objects.Add(pole);
            Object.DestroyImmediate(pole.GetComponent<Collider>());
            pole.transform.position = new Vector3(0, 3 - 0.5f, 0.02f);
            pole.transform.rotation = Quaternion.Euler(0, 0, 90);
            pole.transform.localScale = new Vector3(0.04f, 1.5f, 0.04f);
            var o = NoWind();
            o.autoColliders = false;
            var r = Make(go, o);
            Assert.IsTrue(r.attachmentLine);
            Assert.AreEqual(r.pinned, r.nearPinned, "no top band pins");
            Assert.Less(r.pinned, 40);
        }

        [Test]
        public void TallCurtainKeepsFullTopEdgeDespiteContact()
        {
            var go = Hanging("Curtain", Grid(16, 16, 2, 3, false), new Vector3(0, 3, 0));
            var pole = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            _objects.Add(pole);
            Object.DestroyImmediate(pole.GetComponent<Collider>());
            pole.transform.position = new Vector3(0, 3 - 1.1f, 0.02f);
            pole.transform.rotation = Quaternion.Euler(0, 0, 90);
            pole.transform.localScale = new Vector3(0.04f, 0.5f, 0.04f);
            var o = NoWind();
            o.autoColliders = false;
            var r = Make(go, o);
            Assert.IsFalse(r.attachmentLine);
            var lod = r.asset.lods[0];
            var max = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
            for (int i = 0; i < max.Length; i++)
                if (lod.positions[i].y > -0.01f) Assert.AreEqual(0, max[i], 1e-6f, "top edge vertex " + i);
        }

        [Test]
        public void ColliderShapesAreFittedAndRemovedOnRevert()
        {
            var go = Hanging("Curtain", Grid(10, 10, 2, 3, false), new Vector3(0, 3, 0));
            var column = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            _objects.Add(column);
            Object.DestroyImmediate(column.GetComponent<Collider>());
            column.transform.position = new Vector3(1.3f, 1.5f, 0.1f);
            column.transform.localScale = new Vector3(0.5f, 1.5f, 0.5f);
            var wall = GameObject.CreatePrimitive(PrimitiveType.Quad);
            _objects.Add(wall);
            Object.DestroyImmediate(wall.GetComponent<Collider>());
            wall.transform.position = new Vector3(0, 1.5f, 0.2f);
            wall.transform.localScale = new Vector3(6, 3, 1);
            var o = NoWind();
            var r = Make(go, o);
            Assert.GreaterOrEqual(r.colliders, 2);
            var shapes = r.cloth.shapes;
            Assert.IsTrue(shapes.Any(s => s.type == ClothShapeType.Capsule), "column");
            Assert.IsTrue(shapes.Any(s => s.type == ClothShapeType.Box), "wall");
            Assert.IsNotNull(GameObject.Find(MakeCloth.ColliderSet.ContainerName));
            MakeCloth.Revert(new[] { go });
            Assert.IsNull(GameObject.Find(MakeCloth.ColliderSet.ContainerName));
        }

        [Test]
        public void ColliderThatTheRestPoseTouchesIsPulledBack()
        {
            var go = Hanging("Curtain", Grid(10, 10, 2, 3, false), new Vector3(0, 3, 0));
            var wall = GameObject.CreatePrimitive(PrimitiveType.Quad);
            _objects.Add(wall);
            Object.DestroyImmediate(wall.GetComponent<Collider>());
            wall.transform.position = new Vector3(0, 1.5f, 0.012f); // cloth hangs 1.2 cm in front of it
            wall.transform.localScale = new Vector3(6, 3, 1);
            var r = Make(go, NoWind());
            var lod = r.asset.lods[0];
            var max = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
            Assert.Greater(r.colliders, 0);
            foreach (var shape in r.cloth.shapes)
            {
                Assert.AreEqual(ClothShapeType.Box, shape.type);
                var box = new Bounds(shape.center, shape.halfExtents * 2); // the box is oriented: test in its own frame
                for (int i = 0; i < max.Length; i++)
                    if (max[i] > 0)
                        Assert.IsFalse(box.Contains(shape.transform.InverseTransformPoint(r.clothObject.transform.TransformPoint(lod.positions[i]))), "free vertex " + i + " starts inside a collider");
            }
        }

        [Test]
        public void SlantedWallGetsAThinBoxLyingOnIt()
        {
            var go = Hanging("Curtain", Grid(10, 10, 2, 3, false), new Vector3(0, 3, 0));
            var wall = GameObject.CreatePrimitive(PrimitiveType.Quad);
            _objects.Add(wall);
            Object.DestroyImmediate(wall.GetComponent<Collider>());
            wall.transform.position = new Vector3(0, 1.5f, 0.5f);
            wall.transform.rotation = Quaternion.Euler(0, 25f, 0); // the quad faces -z, turned 25 degrees
            wall.transform.localScale = new Vector3(8, 4, 1);
            var r = Make(go, NoWind());
            var boxes = r.cloth.shapes.Where(s => s.type == ClothShapeType.Box).ToList();
            Assert.IsNotEmpty(boxes);
            var normal = wall.transform.rotation * Vector3.back;
            foreach (var box in boxes)
            {
                Assert.Greater(Mathf.Abs(Vector3.Dot(box.transform.forward, normal)), 0.97f, "the box lies along the wall, not along the world axes");
                Assert.Less(box.halfExtents.z * 2, 0.6f, "a thin slab, not a block");
            }
        }

        [Test]
        public void CollidersReachAsFarAsTheClothCanMove()
        {
            var go = Hanging("Curtain", Grid(10, 10, 2, 3, false), new Vector3(0, 3, 0));
            var near = GameObject.CreatePrimitive(PrimitiveType.Quad);
            var far = GameObject.CreatePrimitive(PrimitiveType.Quad);
            _objects.Add(near);
            _objects.Add(far);
            Object.DestroyImmediate(near.GetComponent<Collider>());
            Object.DestroyImmediate(far.GetComponent<Collider>());
            near.transform.position = new Vector3(0, 1.5f, 0.7f); // a curtain this tall can billow further out than the old 0.3 m margin
            near.transform.localScale = new Vector3(6, 3, 1);
            far.transform.position = new Vector3(0, 1.5f, 6f);
            far.transform.localScale = new Vector3(6, 3, 1);
            var r = Make(go, NoWind());
            Assert.IsTrue(r.cloth.shapes.Any(s => Mathf.Abs(s.transform.position.z - 0.7f) < 0.4f), "the wall the cloth can reach is a collider");
            Assert.IsFalse(r.cloth.shapes.Any(s => s.transform.position.z > 3f), "a wall it cannot reach is not");
        }

        [Test]
        public void ReducedSimulationMeshKeepsItsOutlineVerticesOnTheBorder()
        {
            var grid = Grid(60, 80, 2, 3, false);
            var coarse = ClothDecimator.Decimate(grid, null, 400, 0.001f);
            Assert.IsNotNull(coarse);
            var original = grid.vertices;
            var count = new Dictionary<(int, int), int>();
            var tris = coarse.triangles;
            for (int i = 0; i < tris.Length; i += 3)
                for (int k = 0; k < 3; k++)
                {
                    int a = tris[i + k], b = tris[i + (k + 1) % 3];
                    var key = a < b ? (a, b) : (b, a);
                    count[key] = count.TryGetValue(key, out int c) ? c + 1 : 1;
                }
            var vertices = coarse.vertices;
            int checkedCount = 0;
            foreach (var kv in count)
            {
                if (kv.Value != 1) continue;
                foreach (int v in new[] { kv.Key.Item1, kv.Key.Item2 })
                {
                    float best = float.MaxValue;
                    foreach (var o in original) best = Mathf.Min(best, (o - vertices[v]).magnitude);
                    Assert.Less(best, 1e-4f, "an outline vertex is one of the model's own outline vertices");
                    checkedCount++;
                }
            }
            Assert.Greater(checkedCount, 20);
            Object.DestroyImmediate(coarse);
        }

        [Test]
        public void CollidersCanBeSwitchedOff()
        {
            var go = Hanging("Curtain", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            var column = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            _objects.Add(column);
            Object.DestroyImmediate(column.GetComponent<Collider>());
            column.transform.position = new Vector3(0.7f, 2f, 0);
            var o = NoWind();
            o.autoColliders = false;
            Assert.AreEqual(0, Make(go, o).cloth.shapes.Count);
        }

        [Test]
        public void FloorsDoNotPinTheHem()
        {
            var go = Hanging("Curtain", Grid(10, 10, 2, 2, false), new Vector3(0, 2.01f, 0));
            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            _objects.Add(floor);
            Object.DestroyImmediate(floor.GetComponent<Collider>());
            floor.transform.position = new Vector3(0, -0.5f, 0);
            floor.transform.localScale = new Vector3(10, 0.5f, 10);
            var r = Make(go, NoWind());
            Assert.AreEqual(0, r.nearPinned);
        }

        [Test]
        public void PresetFollowsSize()
        {
            Assert.AreEqual(ClothPreset.Banner, MakeCloth.PickPreset(3f, 1f));
            Assert.AreEqual(ClothPreset.Curtain, MakeCloth.PickPreset(4f, 3f));
            Assert.AreEqual(ClothPreset.Flag, MakeCloth.PickPreset(0.8f, 1.2f));
            var go = Hanging("Curtain", Grid(8, 8, 3, 4, false), new Vector3(0, 4, 0));
            Assert.AreEqual(ClothPreset.Curtain, Make(go, NoWind()).preset);
        }

        [Test]
        public void RevertBringsTheStaticMeshBack()
        {
            var go = Hanging("Curtain", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            var r = Make(go, NoWind());
            Assert.AreEqual(1, MakeCloth.Revert(new[] { r.clothObject }));
            Assert.IsTrue(go.GetComponent<MeshRenderer>().enabled);
            Assert.IsNull(go.GetComponentInChildren<AgesCloth>());
            Assert.IsTrue(MakeCloth.CanMake(go));
        }

        [Test]
        public void UndoRemovesTheClothObject()
        {
            var go = Hanging("Curtain", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            Make(go, NoWind());
            Undo.PerformUndo();
            Assert.IsNull(go.GetComponentInChildren<AgesCloth>());
            Assert.IsTrue(go.GetComponent<MeshRenderer>().enabled);
        }

        [Test]
        public void WindIsAddedOnceForManyObjects()
        {
            var a = Hanging("Curtain A", Grid(6, 6, 1, 2, false), new Vector3(0, 3, 0));
            var b = Hanging("Curtain B", Grid(6, 6, 1, 2, false), new Vector3(2, 3, 0));
            var o = MakeClothOptions.Default;
            var results = MakeCloth.MakeAll(new[] { a, b }, o);
            foreach (var r in results) _assets.Add(AssetDatabase.GetAssetPath(r.asset));
            var winds = Object.FindObjectsByType<AgesClothWind>(FindObjectsInactive.Include);
            _objects.AddRange(winds.Select(w => w.gameObject));
            Assert.AreEqual(1, winds.Length);
            Assert.AreEqual(2, results.Count(r => r.Ok));
        }

        [Test]
        public void FindFabricsByNameAndSkipsPoles()
        {
            var curtain = Hanging("Fabric_Curtain_Red_00", Grid(4, 4, 1, 1, false), Vector3.zero);
            var pole = Hanging("Flagpole_A", Grid(4, 4, 1, 1, false), Vector3.zero, "Metal");
            var wall = Hanging("Wall", Grid(4, 4, 1, 1, false), Vector3.zero, "Stone");
            var found = MakeCloth.FindFabrics();
            Assert.Contains(curtain, found);
            Assert.IsFalse(found.Contains(pole));
            Assert.IsFalse(found.Contains(wall));
        }

        [Test]
        public void SelectionFilterSkipsNonMeshObjects()
        {
            var mesh = Hanging("Curtain", Grid(4, 4, 1, 1, false), Vector3.zero);
            var empty = new GameObject("Empty");
            _objects.Add(empty);
            var targets = MakeCloth.Targets(new[] { mesh, empty, mesh });
            Assert.AreEqual(1, targets.Count);
        }
    }
}
