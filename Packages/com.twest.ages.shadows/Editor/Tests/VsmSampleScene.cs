// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Builds the VsmTest scene: a 200 m ground, a field of virtual-geometry patches,
// a static, a spinning and a skinned mesh caster, one sun and two cameras.
//   -executeMethod Ages.Shadows.Editor.Tests.VsmSampleScene.Build
using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using VirtualGeometry;

namespace Ages.Shadows.Editor.Tests
{
    public static class VsmSampleScene
    {
        public const string Folder = "Assets/AgesVsmTest";
        public const string ScenePath = Folder + "/VsmTest.unity";

        public const string Ground = "Ground", StaticCube = "Static Cube", Spinner = "Spinning Caster",
                            Skinned = "Skinned Caster", Bone = "Bone 1", Sun = "Sun", MainCamera = "Main Camera",
                            TopCamera = "Top Camera";

        [MenuItem("Tools/AGES/Virtual Shadow Maps/Build Test Scene")]
        public static void Build()
        {
            Directory.CreateDirectory(Folder);
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var grey = Material("Ground", new Color(0.75f, 0.74f, 0.7f));
            var red = Material("Caster", new Color(0.8f, 0.35f, 0.25f));

            var ground = Primitive(PrimitiveType.Plane, Ground, grey, Vector3.zero);
            ground.transform.localScale = Vector3.one * 20; // 200 m
            GameObjectUtility.SetStaticEditorFlags(ground, StaticEditorFlags.BatchingStatic);

            var cube = Primitive(PrimitiveType.Cube, StaticCube, red, new Vector3(-3, 1, 2));
            cube.transform.localScale = new Vector3(2, 2, 2);
            GameObjectUtility.SetStaticEditorFlags(cube, StaticEditorFlags.BatchingStatic);

            var spinner = Primitive(PrimitiveType.Cube, Spinner, red, new Vector3(3, 1.6f, 2));
            spinner.transform.localScale = new Vector3(2.5f, 0.4f, 0.4f);
            Motion(spinner, new Vector3(0, 45, 0), 0, 0);

            Skin(red, new Vector3(0, 0, -3));
            VgField(new Vector3(0, 0.6f, 8));

            var sunGo = new GameObject(Sun);
            var sun = sunGo.AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.shadows = LightShadows.Soft;
            sun.intensity = 1.2f;
            sunGo.transform.rotation = Quaternion.Euler(50, -30, 0);
            sunGo.AddComponent<AgesShadowLight>();
            RenderSettings.sun = sun;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.25f, 0.27f, 0.32f);

            var main = Camera(MainCamera, new Vector3(0, 9, -12), Quaternion.Euler(35, 0, 0));
            main.tag = "MainCamera";
            Motion(main.gameObject, Vector3.zero, 0, 4);
            var top = Camera(TopCamera, new Vector3(0, 30, 2), Quaternion.Euler(90, 0, 0));
            top.orthographic = true;
            top.orthographicSize = 14;
            top.enabled = false;

            cube.AddComponent<AgesShadowCaster>().invalidation = AgesVsmInvalidation.Static;
            EditorSceneManager.SaveScene(scene, ScenePath);
            AssetDatabase.SaveAssets();
            Debug.Log($"[ages] built {ScenePath}");
        }

        public static Material Material(string name, Color color)
        {
            string path = $"{Folder}/{name}.mat";
            var m = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (m != null) return m;
            m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { color = color };
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", 0.1f);
            AssetDatabase.CreateAsset(m, path);
            return m;
        }

