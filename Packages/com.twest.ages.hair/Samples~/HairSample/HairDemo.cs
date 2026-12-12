// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Approval demo: long hair bound to a skinned mannequin head that shakes, tilts,
// stands in wind, has a ball pushed through its hair and sidesteps. Everything is
// built here, so the sample needs no assets.
using System;
using System.Collections.Generic;
using System.IO;
using Ages.Hair;
using Ages.Hair.Components;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using HairCollider = Ages.Hair.Components.AgesHairCollider;

namespace Ages.Samples.Hair
{
    [DefaultExecutionOrder(-100)]
    public sealed class HairDemo : MonoBehaviour
    {
        public const int Fps = 30, Width = 3840, Height = 2160, WarmUp = 60, Seconds = 30;
        static readonly float[] StillTimes = { 1f, 5.2f, 10.5f, 16f, 21f, 25.4f };

        /// <summary>Set when the recording ends: the exit code.</summary>
        public static int? Finished;

        const float Radius = 0.1f;
        static readonly Vector3 Head = new Vector3(0f, 1.62f, 0f), Pivot = new Vector3(0f, 1.52f, 0f);

        Transform _body, _head, _ball;
        AgesHair _hair;
        Camera _camera;
        RenderTexture _target;
        Texture2D _pixels;
        string _folder;
        bool _stills, _live;
        int _frame;

        void Start()
        {
            try { Build(); }
            catch (Exception e) { Fail(e); }
        }

        void Fail(Exception e)
        {
            Debug.LogException(e);
            Debug.Log("AGES-FAIL hair demo");
            Finished = 1;
            enabled = false;
        }

        static Material Lit(Color color, float smoothness = 0.35f)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        static GameObject Part(PrimitiveType type, Transform parent, Vector3 position, Vector3 scale, Material material,
                               Quaternion? rotation = null)
        {
            var go = GameObject.CreatePrimitive(type);
            DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.SetPositionAndRotation(position, rotation ?? Quaternion.identity);
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = material;
            return go;
        }

        static HairCollider Collide(Transform parent, Vector3 position, Quaternion rotation, HairCollider.Shape shape,
                                    float radius, float height)
        {
            var go = new GameObject("Hair Collider");
            go.transform.SetParent(parent, false);
            go.transform.SetPositionAndRotation(position, rotation);
            go.SetActive(false);
            var c = go.AddComponent<HairCollider>();
            c.shape = shape;
            c.radius = radius;
            c.height = height;
            go.SetActive(true);
            return c;
        }

        static Mesh Sphere(Vector3 centre, float radius, int rings, int sectors)
        {
            var vertices = new List<Vector3>();
            var normals = new List<Vector3>();
            var triangles = new List<int>();
            for (int r = 0; r <= rings; r++)
            {
                float theta = Mathf.PI * r / rings;
                for (int s = 0; s <= sectors; s++)
                {
                    float phi = 2f * Mathf.PI * s / sectors;
                    var n = new Vector3(Mathf.Sin(theta) * Mathf.Cos(phi), Mathf.Cos(theta), Mathf.Sin(theta) * Mathf.Sin(phi));
                    normals.Add(n);
                    vertices.Add(centre + n * radius);
                }
            }
            for (int r = 0; r < rings; r++)
                for (int s = 0; s < sectors; s++)
                {
                    int a = r * (sectors + 1) + s, b = a + sectors + 1;
                    if (r > 0) triangles.AddRange(new[] { a, a + 1, b });
                    if (r < rings - 1) triangles.AddRange(new[] { a + 1, b + 1, b });
                }
            var mesh = new Mesh { name = "Head" };
            mesh.SetVertices(vertices);
            mesh.SetNormals(normals);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateBounds();
            return mesh;
        }

        static bool Scalp(Vector3 n) => n.y > -0.3f && !(n.z > 0.45f && n.y < 0.72f) && !(n.z > 0.15f && n.y < 0.15f);

        // The groomed shape: out of the scalp, combed back and to the sides, hanging
        // under its own weight outside the head.
        static void Strand(Vector3 n, float length, float lift, Vector3[] path)
        {
            int count = path.Length;
            Vector3 p = Head + n * Radius;
            Vector3 comb = new Vector3(0f, 0f, -0.35f);
            if (n.z > 0.1f) comb = new Vector3(Mathf.Sign(n.x) * 1.4f, 0f, -0.7f);
            Vector3 direction = (n * 0.8f + comb).normalized;
            float step = length / (count - 1);
            path[0] = p;
            for (int k = 1; k < count; k++)
            {
                direction = (direction + Vector3.down * 0.42f).normalized;
                p += direction * step;
                Vector3 d = p - Head;
                float min = Radius + 0.004f + lift * Mathf.Min(1f, k / 4f);
                if (d.magnitude < min) p = Head + d.normalized * min;
                path[k] = p;
            }
        }

