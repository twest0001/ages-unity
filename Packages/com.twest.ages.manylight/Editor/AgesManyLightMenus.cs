// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Creating many-lights sources, and converting Unity lights into them.
using UnityEditor;
using UnityEngine;

namespace Ages.ManyLight.Editor
{
    static class AgesManyLightMenus
    {
        const string Create = "GameObject/AGES/Many Lights/";

        [MenuItem(Create + "Point Light", false, 10)]
        static void Point(MenuCommand command) => Add(command, "Point Light", AgesManyLightType.Point);

        [MenuItem(Create + "Spot Light", false, 11)]
        static void Spot(MenuCommand command) => Add(command, "Spot Light", AgesManyLightType.Spot);

        [MenuItem(Create + "Rect Light", false, 12)]
        static void Rect(MenuCommand command) => Add(command, "Rect Light", AgesManyLightType.Rect);

        static void Add(MenuCommand command, string name, AgesManyLightType type)
        {
            var go = new GameObject(name);
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            go.AddComponent<AgesManyLightSource>().type = type;
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            Selection.activeGameObject = go;
        }

        // Adds a source beside each point, spot and rectangle Light of the open
        // scenes and disables the Light, so it is not lit twice. Undoable.
        [MenuItem("Tools/AGES/Many Lights/Convert Unity Lights")]
        static void Convert()
        {
            int converted = 0;
            foreach (var light in Object.FindObjectsByType<Light>())
            {
                if (!light.enabled || light.GetComponent<AgesManyLightSource>() != null) continue;
                AgesManyLightType type;
                if (light.type == LightType.Point) type = AgesManyLightType.Point;
                else if (light.type == LightType.Spot) type = AgesManyLightType.Spot;
                else if (light.type == LightType.Rectangle) type = AgesManyLightType.Rect;
                else continue;

                var source = Undo.AddComponent<AgesManyLightSource>(light.gameObject);
                source.type = type;
                source.color = light.useColorTemperature
                    ? light.color * Mathf.CorrelatedColorTemperatureToRGB(light.colorTemperature)
                    : light.color;
                source.intensity = light.intensity;
                source.range = light.range;
                source.castShadows = light.shadows != LightShadows.None;
                if (type == AgesManyLightType.Spot)
                {
                    source.outerAngle = light.spotAngle * 0.5f;
                    source.innerAngle = light.innerSpotAngle * 0.5f;
                }
                if (type == AgesManyLightType.Rect) source.rectSize = light.areaSize;
                Undo.RecordObject(light, "Convert Unity Lights");
                light.enabled = false;
                converted++;
            }
            Debug.Log($"AGES Many Lights: converted {converted} Unity light(s).");
        }
    }
}
