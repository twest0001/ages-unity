// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Crowd.EditorTools
{
    /// <summary>
    /// Ready-made walking crowds, one click each (GameObject > AGES > Crowd): lane shapes cooked into a
    /// lane graph, a crowd world drawing capsule instances, and a spawner. Assets go to the AGES
    /// generated-files folder. Press Play to see them walk.
    /// </summary>
    public static class CrowdPresetMenus
    {
        public const string Package = "com.twest.ages.crowd";

        [MenuItem("GameObject/AGES/Crowd/Quiet Street", false, 40)]
        [AgesPreset(Package, "Crowd", "Quiet Street", Order = 0, Description = "A straight 80 m pavement with about 40 people strolling both ways.")]
        public static void QuietStreet() => Build("Quiet Street", 40, null,
            ("Street", false, new[] { new Vector3(-40, 0, 0), new Vector3(40, 0, 0) }));

        [MenuItem("GameObject/AGES/Crowd/City Block Loop", false, 41)]
        [AgesPreset(Package, "Crowd", "City Block Loop", Order = 1, Description = "A closed 40 m by 30 m loop round a block with about 160 people.")]
        public static void CityBlockLoop() => Build("City Block Loop", 160, null,
            ("Block", true, new[] { new Vector3(-20, 0, -15), new Vector3(-20, 0, 15), new Vector3(20, 0, 15), new Vector3(20, 0, -15) }));

        [MenuItem("GameObject/AGES/Crowd/Busy Crossing", false, 42)]
        [AgesPreset(Package, "Crowd", "Busy Crossing", Order = 2, Description = "The block loop with 250 people and a traffic light that stops them at one crossing every 8 seconds.")]
        public static void BusyCrossing() => Build("Busy Crossing", 250, "Crossing",
            // Lanes join only where streets meet in a straight line, so the block is a loop in three pieces.
            ("North", false, new[] { new Vector3(-20, 0, 0), new Vector3(-20, 0, 20), new Vector3(20, 0, 20), new Vector3(20, 0, 5) }),
            ("Crossing", false, new[] { new Vector3(20, 0, 5), new Vector3(20, 0, -5) }),
            ("South", false, new[] { new Vector3(20, 0, -5), new Vector3(20, 0, -20), new Vector3(-20, 0, -20), new Vector3(-20, 0, 0) }));

        static T Asset<T>(string name) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            AgesPaths.Create(asset, AgesPaths.Shared("Crowd"), name);
            return asset;
        }

        static void Build(string name, int count, string gated, params (string name, bool closed, Vector3[] points)[] streets)
        {
            var root = new GameObject(name);
            var view = SceneView.lastActiveSceneView;
            if (view != null) root.transform.position = new Vector3(view.pivot.x, 0f, view.pivot.z);
            Undo.RegisterCreatedObjectUndo(root, "Add " + name);

            var profile = Asset<LaneProfile>(name + " Profile");
            var type = Asset<CrowdAgentType>(name + " Walker");
            var graph = Asset<LaneGraphAsset>(name + " Graph");

            var builder = new GameObject("Lane Graph").AddComponent<LaneGraphBuilder>();
            builder.transform.SetParent(root.transform, false);
            builder.output = graph;
            LaneShape gateShape = null;
            foreach (var street in streets)
            {
                var shape = new GameObject(street.name).AddComponent<LaneShape>();
                shape.transform.SetParent(builder.transform, false);
                shape.profile = profile;
                shape.closed = street.closed;
                shape.points = new List<LaneShape.Point>();
                foreach (var p in street.points) shape.points.Add(new LaneShape.Point { position = p });
                if (street.name == gated) gateShape = shape;
            }
            builder.Cook();

            var world = new GameObject("Crowd World").AddComponent<CrowdWorld>();
            world.transform.SetParent(root.transform, false);
            world.graph = graph;
            world.capacity = Mathf.Max(256, count * 2);
            var spawner = world.gameObject.AddComponent<CrowdSpawner>();
            spawner.world = world;
            spawner.agentType = type;
            spawner.count = count;
            var presenter = world.gameObject.AddComponent<CrowdPresenter>();
            presenter.world = world;
            var capsule = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            presenter.instanceMesh = capsule.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(capsule);
            var pipeline = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline;
            var material = new Material(pipeline != null && pipeline.defaultShader != null ? pipeline.defaultShader : Shader.Find("Standard")) { enableInstancing = true };
            material.color = new Color(0.85f, 0.62f, 0.4f);
            if (material.HasProperty("_BaseColor")) material.SetColor("_BaseColor", material.color);
            AgesPaths.Create(material, AgesPaths.Shared("Crowd"), name + " Walker", "mat");
            presenter.instanceMaterial = material;
            presenter.instanceScale = Vector3.one * 0.85f; // Unity's capsule is 2 m tall and centred
            presenter.instanceOffset = new Vector3(0, 0.85f, 0);
            type.representation = new[] { CrowdRepresentation.Instance, CrowdRepresentation.Instance, CrowdRepresentation.Instance, CrowdRepresentation.None };
            EditorUtility.SetDirty(type);

            if (gateShape != null)
            {
                var light = new GameObject("Traffic Light").AddComponent<LaneGate>();
                light.transform.SetParent(root.transform, false);
                light.world = world;
                light.builder = builder;
                light.shape = gateShape;
                light.cycle = 8;
            }
            AssetDatabase.SaveAssets();
            Selection.activeGameObject = root;
        }
    }
}
