// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Wind.Editor
{
    /// <summary>
    /// Ready-made winds, one click each (GameObject > AGES > Wind): the wind world is added if the scene
    /// has none (or reused), with a directional source blowing along the object's forward axis.
    /// </summary>
    public static class WindPresetMenus
    {
        public const string Package = "com.twest.ages.wind";

        [MenuItem("GameObject/AGES/Wind/Gentle Breeze", false, 40)]
        [AgesPreset(Package, "Wind", "Gentle Breeze", Order = 0, Description = "3 m/s with soft, slow gusts: leaves stir, branches barely move.")]
        public static void GentleBreeze() => Add("Gentle Breeze", 3f, 0.6f, 0.6f, 0.6f, 0.05f, 0.15f);

        [MenuItem("GameObject/AGES/Wind/Steady Wind", false, 41)]
        [AgesPreset(Package, "Wind", "Steady Wind", Order = 1, Description = "8 m/s with moderate gusts: a normal blustery day.")]
        public static void SteadyWind() => Add("Steady Wind", 8f, 1f, 1f, 1f, 0.1f, 0.3f);

        [MenuItem("GameObject/AGES/Wind/Storm", false, 42)]
        [AgesPreset(Package, "Wind", "Storm", Order = 2, Description = "18 m/s with violent gusts and heavy turbulence.")]
        public static void Storm() => Add("Storm", 18f, 1.8f, 2.2f, 2f, 0.3f, 0.8f);

        static void Add(string name, float speed, float amplitude, float turbulence, float strength, float minGust, float maxGust)
        {
            var world = Object.FindAnyObjectByType<WindWorld>();
            if (world == null)
            {
                var wg = new GameObject("Wind World");
                Undo.RegisterCreatedObjectUndo(wg, "Add " + name);
                world = Undo.AddComponent<WindWorld>(wg);
            }
            Undo.RecordObject(world, "Add " + name);
            world.speed = speed;
            world.amplitude = amplitude;
            world.turbulence = turbulence;
            EditorUtility.SetDirty(world);

            var go = new GameObject("Wind - " + name);
            go.transform.rotation = Quaternion.Euler(0f, 60f, 0f);
            Undo.RegisterCreatedObjectUndo(go, "Add " + name);
            var source = Undo.AddComponent<WindSource>(go);
            source.type = WindSource.SourceType.Directional;
            source.strength = strength;
            source.speed = speed;
            source.minGust = minGust;
            source.maxGust = maxGust;
            Selection.activeGameObject = go;
        }
    }
}
