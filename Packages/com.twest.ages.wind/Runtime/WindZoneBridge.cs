// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Wind
{
    /// <summary>Drives a Wind Source on the same object from a Unity WindZone.</summary>
    [ExecuteAlways, RequireComponent(typeof(WindZone), typeof(WindSource))]
    [AddComponentMenu("AGES/Wind/Wind Zone Bridge")]
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public class WindZoneBridge : MonoBehaviour
    {
        [Tooltip("Meters per second for a wind zone main strength of 1.")]
        [Min(0)] public float metresPerSecond = 5f;

        void Update()
        {
            var zone = GetComponent<WindZone>();
            var source = GetComponent<WindSource>();
            source.type = zone.mode == WindZoneMode.Directional ? WindSource.SourceType.Directional : WindSource.SourceType.Point;
            source.strength = 1f;
            source.speed = Mathf.Max(zone.windMain, 0f) * metresPerSecond;
            source.minGust = Mathf.Max(zone.windMain - zone.windPulseMagnitude, 0f);
            source.maxGust = zone.windMain + zone.windPulseMagnitude;
            source.radius = zone.radius;
        }
    }
}
