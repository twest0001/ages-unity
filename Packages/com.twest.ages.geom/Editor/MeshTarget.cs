// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Geometry.EditorTools
{
    /// <summary>A mesh the tools work on: a scene object's mesh or a mesh asset.</summary>
    internal sealed class MeshTarget
    {
        public Object Source;
        public GameObject GameObject;
        public MeshFilter Filter;
        public SkinnedMeshRenderer Skinned;
        public Mesh Mesh;

        public Matrix4x4 LocalToWorld => GameObject != null ? GameObject.transform.localToWorldMatrix : Matrix4x4.identity;
        public bool InScene => GameObject != null && GameObject.scene.IsValid();
        public string Name => GameObject != null ? GameObject.name : Mesh != null ? Mesh.name : "(none)";

        public Material[] Materials
        {
            get
            {
                if (Skinned != null) return Skinned.sharedMaterials;
                return GameObject != null && GameObject.TryGetComponent<MeshRenderer>(out var r) ? r.sharedMaterials : null;
            }
        }

        /// <summary>The mesh asset can be overwritten (not part of an imported model).</summary>
        public bool CanOverwriteAsset
        {
            get
            {
                if (Mesh == null) return false;
                string path = AssetDatabase.GetAssetPath(Mesh);
                return !string.IsNullOrEmpty(path) && path.EndsWith(".asset");
            }
        }

        public static MeshTarget From(Object o)
        {
            if (o == null) return null;
            var t = new MeshTarget { Source = o };
            if (o is Mesh mesh)
            {
                t.Mesh = mesh;
                return t;
            }
            var go = o is GameObject g ? g : (o as Component)?.gameObject;
            if (go == null) return null;
            t.GameObject = go;
            if (go.TryGetComponent<MeshFilter>(out var filter) && filter.sharedMesh != null)
            {
                t.Filter = filter;
                t.Mesh = filter.sharedMesh;
            }
            else if (go.TryGetComponent<SkinnedMeshRenderer>(out var skinned) && skinned.sharedMesh != null)
            {
                t.Skinned = skinned;
                t.Mesh = skinned.sharedMesh;
            }
            else
            {
                var child = go.GetComponentInChildren<MeshFilter>();
                if (child == null || child.sharedMesh == null) return null;
                t.GameObject = child.gameObject;
                t.Filter = child;
                t.Mesh = child.sharedMesh;
            }
            return t;
        }

        /// <summary>Every target in the current selection.</summary>
        public static List<MeshTarget> Selected()
        {
            var list = new List<MeshTarget>();
            foreach (var o in Selection.objects)
            {
                var t = From(o);
                if (t != null && !list.Exists(x => x.Mesh == t.Mesh && x.GameObject == t.GameObject)) list.Add(t);
            }
            return list;
        }

        /// <summary>
        /// Puts `result` in place of the target, undoably. A scene object gets the new
        /// mesh (and its MeshCollider); a .asset mesh is overwritten. The mesh passed in
        /// belongs to the target afterwards.
        /// </summary>
        public bool Replace(Mesh result, string undoName, out string problem)
        {
            problem = null;
            if (Filter != null)
            {
                result.name = Mesh != null ? Mesh.name : result.name;
                using (AgesUndo.Group(undoName))
                {
                    Undo.RegisterCreatedObjectUndo(result, undoName);
                    AgesUndo.Record(Filter, undoName);
                    Filter.sharedMesh = result;
                    AgesUndo.Changed(Filter);
                    if (GameObject.TryGetComponent<MeshCollider>(out var collider) && collider.sharedMesh == Mesh)
                    {
                        AgesUndo.Record(collider, undoName);
                        collider.sharedMesh = result;
                        AgesUndo.Changed(collider);
                    }
                }
                Mesh = result;
                return true;
            }
            if (GameObject == null && CanOverwriteAsset)
            {
                Undo.RegisterCompleteObjectUndo(Mesh, undoName);
                string name = Mesh.name;
                EditorUtility.CopySerialized(result, Mesh);
                Mesh.name = name;
                EditorUtility.SetDirty(Mesh);
                Object.DestroyImmediate(result);
                return true;
            }
            problem = Skinned != null
                ? "A skinned mesh would lose its skinning: save the result as a new asset instead."
                : "This mesh belongs to an imported model: save the result as a new asset instead.";
            return false;
        }

        /// <summary>Writes `mesh` to a new .asset at `path` (made unique) and returns it.</summary>
        public static Mesh SaveAsset(Mesh mesh, string path)
        {
            string folder = Path.GetDirectoryName(path)?.Replace('\\', '/');
            CreateFolders(folder);
            path = AssetDatabase.GenerateUniqueAssetPath(path);
            mesh.name = Path.GetFileNameWithoutExtension(path);
            AssetDatabase.CreateAsset(mesh, path);
            return mesh;
        }

        public static void CreateFolders(string folder)
        {
            if (string.IsNullOrEmpty(folder) || AssetDatabase.IsValidFolder(folder)) return;
            string parent = Path.GetDirectoryName(folder)?.Replace('\\', '/');
            CreateFolders(parent);
            AssetDatabase.CreateFolder(parent, Path.GetFileName(folder));
        }

        public static string Safe(string name)
        {
            foreach (char c in Path.GetInvalidFileNameChars()) name = name.Replace(c, '_');
            return string.IsNullOrWhiteSpace(name) ? "Mesh" : name;
        }
    }
}
