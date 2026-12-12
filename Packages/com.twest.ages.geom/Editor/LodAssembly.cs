// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Geometry.EditorTools
{
    /// <summary>Children and LOD table for an LODGroup, shared by the window and the importer.</summary>
    internal static class LodAssembly
    {
        /// <summary>
        /// LOD0 is `renderer`; each mesh becomes a child "name_LODn" with the same materials.
        /// heights[i] is the screen height down to which level i + 1 stays visible.
        /// </summary>
        public static LOD[] Make(GameObject go, MeshRenderer renderer, IReadOnlyList<Mesh> meshes,
                                 IReadOnlyList<float> heights, Action<GameObject> created = null)
        {
            var lods = new LOD[meshes.Count + 1];
            // The original shows until the first generated level takes over.
            float first = Mathf.Clamp(heights[0] * 1.5f, heights[0] + 0.01f, 0.98f);
            lods[0] = new LOD(first, new Renderer[] { renderer });
            float above = first;
            for (int i = 0; i < meshes.Count; i++)
            {
                var child = new GameObject(go.name + "_LOD" + (i + 1), typeof(MeshFilter), typeof(MeshRenderer));
                created?.Invoke(child);
                child.layer = go.layer;
                child.transform.SetParent(go.transform, false);
                child.GetComponent<MeshFilter>().sharedMesh = meshes[i];
                child.GetComponent<MeshRenderer>().sharedMaterials = renderer.sharedMaterials;
                // LODGroup needs strictly falling heights.
                above = Mathf.Min(heights[i], above * 0.9f);
                lods[i + 1] = new LOD(above, new Renderer[] { child.GetComponent<MeshRenderer>() });
            }
            return lods;
        }
    }
}
