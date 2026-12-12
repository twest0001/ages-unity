// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sky.Components;
using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Editor
{
    // The generated structs of the same names live in Ages.Sky: these are the components.
    using AgesSkyAtmosphere = Ages.Sky.Components.AgesSkyAtmosphere;
    using AgesSkyLight = Ages.Sky.Components.AgesSkyLight;

    /// <summary>
    /// The scene the sample, the validators and the videos share: ground, boxes at
    /// 0.1, 1, 10 and 50 km, a sun, the sky and a local fog volume.
    /// </summary>
    public sealed class SkyDemoScene
    {
        public static readonly float[] BoxDistances = { 100f, 1000f, 10000f, 50000f };
        static readonly float[] s_BoxBearings = { -0.30f, -0.10f, 0.10f, 0.30f };

        public Camera camera;
        public Light sun;
        public AgesSkyEnvironment environment;
        public AgesSkyAtmosphere atmosphere;
        public AgesHeightFog fog;
        public AgesLocalFogVolume fogVolume;
        public GameObject root;
        /// <summary>Host units per metre (1, or 100 for a centimetre scene).</summary>
        public float scale = 1f;

        /// <summary>A cloud layer with the default settings.</summary>
        /// <summary>Adds the cloud layer and lets the sun cast its shadows (off on a new light).</summary>
        public AgesVolumetricClouds AddClouds()
        {
            var light = sun.GetComponent<AgesSkyLight>();
            light.EnsureDefaults();
            light.settings.flags |= SkyLightFlags.CastCloudShadows;
            light.MarkDirty();
            return environment.gameObject.AddComponent<AgesVolumetricClouds>();
        }

        /// <summary>Leaves only the sky (and the camera and sun).</summary>
        public void HideGeometry()
        {
            foreach (var r in root.GetComponentsInChildren<MeshRenderer>()) r.enabled = false;
        }

        /// <summary>Elevation above the horizon and compass bearing, in degrees.</summary>
        public void SetSun(float elevation, float azimuth)
        {
            // The light points from the sun to the ground, so its pitch is the elevation.
            sun.transform.rotation = Quaternion.Euler(elevation, azimuth + 180f, 0f);
        }

        public static SkyDemoScene Build(Material ground, Material box, float scale = 1f)
        {
            var demo = new SkyDemoScene { scale = scale, root = new GameObject("AGES Sky Demo") };

            var floor = GameObject.CreatePrimitive(PrimitiveType.Plane);
            floor.name = "Ground";
            floor.transform.SetParent(demo.root.transform, false);
            floor.transform.localScale = new Vector3(12000f, 1f, 12000f) * scale; // 120 km
            floor.GetComponent<MeshRenderer>().sharedMaterial = ground;

            for (int i = 0; i < BoxDistances.Length; i++)
            {
                float d = BoxDistances[i], size = d * 0.07f;
                var b = GameObject.CreatePrimitive(PrimitiveType.Cube);
                b.name = d < 1000f ? $"Box {d:0} m" : $"Box {d / 1000f:0} km";
                b.transform.SetParent(demo.root.transform, false);
                b.transform.localScale = new Vector3(size, size * 1.4f, size) * scale;
                b.transform.localPosition = new Vector3(d * s_BoxBearings[i], size * 0.7f, d) * scale;
                b.transform.localRotation = Quaternion.Euler(0f, 30f, 0f);
                b.GetComponent<MeshRenderer>().sharedMaterial = box;
            }

            var cameraObject = new GameObject("Camera");
            cameraObject.transform.SetParent(demo.root.transform, false);
            cameraObject.transform.position = new Vector3(0f, 14f, -20f) * scale;
            cameraObject.transform.rotation = Quaternion.Euler(-6f, 0f, 0f);
            demo.camera = cameraObject.AddComponent<Camera>();
            demo.camera.fieldOfView = 55f;
            demo.camera.nearClipPlane = 0.3f * scale;
            demo.camera.farClipPlane = 150000f * scale;
            demo.camera.clearFlags = CameraClearFlags.Skybox;
            demo.camera.allowHDR = true;
            cameraObject.AddComponent<UniversalAdditionalCameraData>();

            var sunObject = new GameObject("Sun");
            sunObject.transform.SetParent(demo.root.transform, false);
            demo.sun = sunObject.AddComponent<Light>();
            demo.sun.type = LightType.Directional;
            demo.sun.shadows = LightShadows.Soft;
            sunObject.AddComponent<AgesSkyLight>();
            demo.SetSun(35f, 60f);

            var sky = new GameObject("Sky");
            sky.transform.SetParent(demo.root.transform, false);
            demo.environment = sky.AddComponent<AgesSkyEnvironment>();
            demo.atmosphere = sky.AddComponent<AgesSkyAtmosphere>();
            demo.fog = sky.AddComponent<AgesHeightFog>();

            var volume = new GameObject("Local Fog Volume");
            volume.transform.SetParent(demo.root.transform, false);
            volume.transform.position = new Vector3(22f, 3f, 75f) * scale;
            // Not scaled with the scene's units: a volume's scale is a multiple of 5 m in any host unit.
            volume.transform.localScale = new Vector3(3f, 1f, 3f);
            demo.fogVolume = volume.AddComponent<AgesLocalFogVolume>();
            return demo;
        }

        public void Destroy()
        {
            if (root != null) Object.DestroyImmediate(root);
        }
    }
}
