// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Crowd.EditorTools
{
    /// <summary>Builds the sample scene: a loop of streets round a block, a gated crossing and a player obstacle.</summary>
    public static class CrowdSample
    {
        const string Folder = "Assets/AgesSamples/Crowd";

        [MenuItem("Window/AGES/Crowd/Create Sample Scene")]
        public static void Create()
        {
            if (!AssetDatabase.IsValidFolder("Assets/AgesSamples")) AssetDatabase.CreateFolder("Assets", "AgesSamples");
            if (!AssetDatabase.IsValidFolder(Folder)) AssetDatabase.CreateFolder("Assets/AgesSamples", "Crowd");
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);

            var profile = Asset<LaneProfile>("Sidewalk");
            var type = Asset<CrowdAgentType>("Walker");
            var graph = Asset<LaneGraphAsset>("Streets");

            var builder = new GameObject("Lane Graph").AddComponent<LaneGraphBuilder>();
            builder.output = graph;
            // Lanes meet only where streets join in a straight line (junction shapes are not
            // available yet), so the block is one loop in three pieces with straight joins.
            Street(builder, profile, "North", new Vector3(-20, 0, 0), new Vector3(-20, 0, 20),
                   new Vector3(20, 0, 20), new Vector3(20, 0, 5));
            var crossing = Street(builder, profile, "Crossing", new Vector3(20, 0, 5), new Vector3(20, 0, -5));
            Street(builder, profile, "South", new Vector3(20, 0, -5), new Vector3(20, 0, -20),
                   new Vector3(-20, 0, -20), new Vector3(-20, 0, 0));
            builder.Cook();

            var world = new GameObject("Crowd World").AddComponent<CrowdWorld>();
            world.graph = graph;
            world.capacity = 2000;
            var spawner = world.gameObject.AddComponent<CrowdSpawner>();
            spawner.world = world;
            spawner.agentType = type;
            spawner.count = 250; // about 300 m of lane

            var presenter = world.gameObject.AddComponent<CrowdPresenter>();
            presenter.world = world;
            var capsule = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            presenter.instanceMesh = capsule.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(capsule);
            var material = new Material(Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard")) { enableInstancing = true };
            AssetDatabase.CreateAsset(material, Folder + "/Walker.mat");
            presenter.instanceMaterial = material;
            presenter.instanceScale = Vector3.one * 0.8f; // Unity's capsule is 2 m tall, centred
            presenter.instanceOffset = new Vector3(0, 0.8f, 0);
            // Until there are character prefabs every level draws instances.
            type.representation = new[] { CrowdRepresentation.Instance, CrowdRepresentation.Instance, CrowdRepresentation.Instance, CrowdRepresentation.None };
            EditorUtility.SetDirty(type);

            var gate = new GameObject("Traffic Light").AddComponent<LaneGate>();
            gate.world = world;
            gate.builder = builder;
            gate.shape = crossing;
            gate.cycle = 8;

            var player = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            player.name = "Player (move me)";
            player.transform.position = new Vector3(0, 1, 0);
            player.AddComponent<CrowdObstacle>();

            if (Camera.main != null)
            {
                Camera.main.transform.SetPositionAndRotation(new Vector3(0, 30, -40), Quaternion.Euler(38, 0, 0));
                Camera.main.gameObject.AddComponent<CrowdViewer>();
            }

            AssetDatabase.SaveAssets();
            EditorSceneManager.SaveScene(scene, Folder + "/CrowdSample.unity");
        }

        static T Asset<T>(string name) where T : ScriptableObject
        {
            string path = Folder + "/" + name + ".asset";
            var asset = AssetDatabase.LoadAssetAtPath<T>(path);
            if (asset != null) return asset;
            asset = ScriptableObject.CreateInstance<T>();
            AssetDatabase.CreateAsset(asset, path);
            return asset;
        }

        static LaneShape Street(LaneGraphBuilder builder, LaneProfile profile, string name, params Vector3[] points)
        {
            var shape = new GameObject(name).AddComponent<LaneShape>();
            shape.transform.SetParent(builder.transform, false);
            shape.profile = profile;
            shape.points = new List<LaneShape.Point>();
            foreach (var p in points) shape.points.Add(new LaneShape.Point { position = p });
            return shape;
        }
    }
}
