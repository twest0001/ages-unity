// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Turns Unity point, spot and rectangle lights into many-lights sources.
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.ManyLight.Editor
{
    /// <summary>
    /// Adds a source beside each Unity point, spot and rectangle light and switches the light off, so it is not lit twice.
    /// One Undo step per call; a progress bar shows while a large scene converts.
    /// </summary>
    public static class AgesLightConverter
    {
        /// <summary>Lights of the open scenes that can still be converted.</summary>
        public static List<Light> Convertible() =>
            Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None).Where(CanConvert).ToList();

        public static bool CanConvert(Light light) =>
            light != null && light.enabled && light.GetComponent<AgesManyLightSource>() == null && TypeOf(light, out _);

        static bool TypeOf(Light light, out AgesManyLightType type)
        {
            type = AgesManyLightType.Point;
            switch (light.type)
            {
                case LightType.Point: return true;
                case LightType.Spot: type = AgesManyLightType.Spot; return true;
                case LightType.Rectangle: type = AgesManyLightType.Rect; return true;
                default: return false;
            }
        }

        public static int ConvertOpenScenes() => Convert(Convertible());

        /// <summary>Converts these lights. Returns how many were converted.</summary>
        public static int Convert(IEnumerable<Light> lights)
        {
            var list = lights.Where(CanConvert).ToList();
            if (list.Count == 0)
            {
                Debug.Log("AGES Many Lights: no Unity lights to convert.");
                return 0;
            }
            int progress = Progress.Start("AGES: converting Unity lights");
            using (AgesUndo.Group("Convert Unity Lights"))
                for (int i = 0; i < list.Count; i++)
                {
                    if (i % 16 == 0) Progress.Report(progress, i / (float)list.Count, list[i].name);
                    ConvertOne(list[i]);
                }
            Progress.Finish(progress);
            Debug.Log($"AGES Many Lights: converted {list.Count} Unity light(s).");
            return list.Count;
        }

        static void ConvertOne(Light light)
        {
            TypeOf(light, out var type);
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
            AgesUndo.Changed(light);
            AgesUndo.Changed(source);
        }
    }
}
