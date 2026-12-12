// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine;

namespace Ages.Ephem.Editor
{
    static class EphemMenus
    {
        [MenuItem("GameObject/AGES/Ephem/Day Cycle", false, 10)]
        static void CreateFromMenu(MenuCommand command) => CreateDayCycle(command.context as GameObject);

        public static AgesEphemWorld CreateDayCycle(GameObject parent)
        {
            var root = new GameObject("Day Cycle");
            GameObjectUtility.SetParentAndAlign(root, parent);
            Undo.RegisterCreatedObjectUndo(root, "Create day cycle");
            var world = root.AddComponent<AgesEphemWorld>();
            AssignNewProfile(world);
            AssignNewLight(world, true);
            AssignNewLight(world, false);
            Selection.activeGameObject = root;
            return world;
        }

        public static void AssignNewProfile(AgesEphemWorld world)
        {
            var profile = ScriptableObject.CreateInstance<AgesDayProfile>();
            AssetDatabase.CreateAsset(profile, Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Ephemeris"), "DayProfile"));
            Undo.RecordObject(world, "Assign day profile");
            world.profile = profile;
            PrefabUtility.RecordPrefabInstancePropertyModifications(world);
        }

        public static void AssignNewLight(AgesEphemWorld world, bool sun)
        {
            var go = new GameObject(sun ? "Sun" : "Moon");
            go.transform.SetParent(world.transform, false);
            Undo.RegisterCreatedObjectUndo(go, "Create light");
            var light = go.AddComponent<Light>();
            light.type = LightType.Directional;
            light.shadows = sun ? LightShadows.Soft : LightShadows.None;
            light.color = sun ? new Color(1f, 0.96f, 0.9f) : new Color(0.62f, 0.7f, 0.9f);
            Undo.RecordObject(world, "Assign light");
            if (sun) world.sunLight = light;
            else world.moonLight = light;
            PrefabUtility.RecordPrefabInstancePropertyModifications(world);
        }
    }
}
