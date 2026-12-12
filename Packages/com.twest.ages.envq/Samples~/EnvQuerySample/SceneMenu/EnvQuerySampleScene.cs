// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Envq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Samples.EnvQueries
{
    /// <summary>Builds the sample scene: an arena with cover walls, a querier that hides and a moving threat.</summary>
    public static class EnvQuerySampleScene
    {
        [MenuItem("Tools/AGES/Environment Queries/Create Sample Scene")]
        public static void Create()
        {
            if (!EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo()) return;
            var scene = EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects);
            var rig = Build(out var world, out var querier, out var threat);
            var agent = querier.gameObject.AddComponent<SampleAgent>();
            agent.world = world;
            agent.threat = threat.transform;
            var camera = Camera.main;
            if (camera != null) camera.transform.SetPositionAndRotation(new Vector3(0, 30, -24), Quaternion.Euler(52, 0, 0));
            string folder = AgesPaths.Ensure(AgesPaths.Shared("EnvQuery"));
            EditorSceneManager.SaveScene(scene, AgesPaths.Unique(folder, "EnvQuerySample", "unity"));
            Selection.activeGameObject = rig;
            Debug.Log("[ages] Environment Queries sample scene created. Press Play: the querier hides from the threat.");
        }

        /// <summary>The arena, a query world and two capsule agents (team 1 and team 2), parented under one root.</summary>
        public static GameObject Build(out AgesQueryWorld world, out AgesQueryEntity querier, out AgesQueryEntity threat)
        {
            var root = new GameObject("Env Query Sample");
            var arena = new GameObject("Arena").AddComponent<SampleArena>();
            arena.transform.SetParent(root.transform, false);
            arena.Populate();
            arena.Build();
            world = new GameObject("Query World").AddComponent<AgesQueryWorld>();
            world.transform.SetParent(root.transform, false);
            querier = Agent(root.transform, "Querier", new Vector3(0, 0, 0), 1);
            threat = Agent(root.transform, "Threat", new Vector3(0, 0, 14), 2);
            Physics.SyncTransforms();
            return root;
        }

        public static AgesQueryEntity Agent(Transform parent, string name, Vector3 at, int team)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            go.name = name;
            go.transform.SetParent(parent, false);
            go.transform.position = at + Vector3.up;
            // The transform is the capsule's middle: sight aims a little above it.
            var e = go.AddComponent<AgesQueryEntity>();
            e.team = team;
            e.sightOffset = new Vector3(0, 0.5f, 0);
            e.RefreshColliders();
            return e;
        }
    }
}
