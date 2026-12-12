// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Props.Editor
{
    /// <summary>One object the tagger will tag, with the guess it made. Edit the fields, then apply.</summary>
    public sealed class PropRow
    {
        public string label;
        public GameObject sceneObject;
        public string assetPath;
        public bool include = true;
        public bool confident;
        public PropMaterialKind material;
        public PropSizeClass sizeClass;
        public Vector3 size;
        public bool fixedInPlace, windLiftable, breakable;
        public string displayName;
        public float Mass => PropPresets.EstimateMass(material, size);
    }

    /// <summary>Options of one batch run.</summary>
    public sealed class PropBatchOptions
    {
        /// <summary>Give each prop a funny display name.</summary>
        public bool giveNames = true;
        /// <summary>Keep a name the object already has.</summary>
        public bool keepExistingNames = true;
        /// <summary>Name source; null means the built-in list.</summary>
        public PropNameList names;
        public int seed = 1;
        /// <summary>Also add a Rigidbody, collider material, wind lift and breakable components as flagged.</summary>
        public bool applyPhysics = true;
    }

    /// <summary>Plans and applies prop tags over a selection, a folder or a list of objects.</summary>
    public static class PropBatch
    {
        public const string Package = "com.twest.ages.props";
        public const string Docs = "Packages/com.twest.ages.props/Documentation~/index.md";

        /// <summary>Plans scene objects.</summary>
        public static List<PropRow> Plan(IEnumerable<GameObject> objects)
        {
            var rows = new List<PropRow>();
            foreach (var go in objects)
            {
                if (go == null) continue;
                var row = PlanOne(go);
                row.label = go.name;
                row.sceneObject = go;
                var existing = go.GetComponent<PropTag>();
                if (existing != null) CopyFrom(row, existing);
                rows.Add(row);
            }
            return rows;
        }

        /// <summary>Plans every prefab asset in the given folders (and their subfolders when asked).</summary>
        public static List<PropRow> PlanFolders(IEnumerable<string> folders, bool subfolders = true)
        {
            var rows = new List<PropRow>();
            foreach (var folder in folders)
            {
                foreach (var guid in AssetDatabase.FindAssets("t:Prefab", new[] { folder }))
                {
                    string path = AssetDatabase.GUIDToAssetPath(guid);
                    if (!subfolders && System.IO.Path.GetDirectoryName(path)?.Replace('\\', '/') != folder.TrimEnd('/')) continue;
                    rows.AddRange(PlanPrefab(path));
                }
            }
            return rows;
        }

        /// <summary>Plans one prefab asset.</summary>
        public static IEnumerable<PropRow> PlanPrefab(string path)
        {
            var root = PrefabUtility.LoadPrefabContents(path);
            try
            {
                var row = PlanOne(root);
                row.label = System.IO.Path.GetFileNameWithoutExtension(path);
                row.assetPath = path;
                var existing = root.GetComponent<PropTag>();
                if (existing != null) CopyFrom(row, existing);
                return new[] { row };
            }
            finally { PrefabUtility.UnloadPrefabContents(root); }
        }

        static PropRow PlanOne(GameObject go)
        {
            var names = go.GetComponentsInChildren<Renderer>().SelectMany(r => r.sharedMaterials).Where(m => m != null).Select(m => m.name).ToArray();
            var probe = go.GetComponent<PropTag>();
            Vector3 size = default;
            if (probe == null)
            {
                var tmp = go.AddComponent<PropTag>();
                tmp.TryMeasure(out size);
                UnityEngine.Object.DestroyImmediate(tmp);
            }
            else probe.TryMeasure(out size);
            var g = PropGuess.Guess(go.name, names, size);
            return new PropRow
            {
                confident = g.confident, material = g.material, sizeClass = g.sizeClass, size = g.size,
                fixedInPlace = g.fixedInPlace, windLiftable = g.windLiftable, breakable = g.breakable,
                displayName = go.GetComponent<PropTag>()?.displayName,
            };
        }

        static void CopyFrom(PropRow row, PropTag t)
        {
            row.material = t.material; row.sizeClass = t.sizeClass; row.fixedInPlace = t.fixedInPlace;
            row.windLiftable = t.windLiftable; row.breakable = t.breakable; row.displayName = t.displayName;
            row.confident = true;
        }

        /// <summary>Gives rows without a name a funny one from the list. Deterministic for a seed.</summary>
        public static void AssignNames(IList<PropRow> rows, PropBatchOptions options)
        {
            var list = options.names != null ? options.names : PropNameList.Builtin;
            var used = new HashSet<string>(rows.Where(r => !string.IsNullOrWhiteSpace(r.displayName)).Select(r => r.displayName));
            int n = 0;
            foreach (var r in rows)
            {
                n++;
                if (!r.include) continue;
                if (options.keepExistingNames && !string.IsNullOrWhiteSpace(r.displayName)) continue;
                r.displayName = list.Pick(r.label, options.seed * 7919 + n, used);
            }
        }

        /// <summary>Applies the included rows as one Undo step (scene objects) or saved prefab edits (assets). Returns how many were tagged.</summary>
        public static int Apply(IList<PropRow> rows, PropBatchOptions options)
        {
            int count = 0;
            Undo.IncrementCurrentGroup();
            int group = Undo.GetCurrentGroup();
            foreach (var row in rows)
            {
                if (!row.include) continue;
                if (row.sceneObject != null) { TagScene(row, options); count++; }
                else if (!string.IsNullOrEmpty(row.assetPath)) { TagPrefab(row, options); count++; }
            }
            Undo.SetCurrentGroupName($"Tag {count} props");
            Undo.CollapseUndoOperations(group);
            return count;
        }

        static void Fill(PropTag tag, PropRow row, PropBatchOptions options)
        {
            tag.material = row.material;
            tag.sizeClass = row.sizeClass;
            tag.measureFromRenderers = true;
            tag.fixedInPlace = row.fixedInPlace;
            tag.windLiftable = row.windLiftable;
            tag.breakable = row.breakable;
            tag.displayName = options.giveNames ? row.displayName : tag.displayName;
        }

        static void TagScene(PropRow row, PropBatchOptions options)
        {
            var go = row.sceneObject;
            var tag = go.GetComponent<PropTag>();
            if (tag == null) tag = Undo.AddComponent<PropTag>(go);
            else Undo.RecordObject(tag, "Tag prop");
            Fill(tag, row, options);
            if (options.applyPhysics) ApplyPhysicsWithUndo(tag);
            EditorUtility.SetDirty(tag);
            PrefabUtility.RecordPrefabInstancePropertyModifications(tag);
        }

        /// <summary>Runs PropTag.Apply and records what it changed for Undo.</summary>
        public static void ApplyPhysicsWithUndo(PropTag tag)
        {
            var go = tag.gameObject;
            foreach (var c in go.GetComponentsInChildren<Collider>()) Undo.RecordObject(c, "Tag prop");
            var existing = new HashSet<Component>(go.GetComponents<Component>());
            foreach (var c in existing) if (c is Rigidbody || c is PropWindLift || c is PropBreakable) Undo.RecordObject(c, "Tag prop");
            tag.Apply();
            foreach (var c in go.GetComponents<Component>()) if (!existing.Contains(c)) Undo.RegisterCreatedObjectUndo(c, "Tag prop");
        }

        static void TagPrefab(PropRow row, PropBatchOptions options)
        {
            var root = PrefabUtility.LoadPrefabContents(row.assetPath);
            try
            {
                var tag = root.GetComponent<PropTag>() ?? root.AddComponent<PropTag>();
                Fill(tag, row, options);
                if (options.applyPhysics) tag.Apply();
                PrefabUtility.SaveAsPrefabAsset(root, row.assetPath);
            }
            finally { PrefabUtility.UnloadPrefabContents(root); }
        }

        /// <summary>The selected scene objects and prefab assets in the Project window, as rows. Folders expand to their prefabs.</summary>
        public static List<PropRow> PlanSelection()
        {
            var rows = new List<PropRow>();
            var folders = new List<string>();
            var sceneObjects = new List<GameObject>();
            foreach (var o in Selection.objects)
            {
                if (!(o is GameObject) && !(o is DefaultAsset)) continue;
                string path = AssetDatabase.GetAssetPath(o);
                if (o is DefaultAsset && AssetDatabase.IsValidFolder(path)) folders.Add(path);
                else if (o is GameObject g && EditorUtility.IsPersistent(g)) { if (path.EndsWith(".prefab", StringComparison.OrdinalIgnoreCase)) rows.AddRange(PlanPrefab(path)); }
                else if (o is GameObject sg) sceneObjects.Add(sg);
            }
            rows.AddRange(Plan(sceneObjects));
            rows.AddRange(PlanFolders(folders));
            return rows;
        }
    }
}