        static Vector3 ScalpDirection(System.Random random)
        {
            while (true)
            {
                float y = (float)random.NextDouble() * 2f - 1f, phi = (float)random.NextDouble() * 2f * Mathf.PI;
                float r = Mathf.Sqrt(1f - y * y);
                var n = new Vector3(r * Mathf.Cos(phi), y, r * Mathf.Sin(phi));
                if (Scalp(n)) return n;
            }
        }

        static AgesHairGroom Hairstyle(int strands, int clumps, int points)
        {
            var random = new System.Random(7);
            float Next() => (float)random.NextDouble();
            var centres = new Vector3[clumps];
            var guides = new Vector3[clumps][];
            for (int c = 0; c < clumps; c++)
            {
                centres[c] = ScalpDirection(random);
                guides[c] = new Vector3[points];
                Strand(centres[c], 0.25f + 0.04f * Next(), 0.003f + 0.018f * Next(), guides[c]);
            }
            var positions = new Vector3[strands * points];
            var radii = new float[strands * points];
            var offsets = new int[strands + 1];
            var own = new Vector3[points];
            for (int s = 0; s < strands; s++)
            {
                Vector3 n = ScalpDirection(random);
                // Never clump across the parting: the two sides are combed apart.
                int near = -1;
                for (int c = 0; c < clumps; c++)
                    if ((centres[c].x < 0f) == (n.x < 0f) &&
                        (near < 0 || (centres[c] - n).sqrMagnitude < (centres[near] - n).sqrMagnitude)) near = c;
                Strand(n, 0.24f + 0.05f * Next(), 0.002f + 0.02f * Next(), own);
                var jitter = new Vector3(Next() - 0.5f, Next() - 0.5f, Next() - 0.5f) * 0.008f;
                for (int k = 0; k < points; k++)
                {
                    float u = k / (float)(points - 1);
                    Vector3 offset = guides[near][k] - guides[near][0] + own[0];
                    positions[s * points + k] = Vector3.Lerp(own[k], offset, 0.65f * u) + jitter * u;
                    radii[s * points + k] = Mathf.Lerp(0.00032f, 0.00010f, u * u);
                }
                offsets[s + 1] = (s + 1) * points;
            }
            var groom = ScriptableObject.CreateInstance<AgesHairGroom>();
            groom.positions = positions;
            groom.curveOffsets = offsets;
            groom.radii = radii;
            groom.pointsPerGuide = AgesHairGroom.GuidePoints.Sixteen;
            groom.guideDensity = 0.04f;
            groom.strandSmoothing = 0.1f;
            return groom;
        }

