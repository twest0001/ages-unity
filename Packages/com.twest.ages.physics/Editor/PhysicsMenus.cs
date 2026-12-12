// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Physics.EditorTools
{
    /// <summary>GameObject > AGES > Physics: ready-made objects.</summary>
    static class PhysicsMenus
    {
        const string Root = "GameObject/AGES/Physics/";

        static GameObject Create(MenuCommand command, string name, PrimitiveType? visual = null)
        {
            var go = visual.HasValue ? GameObject.CreatePrimitive(visual.Value) : new GameObject(name);
            go.name = name;
            // The primitive's Unity collider would put the object in both worlds.
            foreach (var c in go.GetComponents<UnityEngine.Collider>()) Object.DestroyImmediate(c);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            if (command.context == null && SceneView.lastActiveSceneView != null)
                go.transform.position = SceneView.lastActiveSceneView.pivot;
            Selection.activeGameObject = go;
            return go;
        }

        static GameObject Body<T>(MenuCommand command, string name, PrimitiveType visual) where T : AgesCollider
        {
            var go = Create(command, name, visual);
            Undo.AddComponent<AgesBody>(go);
            Undo.AddComponent<T>(go);
            return go;
        }

        [MenuItem(Root + "Physics World", false, 10)]
        static void World(MenuCommand c) => Undo.AddComponent<AgesPhysicsWorld>(Create(c, "AGES Physics World"));

        [MenuItem(Root + "Box Body", false, 21)]
        static void Box(MenuCommand c) => Body<AgesBoxCollider>(c, "AGES Box", PrimitiveType.Cube);

        [MenuItem(Root + "Sphere Body", false, 22)]
        static void Sphere(MenuCommand c) => Body<AgesSphereCollider>(c, "AGES Sphere", PrimitiveType.Sphere);

        [MenuItem(Root + "Capsule Body", false, 23)]
        static void Capsule(MenuCommand c) => Body<AgesCapsuleCollider>(c, "AGES Capsule", PrimitiveType.Capsule);

        [MenuItem(Root + "Convex Body", false, 24)]
        static void Convex(MenuCommand c)
        {
            var go = Create(c, "AGES Convex", PrimitiveType.Cylinder);
            Undo.AddComponent<AgesBody>(go);
            var hull = Undo.AddComponent<AgesConvexCollider>(go);
            hull.mesh = go.GetComponent<MeshFilter>().sharedMesh;
        }

        [MenuItem(Root + "Static Floor", false, 30)]
        static void Floor(MenuCommand c)
        {
            var go = Create(c, "AGES Floor", PrimitiveType.Cube);
            go.transform.localScale = new Vector3(20, 1, 20);
            go.transform.position += Vector3.down * 0.5f;
            Undo.AddComponent<AgesBoxCollider>(go);
        }

        [MenuItem(Root + "Static Terrain Collider on Selected Terrain", false, 31)]
        static void Terrain()
        {
            var go = Selection.activeGameObject;
            var terrain = go != null ? go.GetComponent<Terrain>() : null;
            if (terrain == null) return;
            var collider = Undo.AddComponent<AgesTerrainCollider>(go);
            collider.terrain = terrain.terrainData;
        }

        [MenuItem(Root + "Static Terrain Collider on Selected Terrain", true)]
        static bool TerrainValid() => Selection.activeGameObject != null && Selection.activeGameObject.GetComponent<Terrain>() != null;

        [MenuItem(Root + "Hinge Door", false, 40)]
        static void Door(MenuCommand c)
        {
            var go = Create(c, "AGES Hinge Door", PrimitiveType.Cube);
            go.transform.localScale = new Vector3(1.2f, 2.2f, 0.1f);
            Undo.AddComponent<AgesBody>(go);
            Undo.AddComponent<AgesBoxCollider>(go);
            var joint = Undo.AddComponent<AgesJoint>(go);
            joint.preset = AgesJointPreset.Hinge;
            joint.anchor = new Vector3(-0.5f, 0, 0);
            joint.axis = Vector3.up;
            joint.secondaryAxis = Vector3.right;
            joint.useLimits = true;
            joint.twistLimit = 100;
        }
    }
}
