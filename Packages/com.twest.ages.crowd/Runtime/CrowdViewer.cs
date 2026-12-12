// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>A point of view that levels of detail are measured from. Put it on a camera.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // OnDisable empties the list
    [AddComponentMenu("AGES/Crowd/Crowd Viewer")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdComponent.png")]
    public sealed unsafe class CrowdViewer : MonoBehaviour
    {
        static readonly List<CrowdViewer> s_Live = new List<CrowdViewer>();

        void OnEnable() => s_Live.Add(this);
        void OnDisable() => s_Live.Remove(this);

        public static int Fill(AgesCrowdViewer* viewers, int capacity)
        {
            int n = 0;
            for (int i = 0; i < s_Live.Count && n < capacity; i++)
            {
                var t = s_Live[i].transform;
                var camera = s_Live[i].GetComponent<Camera>();
                float halfY = (camera != null ? camera.fieldOfView : 60f) * 0.5f * Mathf.Deg2Rad;
                float aspect = camera != null ? camera.aspect : 16f / 9f;
                viewers[n++] = new AgesCrowdViewer
                {
                    position = CrowdSystem.Vec(t.position),
                    forward = CrowdSystem.Vec(t.forward),
                    up = CrowdSystem.Vec(t.up),
                    half_fov_y = halfY,
                    half_fov_x = Mathf.Atan(Mathf.Tan(halfY) * aspect),
                    far_distance = camera != null ? camera.farClipPlane : 0,
                };
            }
            return n;
        }
    }
}
