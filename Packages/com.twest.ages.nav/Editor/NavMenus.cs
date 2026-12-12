// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Nav.Editor
{
    static class NavMenus
    {
        [MenuItem("GameObject/AGES/Navigation/Nav World", false, 10)]
        static void World(MenuCommand c) => Create<NavWorld>(c, "Nav World");

        [MenuItem("GameObject/AGES/Navigation/Nav Surface", false, 11)]
        static void Surface(MenuCommand c) => Create<NavSurface>(c, "Nav Surface");

        [MenuItem("GameObject/AGES/Navigation/Nav Agent", false, 12)]
        static void Agent(MenuCommand c) => Create<NavAgent>(c, "Nav Agent");

        [MenuItem("GameObject/AGES/Navigation/Nav Link", false, 13)]
        static void Link(MenuCommand c) => Create<NavLink>(c, "Nav Link");

        [MenuItem("GameObject/AGES/Navigation/Nav Area", false, 14)]
        static void Area(MenuCommand c) => Create<NavArea>(c, "Nav Area");

        [MenuItem("GameObject/AGES/Navigation/Nav Obstacle", false, 15)]
        static void Obstacle(MenuCommand c) => Create<NavObstacle>(c, "Nav Obstacle");

        static void Create<T>(MenuCommand command, string name) where T : Component
        {
            var go = new GameObject(name, typeof(T));
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            AgesUndo.Created(go, "Create " + name);
            Selection.activeGameObject = go;
        }
    }
}
