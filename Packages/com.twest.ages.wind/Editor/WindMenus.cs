// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Wind.Editor
{
    internal static class WindMenus
    {
        static GameObject Create<T>(string name, MenuCommand command) where T : Component
        {
            var go = new GameObject(name, typeof(T));
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeGameObject = go;
            return go;
        }

        [MenuItem("GameObject/AGES/Wind/Wind World", false, 10)]
        static void World(MenuCommand c) => Create<WindWorld>("Wind World", c);
        [MenuItem("GameObject/AGES/Wind/Wind Source", false, 11)]
        static void Source(MenuCommand c) => Create<WindSource>("Wind Source", c);
        [MenuItem("GameObject/AGES/Wind/Wind Force", false, 12)]
        static void Force(MenuCommand c) => Create<WindForce>("Wind Force", c);
        [MenuItem("GameObject/AGES/Wind/Wind Capsule", false, 13)]
        static void Capsule(MenuCommand c) => Create<WindCapsule>("Wind Capsule", c);
        [MenuItem("GameObject/AGES/Wind/Wind Velocity Volume", false, 14)]
        static void Volume(MenuCommand c) => Create<WindVelocityVolume>("Wind Velocity Volume", c);
        [MenuItem("GameObject/AGES/Wind/Foliage Renderer", false, 15)]
        static void Renderer(MenuCommand c) => Create<WindFoliageRenderer>("Wind Foliage Renderer", c);
        [MenuItem("GameObject/AGES/Wind/Foliage Patch", false, 16)]
        static void Patch(MenuCommand c) => Create<FoliagePatch>("Foliage Patch", c);
    }
}
