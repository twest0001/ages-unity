// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Destruct;
using Ages.Destruct.Editor;
using Ages.EditorTools;
using Ages.Physics;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Samples.Destruction.Editor
{
    /// <summary>
    /// The one batch run: -executeMethod Ages.Samples.Destruction.Editor.DestructShowcaseRun.Run
    /// (graphics, no -quit). Checks the bindings and the validator, builds the showcase scene,
    /// enters Play mode and lets it record into $AGES_VIDEO_DIR.
    /// </summary>
    public static class DestructShowcaseRun
    {
        const string Folder = "Assets/AgesSamples/Destruction/Generated";

        public static void Run()
        {
            string output = BindingLayoutCheck.Run("python3", "scripts/gen_bindings.py --check", Ages.SystemPaths.ProjectRoot, out int code);
            var layout = BindingLayoutCheck.Check();
            bool ok = code == 0 && layout.Problems.Count == 0 && layout.Structs > 0;
            Debug.Log((ok ? "AGES-PASS" : "AGES-FAIL") + $" destruct bindings: {output.Trim().Replace("\n", "; ")}; " +
                      $"{layout.Structs} structs, {layout.Fields} fields {string.Join("; ", layout.Problems)}");
            if (DestructValidation.Checks() != 0 || !ok) Debug.LogError("AGES-FAIL destruct: checks failed, see above");
            Build();
            EditorApplication.EnterPlaymode();
        }

        static void Build()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            if (!AssetDatabase.IsValidFolder(Folder)) AssetDatabase.CreateFolder("Assets/AgesSamples/Destruction", "Generated");

            var camera = new GameObject("Camera").AddComponent<Camera>();
            camera.fieldOfView = 40;
            camera.transform.position = new Vector3(0, 3.3f, -10.6f);
            camera.transform.LookAt(new Vector3(0, 1.1f, 0));
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.55f, 0.68f, 0.82f);
            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.3f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(48, 32, 0);
            RenderSettings.ambientMode = UnityEngine.Rendering.AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.45f, 0.47f, 0.52f);

            new GameObject("AGES Destruction World").AddComponent<AgesDestructionWorld>().breakingMomentumKeep = 0.85f;

            var floor = Solid(PrimitiveType.Cube, "Floor", new Color(0.42f, 0.43f, 0.45f));
            floor.transform.position = new Vector3(0, -0.5f, 0);
            floor.transform.localScale = new Vector3(60, 1, 60);
            floor.AddComponent<AgesBoxCollider>();

            var wall = Collection("Wall", new Vector3(2.8f, 1.8f, 0.3f), Color32(0xB0502F), Color32(0xE8B48C),
                new[] { 300f }, 1f, 2500,
                new FractureStep { method = FractureMethod.Brick, brickSize = new Vector3(0.4f, 0.2f, 0.3f) });
            var block = Collection("Block", new Vector3(1.4f, 1.4f, 1.4f), Color32(0x2F6FB0), Color32(0xBFD8F0),
                new[] { 2500f, 700f }, 0.5f, 900,
                new FractureStep { method = FractureMethod.Voronoi, pieces = 60, seed = 4 },
                new FractureStep { kind = FractureStepKind.Cluster, clusters = 6, seed = 4 });
            var pane = Collection("Pane", new Vector3(2.5f, 2.4f, 0.14f), Color32(0x2E9A74), Color32(0xD2F2E4),
                new[] { 400f }, 0.2f, 2000,
                new FractureStep
                {
                    method = FractureMethod.Radial, center = new Vector3(0, 0.1f, 0), axis = Vector3.forward,
                    radius = 1.7f, radialSteps = 6, angularSteps = 12, jitter = 0.15f, seed = 3,
                });
            // Rubble of the block and the pane is cleared away once it comes to rest.
            foreach (var c in new[] { block, pane })
            {
                c.settings.removeOnSleep = true;
                c.settings.sleepTime = new Vector2(1.5f, 4);
                c.settings.removalDuration = new Vector2(1, 2);
                CollectionBuilder.Build(c);
                EditorUtility.SetDirty(c);
            }
            AssetDatabase.SaveAssets();

            var show = new GameObject("Showcase").AddComponent<DestructShowcase>();
            show.view = camera;
            show.sun = sun;
            show.wall = Place("Wall", wall, new Vector3(-4, 0.9f, 0), true);
            show.block = Place("Block", block, new Vector3(0, 4.3f, 0), false);
            show.block.transform.rotation = Quaternion.Euler(18, 25, 12);
            show.block.gameObject.SetActive(false);
            show.pane = Place("Pane", pane, new Vector3(4, 1.2f, 0), true);

            var ball = Solid(PrimitiveType.Sphere, "Ball", new Color(0.12f, 0.12f, 0.14f));
            ball.transform.position = new Vector3(-6.2f, 1.2f, -4.5f);
            ball.transform.localScale = Vector3.one * 0.7f;
            ball.AddComponent<AgesSphereCollider>();
            var body = ball.AddComponent<AgesBody>();
            body.autoMass = false;
            body.mass = 600;
            body.speculativeContacts = false;
            body.initialVelocity = new Vector3(4.6f, 2.0f, 9);
            ball.SetActive(false);
            show.ball = ball;

            var blast = new GameObject("Blast").AddComponent<AgesDestructionField>();
            blast.transform.position = new Vector3(4, 1.3f, 0.35f);
            blast.radius = 1.8f;
            blast.strain = 100000;
            blast.impulse = 160;
            show.blast = blast;

            EditorSceneManager.SaveScene(show.gameObject.scene, Folder + "/Showcase.unity");
        }

        static Color Color32(int rgb) => new Color32((byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb, 255);

        static GameObject Solid(PrimitiveType type, string name, Color color)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<UnityEngine.Collider>());
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            material.SetColor("_BaseColor", color);
            material.SetFloat("_Smoothness", 0.15f);
            AssetDatabase.CreateAsset(material, $"{Folder}/{name}.mat");
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
            return go;
        }

        static AgesDestructible Place(string name, DestructCollectionAsset collection, Vector3 position, bool anchored)
        {
            var go = new GameObject(name);
            go.SetActive(false);
            go.transform.position = position;
            var d = go.AddComponent<AgesDestructible>();
            d.collection = collection;
            // Anchoring here comes from the anchor fields the showcase applies.
            d.anchored = false;
            go.SetActive(true);
            return d;
        }

        static DestructCollectionAsset Collection(string name, Vector3 size, Color outside, Color inside,
            float[] thresholds, float breakFactor, float density, params FractureStep[] steps)
        {
            var shader = Shader.Find("AGES/Destruction/Lit");
            Material Make(string suffix, Color color)
            {
                var m = new Material(shader);
                m.SetColor("_BaseColor", color);
                AssetDatabase.CreateAsset(m, $"{Folder}/{name}{suffix}.mat");
                return m;
            }
            var collection = ScriptableObject.CreateInstance<DestructCollectionAsset>();
            collection.material = Make("", outside);
            collection.interiorMaterial = Make("Cut", inside);
            collection.recipe.steps = steps.ToList();
            collection.settings.thresholds = thresholds;
            collection.settings.breakFactor = breakFactor;
            collection.settings.density = density;
            AssetDatabase.CreateAsset(collection, $"{Folder}/{name}.asset");
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var source = cube.GetComponent<MeshFilter>().sharedMesh;
            var mesh = new Mesh
            {
                name = name,
                vertices = source.vertices.Select(v => Vector3.Scale(v, size)).ToArray(),
                normals = source.normals,
                uv = source.uv,
                triangles = source.triangles,
            };
            mesh.RecalculateBounds();
            Object.DestroyImmediate(cube);
            AssetDatabase.AddObjectToAsset(mesh, collection);
            collection.sourceMesh = mesh;
            CollectionBuilder.Build(collection);
            EditorUtility.SetDirty(collection);
            return collection;
        }
    }
}
