// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Storm
{
    /// <summary>
    /// Rain, hail and ice as one particle system that follows the camera. The cost is fixed (a few thousand
    /// stretched quads, no collision, no sub-emitters) so it stays cheap at the peak of the storm.
    /// </summary>
    [AddComponentMenu("AGES/Storm Director/Storm Precipitation Driver")]
    [Icon("Packages/com.twest.ages.storm/Editor/Icons/StormPrecipitationDriver.png")]
    [HelpURL("Packages/com.twest.ages.storm/Documentation~/index.md")]
    public sealed class StormPrecipitationDriver : StormDriver
    {
        [Tooltip("What the particles follow. Empty: the main camera.")]
        public Transform follow;
        [Tooltip("Material for the drops (an unlit, alpha-blended particle material). Empty: one is made from the URP particle shader.")]
        public Material material;
        [Min(100f), Tooltip("Particles per second at full intensity of rain.")]
        public float maxRatePerSecond = 5500f;
        [Min(5f), Tooltip("Width in meters of the area above the camera that drops fall from.")]
        public float areaMeters = 36f;
        [Min(3f), Tooltip("Height in meters above the camera that drops start from.")]
        public float heightMeters = 16f;
        [Range(0f, 1f), Tooltip("How much the wind slants the fall.")]
        public float windSlant = 0.55f;
        [Tooltip("Overall opacity of the drops.")]
        [Range(0f, 1f)] public float opacity = 0.45f;

        ParticleSystem _ps;
        ParticleSystemRenderer _renderer;
        Material _runtimeMaterial;
        Texture2D _texture;
        PrecipitationKind _kind = (PrecipitationKind)(-1);
        float _rate = -1f;
        Vector3 _slant = new Vector3(1e9f, 0, 0);

        public ParticleSystem System => _ps;

        /// <summary>Makes (or finds) the particle system child. Called before the first state is applied.</summary>
        public void EnsureSystem()
        {
            if (_ps != null) return;
            var t = transform.Find("Storm Precipitation");
            GameObject go;
            if (t != null) go = t.gameObject;
            else
            {
                go = new GameObject("Storm Precipitation");
                go.hideFlags = HideFlags.HideAndDontSave;
                go.transform.SetParent(transform, false);
            }
            go.transform.rotation = Quaternion.Euler(90f, 0f, 0f); // forward = down
            _ps = go.GetComponent<ParticleSystem>();
            if (_ps == null) _ps = go.AddComponent<ParticleSystem>();
            _renderer = go.GetComponent<ParticleSystemRenderer>();
            _ps.Stop(true, ParticleSystemStopBehavior.StopEmittingAndClear);
            var main = _ps.main;
            main.loop = true; main.playOnAwake = false; main.prewarm = false;
            main.simulationSpace = ParticleSystemSimulationSpace.World;
            main.maxParticles = Mathf.CeilToInt(maxRatePerSecond * 1.6f);
            main.startLifetime = 0.9f; main.startSpeed = 26f;
            main.startSize = new ParticleSystem.MinMaxCurve(0.025f, 0.04f);
            var shape = _ps.shape;
            shape.enabled = true; shape.shapeType = ParticleSystemShapeType.Box;
            shape.scale = new Vector3(areaMeters, areaMeters, 0.1f);
            var vel = _ps.velocityOverLifetime;
            vel.enabled = true; vel.space = ParticleSystemSimulationSpace.World;
            var em = _ps.emission; em.enabled = true; em.rateOverTime = 0f;
            _renderer.shadowCastingMode = ShadowCastingMode.Off;
            _renderer.receiveShadows = false;
            _renderer.lightProbeUsage = LightProbeUsage.Off;
            _renderer.reflectionProbeUsage = ReflectionProbeUsage.Off;
            _renderer.motionVectorGenerationMode = MotionVectorGenerationMode.ForceNoMotion;
            _renderer.sharedMaterial = ResolveMaterial();
            _kind = (PrecipitationKind)(-1);
            _rate = -1f;
        }

        Material ResolveMaterial()
        {
            if (material != null) return material;
            if (_runtimeMaterial == null) _runtimeMaterial = CreateMaterial();
            return _runtimeMaterial;
        }

        /// <summary>The default drop material: URP unlit particle shader, alpha blended, with a soft round texture.</summary>
        public static Material CreateMaterial()
        {
            var shader = Shader.Find("Universal Render Pipeline/Particles/Unlit") ?? Shader.Find("Sprites/Default");
            var m = new Material(shader) { name = "Storm Precipitation", hideFlags = HideFlags.HideAndDontSave };
            if (m.HasProperty("_Surface")) m.SetFloat("_Surface", 1f);
            if (m.HasProperty("_Blend")) m.SetFloat("_Blend", 0f);
            if (m.HasProperty("_SrcBlend")) m.SetFloat("_SrcBlend", (float)BlendMode.SrcAlpha);
            if (m.HasProperty("_DstBlend")) m.SetFloat("_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
            if (m.HasProperty("_SrcBlendAlpha")) m.SetFloat("_SrcBlendAlpha", (float)BlendMode.One);
            if (m.HasProperty("_DstBlendAlpha")) m.SetFloat("_DstBlendAlpha", (float)BlendMode.OneMinusSrcAlpha);
            if (m.HasProperty("_ZWrite")) m.SetFloat("_ZWrite", 0f);
            m.EnableKeyword("_SURFACE_TYPE_TRANSPARENT");
            m.SetOverrideTag("RenderType", "Transparent");
            m.renderQueue = (int)RenderQueue.Transparent + 100;
            m.SetShaderPassEnabled("ShadowCaster", false);
            var tex = SoftTexture();
            if (m.HasProperty("_BaseMap")) m.SetTexture("_BaseMap", tex);
            if (m.HasProperty("_MainTex")) m.SetTexture("_MainTex", tex);
            return m;
        }

        static Texture2D s_Soft;

        static Texture2D SoftTexture()
        {
            if (s_Soft != null) return s_Soft;
            const int n = 32;
            var t = new Texture2D(n, n, TextureFormat.RGBA32, false, true) { name = "Storm Drop", hideFlags = HideFlags.HideAndDontSave, wrapMode = TextureWrapMode.Clamp };
            var px = new Color32[n * n];
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++)
                {
                    float dx = (x + 0.5f) / n * 2f - 1f, dy = (y + 0.5f) / n * 2f - 1f;
                    float a = Mathf.Clamp01(1f - (dx * dx + dy * dy));
                    a *= a;
                    px[y * n + x] = new Color32(255, 255, 255, (byte)(a * 255f));
                }
            t.SetPixels32(px);
            t.Apply(false, true);
            return s_Soft = t;
        }

        protected override void OnDisable()
        {
            base.OnDisable();
            DestroyHelper();
        }

        void DestroyHelper()
        {
            if (_ps != null)
            {
                var go = _ps.gameObject;
                _ps = null; _renderer = null;
                if (Application.isPlaying) Destroy(go); else DestroyImmediate(go);
            }
            if (_runtimeMaterial != null)
            {
                if (Application.isPlaying) Destroy(_runtimeMaterial); else DestroyImmediate(_runtimeMaterial);
                _runtimeMaterial = null;
            }
        }

        Transform Anchor
        {
            get
            {
                if (follow != null) return follow;
                var cam = Camera.main;
                return cam != null ? cam.transform : transform;
            }
        }

        protected override void Apply(in StormState s)
        {
            EnsureSystem();
            if (_kind != s.Precipitation) { _kind = s.Precipitation; ConfigureKind(_kind); }
            float k = s.Values.precipitation;
            float rate = k < 0.01f ? 0f : maxRatePerSecond * KindRateScale(_kind) * k * k * (3f - 2f * k);
            if (Mathf.Abs(rate - _rate) > maxRatePerSecond * 0.01f || (rate == 0f) != (_rate == 0f))
            {
                _rate = rate;
                var em = _ps.emission;
                em.rateOverTime = rate;
            }
            // Slant: the wind pushes the fall sideways.
            var wind = Quaternion.Euler(0f, s.Values.windDirectionDeg, 0f) * Vector3.forward * (s.Values.windSpeed * windSlant);
            if ((wind - _slant).sqrMagnitude > 0.05f)
            {
                _slant = wind;
                var vel = _ps.velocityOverLifetime;
                vel.x = wind.x; vel.y = 0f; vel.z = wind.z;
            }
            if (!_ps.isPlaying) _ps.Play();
            Place();
        }

        static float KindRateScale(PrecipitationKind k) => k == PrecipitationKind.Hail ? 0.25f : k == PrecipitationKind.Ice ? 0.7f : 1f;

        void ConfigureKind(PrecipitationKind kind)
        {
            var main = _ps.main;
            switch (kind)
            {
                case PrecipitationKind.Hail:
                    main.startSpeed = 30f; main.startLifetime = 0.9f;
                    main.startSize = new ParticleSystem.MinMaxCurve(0.05f, 0.1f);
                    main.startColor = new Color(0.95f, 0.97f, 1f, Mathf.Min(1f, opacity * 2f));
                    _renderer.renderMode = ParticleSystemRenderMode.Stretch;
                    _renderer.velocityScale = 0.012f; _renderer.lengthScale = 1f;
                    break;
                case PrecipitationKind.Ice:
                    main.startSpeed = 14f; main.startLifetime = 1.4f;
                    main.startSize = new ParticleSystem.MinMaxCurve(0.025f, 0.05f);
                    main.startColor = new Color(0.85f, 0.92f, 1f, opacity * 1.2f);
                    _renderer.renderMode = ParticleSystemRenderMode.Stretch;
                    _renderer.velocityScale = 0.025f; _renderer.lengthScale = 1f;
                    break;
                default:
                    main.startSpeed = 26f; main.startLifetime = 0.9f;
                    main.startSize = new ParticleSystem.MinMaxCurve(0.02f, 0.035f);
                    main.startColor = new Color(0.78f, 0.84f, 0.95f, opacity);
                    _renderer.renderMode = ParticleSystemRenderMode.Stretch;
                    _renderer.velocityScale = 0.045f; _renderer.lengthScale = 1f;
                    break;
            }
            var shape = _ps.shape;
            shape.scale = new Vector3(areaMeters, areaMeters, 0.1f);
        }

        void Place()
        {
            if (_ps == null) return;
            _ps.transform.position = Anchor.position + Vector3.up * heightMeters;
        }

        protected override void OnFrame(float dt)
        {
            if (_ps == null) return;
            Place();
            if (!Application.isPlaying) _ps.Simulate(dt, true, false, true);
        }

        protected override void Restore()
        {
            if (_ps != null) { _ps.Stop(true, ParticleSystemStopBehavior.StopEmittingAndClear); }
            _rate = -1f;
            _slant = new Vector3(1e9f, 0, 0);
            DestroyHelper();
        }
    }
}