        static GameObject Primitive(PrimitiveType type, string name, Material m, Vector3 at)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.position = at;
            go.GetComponent<MeshRenderer>().sharedMaterial = m;
            return go;
        }

        static Camera Camera(string name, Vector3 at, Quaternion rotation)
        {
            var go = new GameObject(name);
            go.transform.SetPositionAndRotation(at, rotation);
            var c = go.AddComponent<Camera>();
            c.clearFlags = CameraClearFlags.SolidColor;
            c.backgroundColor = new Color(0.5f, 0.6f, 0.75f);
            c.farClipPlane = 500;
            return c;
        }

        static void Motion(GameObject go, Vector3 spin, float bend, float loop)
        {
            var type = Type.GetType("AgesVsmTest.AgesVsmTestMotion, AgesVsmTest");
            if (type == null) return;
            var c = go.AddComponent(type);
            var so = new SerializedObject(c);
            so.FindProperty("spin").vector3Value = spin;
            so.FindProperty("bend").floatValue = bend;
            so.FindProperty("loopRadius").floatValue = loop;
            so.ApplyModifiedPropertiesWithoutUndo();
        }

        // A square column of two segments, the upper one skinned to a second bone.
        static void Skin(Material m, Vector3 at)
        {
            var root = new GameObject(Skinned);
            root.transform.position = at;
            var bone0 = new GameObject("Bone 0").transform;
            bone0.SetParent(root.transform, false);
            var bone1 = new GameObject(Bone).transform;
            bone1.SetParent(bone0, false);
            bone1.localPosition = new Vector3(0, 1.5f, 0);

            var verts = new List<Vector3>();
            var weights = new List<BoneWeight>();
            var tris = new List<int>();
            const int rings = 9;
            const float h = 3, w = 0.3f;
            var corners = new[] { new Vector2(-w, -w), new Vector2(w, -w), new Vector2(w, w), new Vector2(-w, w) };
            for (int r = 0; r < rings; r++)
            {
                float y = h * r / (rings - 1);
                float upper = Mathf.Clamp01((y - 1.2f) / 0.6f);
                for (int side = 0; side < 4; side++)
                    foreach (var c in new[] { corners[side], corners[(side + 1) % 4] })
                    {
                        verts.Add(new Vector3(c.x, y, c.y));
                        weights.Add(new BoneWeight { boneIndex0 = 0, weight0 = 1 - upper, boneIndex1 = 1, weight1 = upper });
                    }
            }
            for (int r = 0; r < rings - 1; r++)
                for (int side = 0; side < 4; side++)
                {
                    int a = r * 8 + side * 2, b = a + 1, c = a + 8, d = c + 1;
                    tris.AddRange(new[] { a, c, b, b, c, d });
                }
            int cap = verts.Count;
            foreach (var c in corners)
            {
                verts.Add(new Vector3(c.x, h, c.y));
                weights.Add(new BoneWeight { boneIndex0 = 1, weight0 = 1 });
            }
            tris.AddRange(new[] { cap, cap + 3, cap + 2, cap, cap + 2, cap + 1 });

            var mesh = new Mesh { name = "SkinnedColumn" };
            mesh.SetVertices(verts);
            mesh.SetTriangles(tris, 0);
            mesh.boneWeights = weights.ToArray();
            mesh.bindposes = new[]
            {
                bone0.worldToLocalMatrix * root.transform.localToWorldMatrix,
                bone1.worldToLocalMatrix * root.transform.localToWorldMatrix,
            };
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            AssetDatabase.CreateAsset(mesh, Folder + "/SkinnedColumn.asset");

            var smr = root.AddComponent<SkinnedMeshRenderer>();
            smr.sharedMesh = mesh;
            smr.bones = new[] { bone0, bone1 };
            smr.rootBone = bone0;
            smr.sharedMaterial = m;
            smr.updateWhenOffscreen = true;
            Motion(bone1.gameObject, Vector3.zero, 45, 0);
        }

        static void VgField(Vector3 at)
        {
            var asset = VGStubMeshFactory.CreateTerrainDag(4, 3f, 0.4f);
            AssetDatabase.CreateAsset(asset, Folder + "/VgPatch.asset");
            var field = new GameObject("VG Field").transform;
            field.position = at;
            for (int z = 0; z < 2; z++)
                for (int x = -2; x <= 2; x++)
                {
                    var go = new GameObject($"Patch {x} {z}");
                    go.transform.SetParent(field, false);
                    go.transform.localPosition = new Vector3(x * 4.5f, (x + z) % 2 == 0 ? 0 : 0.8f, z * 4.5f);
                    go.SetActive(false);
                    var r = go.AddComponent<VirtualGeometryRenderer>();
                    r.mesh = asset;
                    r.baseColor = new Color(0.35f, 0.6f, 0.4f);
                    go.SetActive(true);
                }
        }

        /// <summary>The finest cut of a virtual-geometry asset as a Unity mesh (reference colliders).</summary>
        public static Mesh LeafMesh(VGMeshAsset asset)
        {
            var verts = new List<Vector3>();
            var tris = new List<int>();
            foreach (var c in asset.clusters)
            {
                if (c.LodLevel != 0) continue;
                int first = verts.Count;
                for (int v = 0; v < c.VertexCount; v++) verts.Add(asset.vertices[c.vertexOffset + v].position);
                for (int t = 0; t < c.TriangleCount; t++)
                {
                    uint tri = asset.triangles[c.triangleOffset + t];
                    tris.Add(first + (int)(tri & 0xFF));
                    tris.Add(first + (int)((tri >> 8) & 0xFF));
                    tris.Add(first + (int)((tri >> 16) & 0xFF));
                }
            }
            var mesh = new Mesh { indexFormat = IndexFormat.UInt32 };
            mesh.SetVertices(verts);
            mesh.SetTriangles(tris, 0);
            return mesh;
        }
    }
}
