// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Neighborhood.Editor;
using Ages.Sockets;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Neighborhood.Tests
{
    public sealed class NeighborhoodEditorTests
    {
        [Test]
        public void GenerateIsOneUndoStep()
        {
            var gen = NeighborhoodActions.CreateGenerator(null, false);
            try
            {
                gen.settings.lotsPerSide = 2;
                Undo.IncrementCurrentGroup();
                NeighborhoodActions.Generate(gen);
                Assert.Greater(gen.transform.childCount, 0);
                Undo.PerformUndo();
                Assert.AreEqual(0, gen.transform.childCount, "one Undo removes the whole neighborhood");
                Undo.PerformRedo();
                Assert.Greater(gen.transform.childCount, 0);
            }
            finally { Object.DestroyImmediate(gen.gameObject); }
        }

        [Test]
        public void HouseMenuBuildsAHouseWithSockets()
        {
            var house = NeighborhoodActions.CreateHouse();
            try
            {
                Assert.Greater(house.Sockets().Count, 10);
                StringAssert.Contains("window.board", NeighborhoodActions.SocketSummary(house.gameObject));
            }
            finally { Object.DestroyImmediate(house.gameObject); }
        }

        [Test]
        public void PresetsBuildNeighborhoods()
        {
            NeighborhoodMenus.SmallStreet();
            var gen = Selection.activeGameObject.GetComponent<NeighborhoodGenerator>();
            try { Assert.AreEqual(8, gen.GetComponentsInChildren<Lot>().Length); }
            finally { Object.DestroyImmediate(gen.gameObject); }
        }

        [Test]
        public void SocketTypesAreAnnouncedForTheSocketInspector()
        {
            HouseSockets.Register();
            foreach (var t in HouseSockets.All) Assert.Contains(t, InteractionSockets.KnownTypes.ToList());
        }


        [Test]
        public void KitAssetIsCreatedUnderTheAgesFolder()
        {
            var kit = NeighborhoodActions.CreateKitAsset();
            string path = AssetDatabase.GetAssetPath(kit);
            try { StringAssert.Contains("/Neighborhood/", path); StringAssert.StartsWith("Assets/", path); }
            finally { AssetDatabase.DeleteAsset(path); }
        }
    }
}
