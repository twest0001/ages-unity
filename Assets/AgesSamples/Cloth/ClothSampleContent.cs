// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Cloth.Samples
{
    /// <summary>The procedural character of the sample: a few bones with capsule limbs.</summary>
    public sealed class SampleCharacter
    {
        public Transform Root, Hips, Spine, Head, ThighL, ShinL, ThighR, ShinR;

        public static SampleCharacter Create(Transform parent, string name, Vector3 position, bool legs = true)
        {
            var c = new SampleCharacter { Root = Node(parent, name, position) };
            c.Hips = Node(c.Root, "hips", new Vector3(0, 0.95f, 0));
            c.Spine = Node(c.Hips, "spine", new Vector3(0, 0.1f, 0));
            c.Head = Node(c.Spine, "head", new Vector3(0, 0.55f, 0));
            if (!legs)
            {
                // A bare stand for the flag and the curtain rail: a thin pole, nothing to collide with.
                Visual(PrimitiveType.Cylinder, c.Root, new Vector3(0, 0.2f, 0)).localScale = new Vector3(0.06f, 1.4f, 0.06f);
                return c;
            }
            Limb(c.Spine, new Vector3(0, 0.22f, 0), 0.15f, 0.2f);
            Ball(c.Head, new Vector3(0, 0.1f, 0), 0.11f);
            c.ThighL = Node(c.Hips, "thigh_l", new Vector3(-0.11f, 0, 0));
            c.ThighR = Node(c.Hips, "thigh_r", new Vector3(0.11f, 0, 0));
            c.ShinL = Node(c.ThighL, "shin_l", new Vector3(0, -0.45f, 0));
            c.ShinR = Node(c.ThighR, "shin_r", new Vector3(0, -0.45f, 0));
            foreach (var leg in new[] { c.ThighL, c.ThighR, c.ShinL, c.ShinR })
                Limb(leg, new Vector3(0, -0.22f, 0), 0.075f, 0.34f);
            return c;
        }

        static Transform Node(Transform parent, string name, Vector3 local)
        {
            var go = new GameObject(name);
            go.transform.SetParent(parent, false);
            go.transform.localPosition = local;
            return go.transform;
        }

        static void Limb(Transform bone, Vector3 center, float radius, float length)
        {
            var visual = Visual(PrimitiveType.Capsule, bone, center);
            visual.localScale = new Vector3(radius * 2, (length + 2 * radius) * 0.5f, radius * 2);
            var shape = bone.gameObject.AddComponent<AgesClothShape>();
            shape.type = ClothShapeType.Capsule;
            shape.center = center;
            shape.radius = radius;
            shape.length = length;
        }

        static void Ball(Transform bone, Vector3 center, float radius)
        {
            Visual(PrimitiveType.Sphere, bone, center).localScale = Vector3.one * (radius * 2);
            var shape = bone.gameObject.AddComponent<AgesClothShape>();
            shape.type = ClothShapeType.Sphere;
            shape.center = center;
            shape.radius = radius;
        }

        static Transform Visual(PrimitiveType type, Transform parent, Vector3 local)
        {
            var go = GameObject.CreatePrimitive(type);
            Object.DestroyImmediate(go.GetComponent<Collider>()); // the cloth shapes collide, not PhysX
            go.transform.SetParent(parent, false);
            go.transform.localPosition = local;
            return go.transform;
        }

        /// <summary>Legs swinging; <paramref name="phase"/> in radians.</summary>
        public void Walk(float phase, float swing)
        {
            if (!ThighL) return;
            float s = Mathf.Sin(phase) * swing;
            ThighL.localRotation = Quaternion.Euler(s, 0, 0);
            ThighR.localRotation = Quaternion.Euler(-s, 0, 0);
            ShinL.localRotation = Quaternion.Euler(Mathf.Max(0, -s) * 0.8f, 0, 0);
            ShinR.localRotation = Quaternion.Euler(Mathf.Max(0, s) * 0.8f, 0, 0);
        }

        /// <summary>Run round a circle, with a jump every few seconds.</summary>
        public void Run(float time, Vector3 centre, float radius, float speed)
        {
            float angle = time * speed / radius;
            float jump = Mathf.Max(0, Mathf.Sin(time * 2.1f) - 0.8f) * 2.5f;
            var position = centre + new Vector3(Mathf.Cos(angle) * radius, jump, Mathf.Sin(angle) * radius);
            var forward = new Vector3(-Mathf.Sin(angle), 0, Mathf.Cos(angle));
            Root.SetPositionAndRotation(position, Quaternion.LookRotation(forward, Vector3.up));
            Walk(time * 8, 35);
        }
    }

    /// <summary>Procedural skinned meshes.</summary>
    public static class SampleMeshes
    {
        /// <summary>
        /// A skinned grid. <paramref name="point"/> maps (u, v) in [0,1]² to the character's space;
        /// every vertex follows one bone. Both windings are not needed: the sample material is two-sided.
        /// </summary>
        public static SkinnedMeshRenderer Grid(Transform character, string name, Transform bone, int columns, int rows,
            System.Func<float, float, Vector3> point, Color color)
        {
            var go = new GameObject(name);
            go.transform.SetParent(character, false);

            var vertices = new Vector3[columns * rows];
            var uv = new Vector2[vertices.Length];
            var weights = new BoneWeight[vertices.Length];
            for (int r = 0; r < rows; r++)
                for (int c = 0; c < columns; c++)
                {
                    int i = r * columns + c;
                    float u = c / (columns - 1f), v = r / (rows - 1f);
                    vertices[i] = point(u, v);
                    uv[i] = new Vector2(u, v);
                    weights[i] = new BoneWeight { boneIndex0 = 0, weight0 = 1 };
                }
            var indices = new List<int>();
            for (int r = 0; r + 1 < rows; r++)
                for (int c = 0; c + 1 < columns; c++)
                {
                    int a = r * columns + c, b = a + 1, d = a + columns, e = d + 1;
                    // Alternate the diagonal so the cloth has no preferred shear direction.
                    if (((r + c) & 1) == 0) indices.AddRange(new[] { a, b, d, b, e, d });
                    else indices.AddRange(new[] { a, b, e, a, e, d });
                }
            var mesh = new Mesh { name = name, hideFlags = HideFlags.DontSave };
            mesh.vertices = vertices;
            mesh.uv = uv;
            mesh.triangles = indices.ToArray();
            mesh.boneWeights = weights;
            mesh.bindposes = new[] { bone.worldToLocalMatrix * go.transform.localToWorldMatrix };
            mesh.RecalculateNormals();
            mesh.RecalculateTangents();
            mesh.RecalculateBounds();

            var smr = go.AddComponent<SkinnedMeshRenderer>();
            smr.sharedMesh = mesh;
            smr.bones = new[] { bone };
            smr.rootBone = bone;
            smr.sharedMaterial = Material(color);
            return smr;
        }

        static Material Material(Color color)
        {
            var pipeline = GraphicsSettings.currentRenderPipeline;
            var source = pipeline ? pipeline.defaultMaterial : null;
            var material = source ? new Material(source) : new Material(Shader.Find("Standard"));
            material.hideFlags = HideFlags.DontSave;
            material.color = color;
            if (material.HasProperty("_Cull")) material.SetFloat("_Cull", 0); // two-sided
            return material;
        }
    }
}