        void Build()
        {
            // Started by hand (not in batch mode, no AGES_RECORD): play live and loop; nothing is recorded.
            _live = !Application.isBatchMode && Environment.GetEnvironmentVariable("AGES_RECORD") == null;
            _folder = Environment.GetEnvironmentVariable("AGES_RECORD") ?? "Temp/hair-frames";
            _stills = Environment.GetEnvironmentVariable("AGES_STILLS") == "1";
            if (!_live)
            {
                Directory.CreateDirectory(_folder);
                Time.captureFramerate = Fps;
            }

            var skin = Lit(new Color(0.62f, 0.45f, 0.36f));
            var cloth = Lit(new Color(0.07f, 0.16f, 0.2f), 0.15f);
            var dark = Lit(new Color(0.03f, 0.025f, 0.02f), 0.7f);

            _body = new GameObject("Body").transform;
            _head = new GameObject("Head Bone").transform;
            _head.SetParent(_body, false);
            _head.position = Pivot;

            // The head is a skinned mesh on one bone; the hair is bound to it.
            var mesh = Sphere(Head, Radius, 32, 48);
            var headObject = new GameObject("Head");
            var renderer = headObject.AddComponent<SkinnedMeshRenderer>();
            mesh.bindposes = new[] { _head.worldToLocalMatrix };
            var weights = new BoneWeight[mesh.vertexCount];
            for (int i = 0; i < weights.Length; i++) weights[i] = new BoneWeight { boneIndex0 = 0, weight0 = 1f };
            mesh.boneWeights = weights;
            renderer.sharedMesh = mesh;
            renderer.bones = new[] { _head };
            renderer.rootBone = _head;
            renderer.updateWhenOffscreen = true;
            renderer.sharedMaterial = skin;

            for (int side = -1; side <= 1; side += 2)
            {
                Part(PrimitiveType.Sphere, _head, Head + new Vector3(side * 0.034f, 0.008f, 0.092f), new Vector3(0.019f, 0.013f, 0.012f), dark);
                Part(PrimitiveType.Capsule, _head, Head + new Vector3(side * 0.035f, 0.031f, 0.0935f), new Vector3(0.006f, 0.016f, 0.006f), dark,
                     Quaternion.Euler(0f, 0f, 90f + side * 6f));
            }
            Part(PrimitiveType.Sphere, _head, Head + new Vector3(0f, -0.017f, 0.096f), new Vector3(0.022f, 0.03f, 0.026f), skin);
            Part(PrimitiveType.Capsule, _head, Head + new Vector3(0f, -0.047f, 0.087f), new Vector3(0.008f, 0.019f, 0.008f),
                 Lit(new Color(0.35f, 0.13f, 0.12f)), Quaternion.Euler(0f, 0f, 90f));
            Part(PrimitiveType.Cylinder, _body, new Vector3(0f, 1.49f, -0.005f), new Vector3(0.082f, 0.06f, 0.082f), skin);
            Part(PrimitiveType.Capsule, _body, new Vector3(0f, 1.375f, -0.01f), new Vector3(0.15f, 0.2f, 0.15f), cloth,
                 Quaternion.Euler(0f, 0f, 90f));
            Part(PrimitiveType.Capsule, _body, new Vector3(0f, 1.21f, -0.015f), new Vector3(0.22f, 0.2f, 0.17f), cloth);

            Collide(_head, Head, Quaternion.identity, HairCollider.Shape.Sphere, Radius + 0.002f, 0f);
            Collide(_body, new Vector3(0f, 1.49f, -0.005f), Quaternion.identity, HairCollider.Shape.Capsule, 0.044f, 0.1f);
            Collide(_body, new Vector3(0f, 1.375f, -0.01f), Quaternion.Euler(0f, 0f, 90f), HairCollider.Shape.Capsule, 0.077f, 0.25f);

            _ball = new GameObject("Ball").transform;
            _ball.position = new Vector3(0.9f, 1.5f, 0.1f);
            Collide(_ball, _ball.position, Quaternion.identity, HairCollider.Shape.Sphere, 0.052f, 0f);
            Part(PrimitiveType.Sphere, _ball, _ball.position, Vector3.one * 0.1f, Lit(new Color(0.75f, 0.28f, 0.04f), 0.6f));

            var groom = Hairstyle(32000, 700, 16);
            groom.Cook();
            var binding = ScriptableObject.CreateInstance<AgesHairBinding>();
            binding.groom = groom;
            binding.mesh = mesh;
            binding.Cook();

            var physics = ScriptableObject.CreateInstance<AgesHairPhysics>();
            physics.bendStiffnessGpa = 0.003f;
            physics.bendScale = AnimationCurve.Linear(0f, 1f, 1f, 0.35f);
            physics.bendDamping = 0.02f;
            physics.stretchDamping = 0.02f;
            physics.airDrag = 0.6f;

            var material = new Material(Shader.Find("AGES/Hair/Strands"));
            material.SetColor("_BaseColor", new Color(0.42f, 0.19f, 0.07f));
            material.SetFloat("_Roughness", 0.4f);

            headObject.SetActive(false);
            _hair = headObject.AddComponent<AgesHair>();
            _hair.groom = groom;
            _hair.binding = binding;
            _hair.physics = physics;
            _hair.material = material;
            _hair.lodBias = -1f;
            headObject.SetActive(true);

            var target = new Vector3(0f, 1.545f, 0f);
            var camera = new GameObject("Camera") { tag = "MainCamera" };
            _camera = camera.AddComponent<Camera>();
            camera.transform.position = target + new Vector3(0.66f, 0.14f, 1.14f);
            camera.transform.LookAt(target);
            _camera.fieldOfView = 26f;
            _camera.nearClipPlane = 0.05f;
            _camera.clearFlags = CameraClearFlags.SolidColor;
            _camera.backgroundColor = new Color(0.1f, 0.11f, 0.13f);
            var data = camera.AddComponent<UniversalAdditionalCameraData>();
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            if (!_live)
            {
                _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
                _camera.targetTexture = _target;
                _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            }

            Vector3 back = -new Vector3(0.66f, 0f, 1.14f).normalized;
            Part(PrimitiveType.Cube, null, target + back * 0.75f, new Vector3(4f, 3f, 0.05f), Lit(new Color(0.2f, 0.22f, 0.25f), 0.1f),
                 Quaternion.LookRotation(back));

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1f, 0.95f, 0.87f);
            sun.intensity = 1.7f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(36f, 196f, 0f);
            sun.shadowBias = 0.2f;
            sun.shadowNormalBias = 0.2f;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.45f, 0.48f, 0.55f);
            DynamicGI.UpdateEnvironment();
        }

        static float Ramp(float t, float from, float to) => Mathf.SmoothStep(0f, 1f, Mathf.Clamp01((t - from) / (to - from)));

        static float Window(float t, float from, float to) => Ramp(t, from, from + 0.6f) * (1f - Ramp(t, to - 0.6f, to));

        static Vector3 Path(float t, (float time, Vector3 at)[] keys)
        {
            if (t <= keys[0].time) return keys[0].at;
            for (int i = 1; i < keys.Length; i++)
                if (t < keys[i].time)
                    return Vector3.Lerp(keys[i - 1].at, keys[i].at, Ramp(t, keys[i - 1].time, keys[i].time));
            return keys[keys.Length - 1].at;
        }

        void Animate(float t)
        {
            float yaw = 42f * Mathf.Sin((t - 2.5f) * 2f * Mathf.PI * 0.8f) * Window(t, 2.5f, 8.5f);
            float roll = 26f * Mathf.Sin((t - 9f) * 2f * Mathf.PI * 0.55f) * Window(t, 9f, 12.6f);
            float pitch = 14f * Mathf.Sin((t - 9f) * 2f * Mathf.PI * 1.1f) * Window(t, 9f, 12.6f);
            _head.localRotation = Quaternion.Euler(pitch, yaw, roll);

            // Two beats of gusts with a wandering direction.
            float gust = Window(t, 13f, 18f) * (0.7f + 0.3f * Mathf.Sin(t * 5.5f));
            _hair.wind = new Vector3(-3.4f, 0.4f + 0.5f * Mathf.Sin(t * 9f), -1.2f + 1.3f * Mathf.Sin(t * 3.7f)) * gust;

            _ball.position = Path(t, new[]
            {
                (18.4f, new Vector3(0.9f, 1.50f, 0.10f)),
                (19.6f, new Vector3(0.135f, 1.49f, 0.16f)),
                (20.8f, new Vector3(0.135f, 1.56f, -0.10f)),
                (21.8f, new Vector3(0.02f, 1.52f, -0.17f)),
                (22.6f, new Vector3(-0.2f, 1.55f, -0.09f)),
                (23.6f, new Vector3(-1.4f, 1.50f, 0.10f)),
            });

            float x = Path(t, new[]
            {
                (23.8f, Vector3.zero), (24.35f, new Vector3(0.11f, 0f, 0f)), (25.2f, new Vector3(0.11f, 0f, 0f)),
                (25.75f, new Vector3(-0.11f, 0f, 0f)), (26.6f, new Vector3(-0.11f, 0f, 0f)), (27.15f, Vector3.zero),
            }).x;
            _body.position = new Vector3(x, 0f, 0f);
        }

        void Update()
        {
            if (Finished != null || _hair == null) return;
            if (_live) Animate(Mathf.Repeat(Time.time, Seconds));
            else Animate((_frame - WarmUp) / (float)Fps);
        }

        // After AgesHairWorld has simulated and queued this frame's strands.
        void LateUpdate()
        {
            if (Finished != null || _hair == null) return;
            if (!_capturing && !_live)
            {
                var go = new GameObject("Capture");
                go.AddComponent<HairDemoCapture>().demo = this;
                _capturing = true;
            }
        }

        bool _capturing;

        internal void Capture()
        {
            if (Finished != null) return;
            try
            {
                int shot = _frame++ - WarmUp;
                if (shot < 0) return;
                int still = Array.FindIndex(StillTimes, s => Mathf.RoundToInt(s * Fps) == shot);
                if (!_stills || still >= 0)
                {
                    var request = new RenderPipeline.StandardRequest { destination = _target };
                    RenderPipeline.SubmitRenderRequest(_camera, request);
                    var previous = RenderTexture.active;
                    RenderTexture.active = _target;
                    _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                    _pixels.Apply();
                    RenderTexture.active = previous;
                    string name = _stills ? $"still_{still + 1}.png" : $"frame_{shot:00000}.png";
                    File.WriteAllBytes(System.IO.Path.Combine(_folder, name), _pixels.EncodeToPNG());
                }
                if (shot % Fps == 0)
                {
                    var s = AgesHairWorld.Stats;
                    Debug.Log($"[hair demo] t={shot / Fps}s guides={s.guide_count} contacts={s.contact_count} resets={s.reset_count} " +
                              $"sim_ms={s.frame_ns / 1e6:F2}");
                }
                bool last = _stills ? shot >= Mathf.RoundToInt(StillTimes[StillTimes.Length - 1] * Fps) : shot + 1 >= Seconds * Fps;
                if (!last) return;
                bool ok = AgesHairWorld.Stats.guide_count > 0;
                Debug.Log(ok ? "AGES-PASS hair demo" : "AGES-FAIL hair demo: no guides simulated");
                Finished = ok ? 0 : 1;
            }
            catch (Exception e) { Fail(e); }
        }
    }

    [DefaultExecutionOrder(20000)]
    sealed class HairDemoCapture : MonoBehaviour
    {
        internal HairDemo demo;

        void LateUpdate() => demo.Capture();
    }
}
