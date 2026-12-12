// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>Shared state of one build: the kit and a material per color, so a street uses a handful of materials.</summary>
    public sealed class BuildContext
    {
        public readonly HouseKit kit;
        readonly Dictionary<int, Material> _materials = new Dictionary<int, Material>();
        static Shader s_Shader;

        public BuildContext(HouseKit kit) { this.kit = kit != null ? kit : HouseKit.Default; }

        static Shader LitShader()
        {
            if (s_Shader == null)
                s_Shader = Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard") ?? Shader.Find("Sprites/Default");
            return s_Shader;
        }

        /// <summary>A shared lit material of this color.</summary>
        public Material Material(Color color, float smoothness = 0.15f)
        {
            int key = ((Color32)color).GetHashCode() * 31 + Mathf.RoundToInt(smoothness * 100f);
            if (!_materials.TryGetValue(key, out var m) || m == null)
            {
                m = new Material(LitShader()) { name = "Neighborhood " + ColorUtility.ToHtmlStringRGB(color) };
                if (m.HasProperty("_BaseColor")) m.SetColor("_BaseColor", color);
                if (m.HasProperty("_Color")) m.SetColor("_Color", color);
                if (m.HasProperty("_Smoothness")) m.SetFloat("_Smoothness", smoothness);
                _materials[key] = m;
            }
            return m;
        }

        /// <summary>A primitive of the given type, parented and colored. The collider is removed when asked.</summary>
        public GameObject Primitive(PrimitiveType type, Transform parent, string name, Vector3 localPosition, Vector3 localScale, Color color, bool collider = true, Quaternion? rotation = null)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.SetParent(parent, false);
            go.transform.localPosition = localPosition;
            go.transform.localRotation = rotation ?? Quaternion.identity;
            go.transform.localScale = localScale;
            go.GetComponent<Renderer>().sharedMaterial = Material(color);
            if (!collider) UnityEngine.Object.DestroyImmediate(go.GetComponent<Collider>());
            return go;
        }

        /// <summary>A box.</summary>
        public GameObject Box(Transform parent, string name, Vector3 localPosition, Vector3 size, Color color, bool collider = true, Quaternion? rotation = null) =>
            Primitive(PrimitiveType.Cube, parent, name, localPosition, size, color, collider, rotation);

        /// <summary>A prefab instance placed in a parent (a connected prefab instance in the editor).</summary>
        public GameObject Instance(GameObject prefab, Transform parent, string name, Vector3 localPosition, Quaternion localRotation, Vector3 localScale)
        {
#if UNITY_EDITOR
            var go = !Application.isPlaying && UnityEditor.PrefabUtility.IsPartOfPrefabAsset(prefab)
                ? (GameObject)UnityEditor.PrefabUtility.InstantiatePrefab(prefab, parent)
                : UnityEngine.Object.Instantiate(prefab, parent);
#else
            var go = UnityEngine.Object.Instantiate(prefab, parent);
#endif
            go.name = name;
            go.transform.localPosition = localPosition;
            go.transform.localRotation = localRotation;
            go.transform.localScale = localScale;
            return go;
        }

        /// <summary>
        /// A prefab instance scaled to fill a target box: its renderers are measured and the piece is stretched to the size, with
        /// its pivot at the bottom centre. Lets any third-party kit piece stand in for a wall, window or door.
        /// </summary>
        public GameObject InstanceFitted(GameObject prefab, Transform parent, string name, Vector3 localPosition, Quaternion localRotation, Vector3 targetSize)
        {
            var holder = new GameObject(name).transform;
            holder.SetParent(parent, false);
            holder.localPosition = localPosition;
            holder.localRotation = localRotation;
            var piece = Instance(prefab, holder, prefab.name, Vector3.zero, Quaternion.identity, Vector3.one);
            if (!TryLocalBounds(piece, holder, out var bounds)) return holder.gameObject;
            var size = bounds.size;
            var scale = new Vector3(
                size.x > 1e-4f ? targetSize.x / size.x : 1f,
                size.y > 1e-4f ? targetSize.y / size.y : 1f,
                size.z > 1e-4f ? targetSize.z / size.z : 1f);
            piece.transform.localScale = scale;
            var bottomCentre = new Vector3(bounds.center.x, bounds.min.y, bounds.center.z);
            piece.transform.localPosition = -Vector3.Scale(bottomCentre, scale);
            return holder.gameObject;
        }

        /// <summary>Bounds of every mesh under <paramref name="root"/> in the space of <paramref name="space"/>.</summary>
        public static bool TryLocalBounds(GameObject root, Transform space, out Bounds bounds)
        {
            bounds = default;
            bool any = false;
            foreach (var mf in root.GetComponentsInChildren<MeshFilter>())
            {
                if (mf.sharedMesh == null) continue;
                var m = space.worldToLocalMatrix * mf.transform.localToWorldMatrix;
                var b = mf.sharedMesh.bounds;
                for (int i = 0; i < 8; i++)
                {
                    var corner = b.center + Vector3.Scale(b.extents, new Vector3((i & 1) == 0 ? -1 : 1, (i & 2) == 0 ? -1 : 1, (i & 4) == 0 ? -1 : 1));
                    var p = m.MultiplyPoint3x4(corner);
                    if (!any) { bounds = new Bounds(p, Vector3.zero); any = true; }
                    else bounds.Encapsulate(p);
                }
            }
            return any;
        }
    }
}
