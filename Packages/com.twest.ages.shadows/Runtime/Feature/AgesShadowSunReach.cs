// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// How much of the sun reaches a place, before any shadow: its intensity and its
// cookie there (the AGES Sky puts the cloud shadow into the sun's cookie). When
// nothing reaches, a shadow has nothing to take away and cannot show, so the
// camera status, the debugger and the validator say so instead of "applied".
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesShadowSunReach
    {
        /// <summary>Below this share of the sun, shadows are too faint to see.</summary>
        public const float VisibleThreshold = 0.15f;

        const int FramesBetweenReads = 30;

        sealed class Probe
        {
            public float Value = -1; // -1 unknown
            public bool Pending;
            public int Frame = int.MinValue;
            public Texture Cookie;
        }

        static readonly Dictionary<Light, Probe> s_Probes = new Dictionary<Light, Probe>();

        /// <summary>The texel of a directional light's cookie over <paramref name="position"/>, as URP samples it; false without a cookie.</summary>
        public static bool CookieTexel(Light light, Vector3 position, out Vector2Int texel)
        {
            texel = default;
            var cookie = light != null ? light.cookie : null;
            if (cookie == null || light.type != LightType.Directional || cookie.dimension != TextureDimension.Tex2D) return false;
            Vector2 size = new Vector2(10, 10), offset = Vector2.zero;
            if (light.TryGetComponent<UniversalAdditionalLightData>(out var data))
            {
                size = data.lightCookieSize;
                offset = data.lightCookieOffset;
            }
            if (Mathf.Abs(size.x) < 1e-4f || Mathf.Abs(size.y) < 1e-4f) return false;
            // URP: uv = (light-space xy - offset) / size + 0.5, repeated.
            Vector3 local = light.transform.worldToLocalMatrix.MultiplyPoint3x4(position);
            float u = (local.x - offset.x) / size.x + 0.5f, v = (local.y - offset.y) / size.y + 0.5f;
            u -= Mathf.Floor(u);
            v -= Mathf.Floor(v);
            texel = new Vector2Int(Mathf.Clamp((int)(u * cookie.width), 0, cookie.width - 1), Mathf.Clamp((int)(v * cookie.height), 0, cookie.height - 1));
            return true;
        }

        /// <summary>
        /// The share (0..1) of a directional light's cookie that lets light through at <paramref name="position"/>: 1 without
        /// a cookie, -1 while the first read is on its way. Reads the GPU now and then; <paramref name="wait"/> reads it at once.
        /// </summary>
        public static float CookieAt(Light light, Vector3 position, bool wait = false)
        {
            if (light == null) return 1;
            if (!CookieTexel(light, position, out var texel))
            {
                s_Probes.Remove(light);
                return 1;
            }
            if (!SystemInfo.supportsAsyncGPUReadback) return -1;
            if (!s_Probes.TryGetValue(light, out var probe)) s_Probes[light] = probe = new Probe();
            if (probe.Cookie != light.cookie)
            {
                probe.Cookie = light.cookie;
                probe.Value = -1;
            }
            int frame = Time.frameCount;
            if (wait || (!probe.Pending && frame - probe.Frame >= FramesBetweenReads))
            {
                probe.Pending = true;
                probe.Frame = frame;
                var format = light.cookie.graphicsFormat;
                bool alpha = format == GraphicsFormat.R8_UNorm ? false : GraphicsFormatUtility.IsAlphaOnlyFormat(format);
                bool red = GraphicsFormatUtility.GetComponentCount(format) == 1 && !alpha;
                var request = AsyncGPUReadback.Request(light.cookie, 0, texel.x, 1, texel.y, 1, 0, 1, TextureFormat.RGBA32, r =>
                {
                    probe.Pending = false;
                    if (r.hasError) return;
                    var c = r.GetData<Color32>()[0];
                    probe.Value = (alpha ? c.a : red ? c.r : Mathf.Max(c.r, Mathf.Max(c.g, c.b))) / 255f;
                });
                if (wait) request.WaitForCompletion();
            }
            return probe.Value;
        }

        /// <summary>The share of the sun that reaches <paramref name="position"/> (cookie times shadow-free light), -1 when not known yet.</summary>
        public static float Reach(Light light, Vector3 position, bool wait = false)
        {
            if (light == null || !light.isActiveAndEnabled || light.intensity <= 0 || light.color.maxColorComponent <= 0) return 0;
            return CookieAt(light, position, wait);
        }

        /// <summary>
        /// Why <paramref name="light"/>'s shadows cannot be seen from <paramref name="camera"/> although they are rendered,
        /// in plain words; null when they can (or it is not known yet).
        /// </summary>
        public static string WhyHidden(Light light, Camera camera, bool wait = false)
        {
            if (light == null || camera == null) return null;
            if (light.intensity <= 0 || light.color.maxColorComponent <= 0)
                return $"the light '{light.name}' has intensity 0, so it lights nothing and casts no visible shadow";
            if (light.shadowStrength < VisibleThreshold)
                return $"the light '{light.name}' has Shadow Strength {light.shadowStrength:0.00}, so its shadows are too faint to see";
            float cookie = CookieAt(light, camera.transform.position, wait);
            if (cookie >= 0 && cookie < VisibleThreshold)
                return CloudStrengthProperty(light) != null
                    ? $"the sky's cloud shadow lets only {cookie * 100:0}% of the sun through over '{camera.name}', so the scene is lit by the sky alone and has no sun shadows to show " +
                      "(lower Surface Shadow on the AGES Sky Light, or move the clouds)"
                    : $"the cookie on '{light.name}' lets only {cookie * 100:0}% of its light through over '{camera.name}', so there is no direct light to shadow";
            return null;
        }

        /// <summary>The component and property path of the sky light's cloud shadow on surfaces, or null (this package does not depend on the sky).</summary>
        public static (Component component, string path)? CloudStrengthProperty(Light light)
        {
            if (light == null) return null;
            foreach (var c in light.GetComponents<MonoBehaviour>())
                if (c != null && c.GetType().FullName == "Ages.Sky.Components.AgesSkyLight")
                    return (c, "settings.cloudShadowOnSurfaceStrength");
            return null;
        }

        public static void Clear() => s_Probes.Clear();
    }
}
