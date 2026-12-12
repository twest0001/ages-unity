// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Crowd.EditorTools
{
    static class CrowdMenus
    {
        [MenuItem("GameObject/AGES/Crowd/Lane Graph", false, 10)]
        static void LaneGraph(MenuCommand c) => Add<LaneGraphBuilder>("Lane Graph", c);

        [MenuItem("GameObject/AGES/Crowd/Lane Shape", false, 11)]
        static void Shape(MenuCommand c) => Add<LaneShape>("Lane Shape", c);

        [MenuItem("GameObject/AGES/Crowd/Crowd World", false, 12)]
        static void World(MenuCommand c)
        {
            var world = Add<CrowdWorld>("Crowd World", c);
            Undo.AddComponent<CrowdPresenter>(world.gameObject).world = world;
            Undo.AddComponent<CrowdSpawner>(world.gameObject).world = world;
        }

        static T Add<T>(string name, MenuCommand command) where T : Component
        {
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            var component = Undo.AddComponent<T>(go);
            Selection.activeGameObject = go;
            return component;
        }
    }
}
