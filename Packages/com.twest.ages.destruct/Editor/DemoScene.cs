// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.Physics;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Destruct.Editor
{
    /// <summary>Tools menu: a brick wall on a floor with a ball dropping onto it. Press Play.</summary>
    static class DemoScene
    {
        const string Folder = "Assets/AgesDestructDemo";

        [MenuItem("Tools/AGES/Destruction/Create Demo Scene")]
        static void Create()
        {
            var shader = Shader.Find("AGES/Destruction/Lit");
            if (shader == null)
            {
                Debug.LogError("[ages:destruct] the demo needs URP and the AGES/Destruction/Lit shader.");
                return;
            }
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
            if (!AssetDatabase.IsValidFolder(Folder)) AssetDatabase.CreateFolder("Assets", "AgesDestructDemo");

            var material = new Material(shader);
            AssetDatabase.CreateAsset(material, AssetDatabase.GenerateUniqueAssetPath(Folder + "/Wall.mat"));

            var collection = ScriptableObject.CreateInstance<DestructCollectionAsset>();
            collection.material = material;
            collection.recipe.steps[0] = new FractureStep
            {
                method = FractureMethod.Brick,
                brickSize = new Vector3(0.5f, 0.25f, 0.25f),
            };
            // The 5.9 default thresholds are for much heavier impacts than this ball's.
            collection.settings.thresholds = new[] { 600f };
            AssetDatabase.CreateAsset(collection, AssetDatabase.GenerateUniqueAssetPath(Folder + "/Wall.asset"));
            var mesh = Box(new Vector3(2f, 1.5f, 0.25f));
            AssetDatabase.AddObjectToAsset(mesh, collection);
            collection.sourceMesh = mesh;
            CollectionBuilder.Build(collection);

            var floor = new GameObject("Floor");
            floor.transform.position = new Vector3(0, -0.5f, 0);
            floor.AddComponent<AgesBoxCollider>().size = new Vector3(20, 1, 20);

            // Anchored: it stands still until something hits it.
            var wall = new GameObject("Wall");
            wall.transform.position = new Vector3(0, 0.75f, 0);
            var destructible = wall.AddComponent<AgesDestructible>();
            destructible.collection = collection;
            destructible.anchored = true;

            var ball = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            ball.name = "Ball";
            Object.DestroyImmediate(ball.GetComponent<UnityEngine.Collider>());
            ball.transform.position = new Vector3(0, 5, 0);
            ball.AddComponent<AgesSphereCollider>();
            var body = ball.AddComponent<AgesBody>();
            body.autoMass = false;
            body.mass = 500;

            EditorSceneManager.SaveScene(ball.scene, AssetDatabase.GenerateUniqueAssetPath(Folder + "/Demo.unity"));
            Selection.activeGameObject = wall;
        }

        // A closed box of `size` around the origin, from Unity's unit cube.
        static Mesh Box(Vector3 size)
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var source = cube.GetComponent<MeshFilter>().sharedMesh;
            var mesh = new Mesh
            {
                name = "Box",
                vertices = source.vertices.Select(v => Vector3.Scale(v, size)).ToArray(),
                normals = source.normals,
                uv = source.uv,
                triangles = source.triangles,
            };
            mesh.RecalculateBounds();
            Object.DestroyImmediate(cube);
            return mesh;
        }
    }
}
