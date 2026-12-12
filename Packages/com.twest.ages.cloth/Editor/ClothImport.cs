// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Cloth.EditorTools
{
    /// <summary>
    /// Imports painted data from Unity's built-in Cloth component and from vertex colours.
    /// The mapping of stiffness values is approximate: the two solvers differ.
    /// </summary>
    public static class ClothImport
    {
        /// <summary>
        /// Max distance and backstop maps from the component's skinning coefficients, and its
        /// stiffness, damping, friction, gravity and self-collision values into the settings.
        /// </summary>
        public static void FromUnityCloth(AgesClothAsset asset, AgesClothSettings settings, UnityEngine.Cloth source)
        {
            if (!asset || !source) throw new ArgumentException("pick a cloth asset and a Cloth component");
            var smr = source.GetComponent<SkinnedMeshRenderer>();
            var mesh = smr ? smr.sharedMesh : null;
            if (!mesh) throw new ArgumentException("the Cloth component has no skinned mesh");
            if (mesh != asset.sourceMesh) throw new ArgumentException("the cloth asset was made from another mesh");

            // The component has one coefficient per unique vertex position, in vertex order.
            var vertices = mesh.vertices;
            var unique = new Dictionary<Vector3, int>();
            var clothIndex = new int[vertices.Length];
            for (int i = 0; i < vertices.Length; i++)
            {
                if (!unique.TryGetValue(vertices[i], out int k)) unique[vertices[i]] = k = unique.Count;
                clothIndex[i] = k;
            }
            var coefficients = source.coefficients;
            if (coefficients.Length != unique.Count)
                throw new InvalidOperationException(
                    $"the Cloth component has {coefficients.Length} coefficients, the mesh {unique.Count} unique vertices");

            float far = mesh.bounds.size.magnitude;
            bool backstop = false;
            foreach (var c in coefficients) backstop |= c.collisionSphereDistance < far;

            Undo.RecordObject(asset, "Import Unity Cloth");
            foreach (var lod in asset.lods)
            {
                var max = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
                var distance = backstop ? lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_DISTANCE, 0).values : null;
                var radius = backstop ? lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_RADIUS, 0).values : null;
                for (int i = 0; i < max.Length; i++)
                {
                    var c = coefficients[clothIndex[asset.render.vertexMap[Nearest(asset.render.positions, lod.positions[i])]]];
                    max[i] = Mathf.Clamp(c.maxDistance, 0, far); // unconstrained is float.MaxValue
                    if (!backstop) continue;
                    bool has = c.collisionSphereDistance < far;
                    distance[i] = has ? Mathf.Max(0, c.collisionSphereDistance) : 0;
                    radius[i] = has ? 0.5f : 0; // the component has no radius: a wide, nearly flat stop
                }
            }
            EditorUtility.SetDirty(asset);

            if (!settings) return;
            Undo.RecordObject(settings, "Import Unity Cloth");
            settings.edgeStiffness = new ClothWeighted(Mathf.Clamp01(source.stretchingStiffness));
            settings.bendingStiffness = new ClothWeighted(Mathf.Clamp01(source.bendingStiffness));
            settings.damping = Mathf.Clamp01(source.damping);
            settings.friction = Mathf.Max(0, source.friction);
            settings.gravityScale = source.useGravity ? 1 : 0;
            settings.linearVelocityScale = Vector3.one * Mathf.Clamp01(source.worldVelocityScale);
            settings.useSelfCollisions = source.selfCollisionDistance > 0 && source.selfCollisionStiffness > 0;
            if (settings.useSelfCollisions) settings.selfCollisionThickness = source.selfCollisionDistance;
            settings.MarkChanged();
            EditorUtility.SetDirty(settings);
        }

        /// <summary>
        /// Shapes for the component's capsule colliders and sphere pairs. A pair becomes one
        /// tapered capsule fixed to its first sphere's transform.
        /// </summary>
        public static List<AgesClothShape> ShapesFromUnityCloth(UnityEngine.Cloth source)
        {
            var result = new List<AgesClothShape>();
            if (!source) return result;
            foreach (var capsule in source.capsuleColliders)
            {
                if (!capsule) continue;
                var shape = ShapeFor(capsule.gameObject);
                if (shape.CopyFrom(capsule)) result.Add(shape);
            }
            foreach (var pair in source.sphereColliders)
            {
                var first = pair.first ? pair.first : pair.second;
                if (!first) continue;
                var shape = ShapeFor(first.gameObject);
                shape.CopyFrom(first);
                var second = pair.first ? pair.second : null;
                if (second)
                {
                    var t = first.transform;
                    var end = t.InverseTransformPoint(second.transform.TransformPoint(second.center));
                    var axis = end - first.center;
                    var scale = t.lossyScale;
                    var other = second.transform.lossyScale;
                    shape.type = ClothShapeType.TaperedCapsule;
                    shape.center = (first.center + end) * 0.5f;
                    shape.length = axis.magnitude;
                    shape.rotation = Quaternion.FromToRotation(Vector3.up, axis.normalized).eulerAngles;
                    shape.endRadius = second.radius * Mathf.Abs(other.x) / Mathf.Max(1e-6f, Mathf.Abs(scale.x));
                    shape.MarkChanged();
                }
                result.Add(shape);
            }
            return result;
        }

        static AgesClothShape ShapeFor(GameObject go)
        {
            var shape = go.GetComponent<AgesClothShape>();
            if (!shape) return Undo.AddComponent<AgesClothShape>(go);
            Undo.RecordObject(shape, "Import Unity Cloth shapes");
            return shape;
        }

        /// <summary>
        /// Writes a vertex colour channel into a weight map on every sim LOD, times
        /// <paramref name="scale"/> (metres for distance maps, 1 otherwise).
        /// </summary>
        public static void FromVertexColors(AgesClothAsset asset, int channel, int target, float scale)
        {
            if (!asset) throw new ArgumentException("pick a cloth asset");
            var colors = asset.render.colors;
            if (colors.Length == 0) throw new InvalidOperationException("the mesh has no vertex colors");
            Undo.RecordObject(asset, "Import vertex colors");
            foreach (var lod in asset.lods)
            {
                var values = lod.GetOrAddMap(target, 0).values;
                for (int i = 0; i < values.Length; i++)
                {
                    float v = ClothBuilder.Channel(colors[Nearest(asset.render.positions, lod.positions[i])], channel) * scale;
                    values[i] = ClothPaint.IsDistance(target) ? Mathf.Max(0, v) : Mathf.Clamp01(v);
                }
            }
            EditorUtility.SetDirty(asset);
        }

        static int Nearest(Vector3[] positions, Vector3 p)
        {
            int best = 0;
            float d = float.MaxValue;
            for (int i = 0; i < positions.Length; i++)
            {
                float e = (positions[i] - p).sqrMagnitude;
                if (e < d)
                {
                    d = e;
                    best = i;
                }
            }
            return best;
        }

        [MenuItem("CONTEXT/Cloth/AGES/Convert To AGES Cloth")]
        static void Convert(MenuCommand command)
        {
            var source = (UnityEngine.Cloth)command.context;
            var smr = source.GetComponent<SkinnedMeshRenderer>();
            var options = ClothBuildOptions.Default;
            options.pin = ClothPinMode.None;
            string path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.ForObject(source, "Cloth"), source.name + "Cloth");
            var asset = CreateClothAssetWindow.Create(smr, options, ClothPreset.Default, path);
            try
            {
                FromUnityCloth(asset, asset.defaultSettings, source);
                var shapes = ShapesFromUnityCloth(source);
                AgesClothValidator.CookAndSave(asset);
                var cloth = smr.GetComponent<AgesCloth>();
                if (!cloth) cloth = Undo.AddComponent<AgesCloth>(smr.gameObject);
                cloth.asset = asset;
                foreach (var shape in shapes)
                    if (!cloth.shapes.Contains(shape))
                        cloth.shapes.Add(shape);
                EditorUtility.SetDirty(cloth);
                source.enabled = false;
                Debug.Log($"[ages] converted '{source.name}'. The Unity Cloth component is disabled; remove it when satisfied.", cloth);
            }
            catch (Exception e) when (e is ArgumentException || e is InvalidOperationException)
            {
                Debug.LogError("[ages] cloth import: " + e.Message, source);
            }
        }

        [MenuItem("CONTEXT/AgesClothAsset/AGES/Max Distance From Vertex Color (R)")]
        static void ColorsMenu(MenuCommand command)
        {
            var asset = (AgesClothAsset)command.context;
            FromVertexColors(asset, 0, AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 1);
            AgesClothValidator.CookAndSave(asset);
        }
    }
}
