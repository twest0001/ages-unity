// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Sockets;
using UnityEditor;
using UnityEngine;

namespace Ages.Neighborhood.Editor
{
    /// <summary>Editor commands that wrap the runtime builders with Undo, paths and selection.</summary>
    public static class NeighborhoodActions
    {
        public const string Package = "com.twest.ages.neighborhood";
        public const string Docs = "Packages/com.twest.ages.neighborhood/Documentation~/index.md";

        /// <summary>Clears and builds a generator as one Undo step: Undo removes the new neighborhood and brings the old back.</summary>
        public static int Generate(NeighborhoodGenerator generator)
        {
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            ClearWithUndo(generator);
            int lots = generator.Generate();
            foreach (Transform child in generator.transform) Undo.RegisterCreatedObjectUndo(child.gameObject, "Generate neighborhood");
            Undo.SetCurrentGroupName("Generate neighborhood");
            Undo.CollapseUndoOperations(group);
            EditorUtility.SetDirty(generator);
            return lots;
        }

        /// <summary>Removes everything built, with Undo.</summary>
        public static void ClearWithUndo(NeighborhoodGenerator generator)
        {
            for (int i = generator.transform.childCount - 1; i >= 0; i--) Undo.DestroyObjectImmediate(generator.transform.GetChild(i).gameObject);
            generator.lots.Clear();
        }

        /// <summary>Rebuilds a house as one Undo step.</summary>
        public static void Rebuild(HouseAuthoring house)
        {
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            for (int i = house.transform.childCount - 1; i >= 0; i--) Undo.DestroyObjectImmediate(house.transform.GetChild(i).gameObject);
            house.Rebuild();
            foreach (Transform child in house.transform) Undo.RegisterCreatedObjectUndo(child.gameObject, "Rebuild house");
            Undo.SetCurrentGroupName("Rebuild house");
            Undo.CollapseUndoOperations(group);
            EditorUtility.SetDirty(house);
        }

        /// <summary>Creates a generator object in the open scene.</summary>
        public static NeighborhoodGenerator CreateGenerator(Transform parent = null, bool generate = true)
        {
            var go = new GameObject("Neighborhood");
            GameObjectUtility.SetParentAndAlign(go, parent != null ? parent.gameObject : null);
            Undo.RegisterCreatedObjectUndo(go, "Create Neighborhood");
            var gen = Undo.AddComponent<NeighborhoodGenerator>(go);
            if (generate) Generate(gen);
            Selection.activeGameObject = go;
            return gen;
        }

        /// <summary>Creates a single house object in the open scene.</summary>
        public static HouseAuthoring CreateHouse(Transform parent = null)
        {
            var go = new GameObject("House");
            GameObjectUtility.SetParentAndAlign(go, parent != null ? parent.gameObject : null);
            Undo.RegisterCreatedObjectUndo(go, "Create House");
            var house = Undo.AddComponent<HouseAuthoring>(go);
            house.Rebuild();
            Selection.activeGameObject = go;
            return house;
        }

        /// <summary>Socket counts by type under an object.</summary>
        public static SortedDictionary<string, int> SocketCounts(GameObject root)
        {
            var counts = new SortedDictionary<string, int>();
            foreach (var s in root.GetComponentsInChildren<InteractionSocket>(true))
            {
                counts.TryGetValue(s.socketType, out int n);
                counts[s.socketType] = n + 1;
            }
            return counts;
        }

        /// <summary>One text line of the socket counts.</summary>
        public static string SocketSummary(GameObject root)
        {
            var counts = SocketCounts(root);
            return counts.Count == 0 ? "No sockets yet." : string.Join(" · ", counts.Select(kv => $"{kv.Value} {kv.Key}"));
        }

        /// <summary>Makes a kit asset with default values under the AGES folder and returns it.</summary>
        public static HouseKit CreateKitAsset()
        {
            var kit = ScriptableObject.CreateInstance<HouseKit>();
            string folder = AgesPaths.Ensure(AgesPaths.Shared("Neighborhood"));
            AgesPaths.Create(kit, folder, "HouseKit");
            return kit;
        }
    }
}
