// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Ages.Cloth.EditorTools;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Cloth.Samples
{
    /// <summary>
    /// Validation, then the review recording, in one batch run:
    /// -executeMethod Ages.Cloth.Samples.ClothDemoVideo.ValidateAndRecord
    /// PNG frames go to AGES_CLOTH_FRAMES.
    /// </summary>
    public static class ClothDemoVideo
    {
        const int Width = 1920, Height = 1080, Fps = 30, Seconds = 24;
        const float StripLength = 1.1f, ShakerHeight = 3.1f;
        static readonly Quaternion CurtainTurn = Quaternion.Euler(0, 40, 0);

        public static void ValidateAndRecord()
        {
            // AGES_CLOTH_RECORD_ONLY=1 re-records without the checks.
            bool ok = Environment.GetEnvironmentVariable("AGES_CLOTH_RECORD_ONLY") == "1" || Editor.ClothValidation.Run();
            try { Record(Environment.GetEnvironmentVariable("AGES_CLOTH_FRAMES") ?? "Temp/cloth-frames"); }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL cloth.demo | " + e);
                ok = false;
            }
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        static Material Paint(Color color)
        {
            var source = GraphicsSettings.currentRenderPipeline.defaultMaterial;
            var material = new Material(source) { hideFlags = HideFlags.DontSave };
            material.color = color;
            return material;
        }

        static GameObject Solid(PrimitiveType type, Transform parent, Vector3 position, Vector3 scale, Color color)
        {
            var go = GameObject.CreatePrimitive(type);
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.localPosition = position;
            go.transform.localScale = scale;
            go.GetComponent<MeshRenderer>().sharedMaterial = Paint(color);
            return go;
        }

        static AgesCloth Dress(SkinnedMeshRenderer smr, ClothPreset preset, float maxDistance,
            Action<AgesClothSettings> change)
        {
            var asset = ScriptableObject.CreateInstance<AgesClothAsset>();
            asset.name = "demo " + smr.name;
            var options = ClothBuildOptions.Default;
            options.pin = ClothPinMode.TopBand;
            options.pinBand = 0.03f;
            options.maxDistance = maxDistance;
            ClothBuilder.Build(asset, smr, options);
            var settings = ClothPresets.Create(preset);
            change?.Invoke(settings);
            asset.defaultSettings = settings;
            if (!asset.Cook()) throw new InvalidOperationException("cook: " + asset.CookError);
            var cloth = smr.gameObject.AddComponent<AgesCloth>();
            cloth.asset = asset;
            return cloth;
        }

        static void Record(string folder)
        {
            ShaderUtil.allowAsyncCompilation = false;
            Directory.CreateDirectory(folder);
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var stage = new GameObject("stage").transform;

            var view = new GameObject("camera").AddComponent<Camera>();
            view.transform.position = new Vector3(0, 2.2f, -7.4f);
            view.transform.rotation = Quaternion.Euler(4, 0, 0);
            view.fieldOfView = 40;
            view.clearFlags = CameraClearFlags.SolidColor;
            view.backgroundColor = new Color(0.16f, 0.18f, 0.22f);
            var sun = new GameObject("sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.3f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(42, 28, 0);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.45f, 0.47f, 0.52f);
            Solid(PrimitiveType.Cube, stage, new Vector3(0, -0.1f, 1), new Vector3(14, 0.2f, 8), new Color(0.35f, 0.35f, 0.37f));

            // Left: the sample flag, turned to fly across the view, in a wind that only fills its own box.
            var flag = ClothSampleBuilder.Build(ClothSampleKind.FlagInWind);
            flag.Root.transform.SetPositionAndRotation(new Vector3(-4.1f, 0, 0), Quaternion.Euler(0, 90, 0));
            var wind = flag.Root.GetComponentInChildren<AgesClothWind>();
            wind.shape = ClothWindShape.Box;
            wind.transform.position = new Vector3(-3.3f, 2.5f, 0);
            wind.size = new Vector3(3, 3, 2.4f);
            wind.speed = 9;
            // Hide the sample's own short stand; the taller pole below replaces it.
            foreach (var stand in flag.Root.GetComponentsInChildren<MeshRenderer>()) stand.enabled = false;
            Solid(PrimitiveType.Cylinder, stage, new Vector3(-3.95f, 1.55f, 0), new Vector3(0.07f, 1.55f, 0.07f), Color.gray);

            // Middle: a pinned curtain that a moving body pushes into.
            var rail = new GameObject("curtain rail").transform;
            rail.SetPositionAndRotation(new Vector3(-0.35f, 2.55f, 0), CurtainTurn);
            var curtainMesh = SampleMeshes.Grid(rail, "curtain", rail, 29, 33,
                (u, v) => new Vector3(Mathf.Lerp(-0.9f, 0.9f, u), -0.05f - 2.2f * v, 0), new Color(0.2f, 0.55f, 0.3f));
            var curtain = Dress(curtainMesh, ClothPreset.Curtain, 3, null);
            Solid(PrimitiveType.Cube, stage, new Vector3(-0.35f, 2.53f, 0), new Vector3(1.9f, 0.05f, 0.05f), Color.gray)
                .transform.rotation = CurtainTurn;

            var body = new GameObject("moving body").transform;
            var shape = body.gameObject.AddComponent<AgesClothShape>();
            shape.type = ClothShapeType.Capsule;
            shape.center = Vector3.zero;
            shape.radius = 0.25f;
            shape.length = 0.6f;
            Solid(PrimitiveType.Capsule, body, Vector3.zero, new Vector3(0.48f, 0.54f, 0.48f), new Color(0.85f, 0.45f, 0.15f));
            curtain.shapes.Add(shape);

            // Right: two identical strips (full edge stiffness) under a shaking rail; 1.75 m max distance keeps them off the floor. Only the left one has tethers.
            var shaker = new GameObject("shaking rail").transform;
            shaker.position = new Vector3(2.6f, ShakerHeight, 0);
            Solid(PrimitiveType.Cube, shaker, new Vector3(0, 0.03f, 0), new Vector3(1.7f, 0.06f, 0.06f), Color.gray);
            // The thin red bar marks the strips' unstretched length.
            Solid(PrimitiveType.Cube, shaker, new Vector3(0, -StripLength, 0.06f), new Vector3(1.8f, 0.015f, 0.015f), Color.red);
            var strips = new AgesCloth[2];
            for (int s = 0; s < 2; s++)
            {
                float x = s == 0 ? -0.45f : 0.45f;
                var smr = SampleMeshes.Grid(shaker, s == 0 ? "tethered strip" : "free strip", shaker, 9, 21,
                    (u, v) => new Vector3(x + Mathf.Lerp(-0.3f, 0.3f, u), -StripLength * v, 0),
                    s == 0 ? new Color(0.2f, 0.45f, 0.85f) : new Color(0.8f, 0.2f, 0.2f));
                bool tethered = s == 0;
                strips[s] = Dress(smr, ClothPreset.Cape, 1.75f, c =>
                {
                    c.tetherStiffness = new ClothWeighted(tethered ? 1 : 0);
                    c.gravityScale = 1.2f;
                    c.iterationCount = 3;
                    c.subdivisionCount = 1;
                    c.damping = 0.03f;
                });
            }

            var scheduler = new ClothScheduler { schedule = ClothSchedule.Jobs };
            scheduler.Add(flag.Cloths[0]);
            scheduler.Add(curtain);
            scheduler.Add(strips[0]);
            scheduler.Add(strips[1]);

            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
            var pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            var longest = new float[2];
            float time = 0;
            void Step(float dt)
            {
                time += dt;
                flag.Animate(time);
                body.position = new Vector3(-0.35f, 1.15f, 0) + CurtainTurn * new Vector3(
                    0.4f * Mathf.Sin(time * 0.55f), 0, -0.2f - 0.65f * Mathf.Cos(time * 1.55f));
                float shake = Mathf.Clamp01((time - 2) / 2);
                shaker.position = new Vector3(2.6f + 0.22f * shake * Mathf.Sin(time * 3.1f),
                    ShakerHeight + 0.14f * shake * Mathf.Sin(time * 5.3f), 0);
                Physics.SyncTransforms();
                scheduler.Tick(dt, time);
                scheduler.Finish();
            }
            void Render()
            {
                var request = new RenderPipeline.StandardRequest { destination = target };
                RenderPipeline.SubmitRenderRequest(view, request);
            }
            try
            {
                foreach (var skinned in Object.FindObjectsByType<SkinnedMeshRenderer>())
                {
                    skinned.forceMatrixRecalculationPerRender = true;
                    skinned.updateWhenOffscreen = true;
                }
                for (int i = 0; i < 120; i++) Step(1f / 60); // settle before the first frame
                Render(); // the first image comes out dark: throw it away
                for (int f = 0; f < Seconds * Fps; f++)
                {
                    Step(1f / 60);
                    Step(1f / 60);
                    for (int s = 0; s < 2; s++)
                    {
                        if (!strips[s].IsSimulating) throw new InvalidOperationException(strips[s].Error);
                        longest[s] = Mathf.Max(longest[s], shaker.position.y - strips[s].WorldBounds.min.y);
                    }
                    Render();
                    RenderTexture.active = target;
                    pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                    RenderTexture.active = null;
                    File.WriteAllBytes(Path.Combine(folder, $"frame_{f:D5}.png"), pixels.EncodeToPNG());
                }
                Debug.Log($"AGES-PASS cloth.demo | {Seconds * Fps} frames; longest hang of a {StripLength} m strip: " +
                          $"tethers {longest[0]:0.00} m, no tethers {longest[1]:0.00} m");
            }
            finally
            {
                scheduler.Dispose();
                flag.Dispose();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(pixels);
            }
        }
    }
}
