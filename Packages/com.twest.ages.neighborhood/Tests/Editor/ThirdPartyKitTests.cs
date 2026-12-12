// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using Ages.Neighborhood.Editor;
using Ages.Sockets;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Neighborhood.Tests
{
    /// <summary>
    /// Builds houses from a downloaded public-domain (CC0) modular building pack. The test runs only when the environment variable
    /// AGES_TEST_KIT_DIR points at an unpacked "Modular Buildings" pack (the folder that holds Models/FBX format); otherwise it is skipped.
    /// The pack is copied into a temporary Assets folder for the test and removed afterwards.
    /// </summary>
    public sealed class ThirdPartyKitTests
    {
        const string Dest = "Assets/_ThirdPartyKitTest";

        [TearDown] public void TearDown() { if (AssetDatabase.IsValidFolder(Dest)) AssetDatabase.DeleteAsset(Dest); }

        static GameObject Import(string source, string file)
        {
            string path = $"{Dest}/{file}.fbx";
            File.Copy(Path.Combine(source, file + ".fbx"), Path.GetFullPath(path), true);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            return AssetDatabase.LoadAssetAtPath<GameObject>(path);
        }

        [Test]
        public void HousesBuildFromACc0KitAndKeepTheirSockets()
        {
            string dir = Environment.GetEnvironmentVariable("AGES_TEST_KIT_DIR");
            if (string.IsNullOrEmpty(dir) || !Directory.Exists(Path.Combine(dir, "Models", "FBX format"))) Assert.Ignore("AGES_TEST_KIT_DIR is not set.");
            string source = Path.Combine(dir, "Models", "FBX format");
            AssetDatabase.CreateFolder("Assets", "_ThirdPartyKitTest");
            var kit = ScriptableObject.CreateInstance<HouseKit>();
            kit.wallPrefab = Import(source, "building-block");
            kit.windowPrefab = Import(source, "building-window");
            kit.doorPrefab = Import(source, "building-door");
            kit.garagePrefab = Import(source, "building-window-wide");
            Assert.IsTrue(new[] { kit.wallPrefab, kit.windowPrefab, kit.doorPrefab, kit.garagePrefab }.All(p => p != null), "the pieces imported");

            var root = new GameObject("kit test");
            try
            {
                var spec = new HouseSpec { seed = 3, floors = 2, baysWide = 4, baysDeep = 3, garage = true, roof = RoofShape.Gable, windowChance = 0.9f };
                var house = HouseBuilder.Build(spec, kit, root.transform).GetComponent<HouseAuthoring>();
                int pieces = house.GetComponentsInChildren<MeshRenderer>().Count(r => r.transform.IsChildOf(house.transform.Find("Walls")));
                Assert.Greater(pieces, 20, "walls come from the kit meshes");
                Assert.Greater(house.Sockets(HouseSockets.WindowBoard).Count, 0);
                Assert.AreEqual(house.WindowCount, house.Sockets(HouseSockets.WindowBoard).Count);
                Assert.AreEqual(0, house.GetComponentsInChildren<Transform>().Count(t => t.name == "Window glass"), "no primitive glass when a window prefab is set");
                var b = house.GetComponentsInChildren<MeshRenderer>().Select(r => r.bounds).Aggregate((a, c) => { a.Encapsulate(c); return a; });
                Assert.AreEqual(8f, b.size.x, 1.5f, "the house is about four 2 m bays wide");
            }
            finally { UnityEngine.Object.DestroyImmediate(root); UnityEngine.Object.DestroyImmediate(kit); }
        }
    }
}
