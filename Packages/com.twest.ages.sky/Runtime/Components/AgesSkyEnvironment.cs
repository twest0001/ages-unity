// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages;
using Ages.EditorKit;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Components
{
    public enum SkyExposureMode
    {
        [InspectorName("Fixed (10 lx sun)")] Fixed,
        [InspectorName("Physical (EV100)")] Physical,
    }

    /// <summary>
    /// The scene's sky: owns the native sky handle, collects the sky components, sends
    /// what changed, drives the sun's colour and keeps one temporal view per camera.
    /// One per scene; the first enabled one is used.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent]
    [AddComponentMenu("AGES/Sky/Sky Environment")]
    [Icon("Packages/com.twest.ages.sky/Editor/Icons/AgesSkyEnvironment.png")]
    [HelpURL("Packages/com.twest.ages.sky/Documentation~/index.md")]
    public sealed unsafe class AgesSkyEnvironment : SkyBehaviour
    {
        [Tooltip("Quality asset. Empty: the preset below.")]
        public AgesSkyQuality quality;
        [Tooltip("Used when no quality asset is set.")]
        public SkyQualityPreset qualityPreset = SkyQualityPreset.Desktop;

        [Tooltip("Fixed: exposure 1, for the default 10 lux sun. Physical: exposure from EV100, for a sun in real lux.")]
        public SkyExposureMode exposureMode = SkyExposureMode.Fixed;
        [AgesUnit("EV"), Tooltip("Camera exposure value used in physical mode.")]
        public float ev100 = 15f;
        [AgesUnit("EV"), Tooltip("Added on top of the exposure in both modes.")]
        public float exposureCompensation;

        [Tooltip("Light the scene's ambient from the sky (spherical harmonics).")]
        public bool driveAmbient = true;
        [Tooltip("Add what the sky capture cannot see to the ambient: overcast light under the clouds, skylight from directional lights that are not atmosphere lights (a moon), the night sky glow and ground bounce.")]
        public SkyAmbientFillSettings ambientFill = new SkyAmbientFillSettings();
        [Tooltip("Give reflective materials a prefiltered cubemap of the sky.")]
        public bool driveReflections = true;
        [Tooltip("Blend the sky over the camera's skybox (for stars or a space backdrop) instead of replacing it.")]
        public bool keepSkybox;
        [Tooltip("Cloud shadows on lit surfaces, through the sun's light cookie. A cookie you set yourself is left alone.")]
        public bool cloudShadowsOnSurfaces = true;

        /// <summary>Strength of the cloud noise filter (0 off), from the Volumetric Clouds component.</summary>
        internal static float CloudNoiseFilter
        {
            get
            {
                var clouds = SkyRegistry<AgesVolumetricClouds>.First;
                return clouds != null ? clouds.noiseFilter : SkyCloudQualityMap.DefaultFilter;
            }
        }

        public static AgesSkyEnvironment Active => SkyRegistry<AgesSkyEnvironment>.First;

        /// <summary>Luminance multiplier shared by the sun and the sky shaders.</summary>
        public float PreExposure
        {
            get
            {
                float e = exposureMode == SkyExposureMode.Fixed ? 1f : 1f / (1.2f * Mathf.Pow(2f, ev100));
                return Mathf.Clamp(e * Mathf.Pow(2f, exposureCompensation), 1e-12f, 1e6f);
            }
        }

        // ---- native state ----------------------------------------------------

        [RefreshedOnSwap("Acquire or Live before every call")] SkyBackend _backend;
        AgesSky _sky;
        bool _hasSky;
        uint _tickCount;

        /// <summary>Validators run the sky on a library of their own (another host space).</summary>
        [RefreshedOnSwap("a validator's own library, never hot-swapped")] internal SkyBackend? BackendOverride;

        public bool IsReady => _hasSky && _backend.IsValid;

        /// <summary>
        /// Time in seconds that drives histories and the wind clock. Null: real time.
        /// Set it to render a sequence frame by frame (videos, tests).
        /// </summary>
        [System.NonSerialized] public double? TimeOverride;
        internal double Now => TimeOverride ?? Time.realtimeSinceStartupAsDouble;
        public AgesSky SkyHandle => _sky;
        internal SkyBackend Backend => _backend;

        struct Block<T> where T : unmanaged
        {
            public UnityEngine.Object Source;
            public int Version;
            public Matrix4x4 Pose;
            public bool Sent;
            public T Value;
        }

        bool _qualitySent;
        /// <summary>The quality block last sent (flags the renderer branches on).</summary>
        internal Ages.Sky.AgesSkyQuality QualityBlock;
        Block<Ages.Sky.AgesSkyAtmosphere> _atmosphere;
        Block<AgesSkyHeightFog> _fog;
        Block<AgesSkyClouds> _clouds;
        int _qualityKey;

        readonly AgesSkyLight[] _lights = new AgesSkyLight[2];
        Ages.Sky.AgesSkyLight _light0, _light1;
        uint _sentLightCount = uint.MaxValue;

        sealed class Volume
        {
            public AgesSkyFogVolume Handle;
            public int Version;
            public Matrix4x4 Pose;
            public uint Seen;
        }

        readonly Dictionary<AgesLocalFogVolume, Volume> _volumes = new Dictionary<AgesLocalFogVolume, Volume>();
        readonly List<AgesLocalFogVolume> _removed = new List<AgesLocalFogVolume>();

        /// <summary>The temporal state of one camera, in the library and on the GPU.</summary>
        internal sealed class ViewState : IDisposable
        {
            public AgesSkyView View;
            public int Kind;
            public NativeArray<AgesSkyGpuConstants> Constants;
            public NativeArray<AgesSkyGpuFogVolume> FogVolumes;
            public AgesSkyFrameOutput Output;
            public double LastTime = -1;
            public uint LastUsed;
            public uint Frame;
            /// <summary>Frames rendered since the camera last moved or turned.</summary>
            public uint StillFrames;
            /// <summary>Frames in a row the cloud reconstruction had valid history.</summary>
            public uint HistoryFrames;
            public Vector3 Position, Forward;
            public IDisposable Gpu;

            public void Dispose()
            {
                if (Constants.IsCreated) Constants.Dispose();
                if (FogVolumes.IsCreated) FogVolumes.Dispose();
                Gpu?.Dispose();
                Gpu = null;
            }
        }

        readonly Dictionary<(object, int), ViewState> _views = new Dictionary<(object, int), ViewState>();

        /// <summary>The latest evaluated lights (index 0 sun, 1 moon).</summary>
        public AgesSkyLightResult LightResult(int index) => index == 0 ? _result0 : _result1;
        AgesSkyLightResult _result0, _result1;

        /// <summary>LUT version of the library; changes when transmittance inputs change.</summary>
        public uint LutVersion
        {
            get
            {
                if (!IsReady || !Live()) return 0;
                var info = new AgesSkyInfo { size = (uint)sizeof(AgesSkyInfo), version = AgesSkyH.AGES_SKY_INFO_VERSION };
                return _backend.api.sky_info(_backend.ctx, _sky, &info) >= 0 ? info.lut_version : 0;
            }
        }

        protected override bool LoadDefaults() => true;

        // ---- lifetime --------------------------------------------------------

        void OnEnable()
        {
            EnsureDefaults();
            SkyRegistry<AgesSkyEnvironment>.Add(this);
            SkyRuntime.Hook();
            MarkDirty();
        }

        void OnDisable()
        {
            SkyRegistry<AgesSkyEnvironment>.Remove(this);
            RestoreRenderSettings();
            Release();
        }

        /// <summary>Destroys the native sky and every GPU resource. The next tick recreates them.</summary>
        public void Release()
        {
            AmbientGpu?.Dispose();
            AmbientGpu = null;
            CloudNoiseGpu?.Dispose();
            CloudNoiseGpu = null;
            ReleaseCookie();
            _hasProbe = false;
            _reflection = null;
            foreach (var v in _views.Values) v.Dispose();
            _views.Clear();
            _volumes.Clear();
            // Live: the library may have been swapped, closed or reopened behind us.
            if (_hasSky && Live())
            {
                var info = new AgesSkyInfo { size = (uint)sizeof(AgesSkyInfo), version = AgesSkyH.AGES_SKY_INFO_VERSION };
                if (_backend.api.sky_info(_backend.ctx, _sky, &info) >= 0)
                    _backend.api.sky_destroy(_backend.ctx, _sky);
            }
            _hasSky = false;
            _backend = default;
            _qualitySent = false;
            _atmosphere = default;
            _fog = default;
            _clouds = default;
            _sentLightCount = uint.MaxValue;
        }

        /// <summary>
        /// Points _backend at the loaded image before a call that does not go through
        /// Acquire (teardown, queries). A hot swap gives the system a new context and
        /// unloads the old image, so a kept table must never be called; the native sky
        /// moved to the new context with the state. False when no library is loaded:
        /// its objects went with it.
        /// </summary>
        bool Live()
        {
            if (!_backend.IsValid) return false;
            if (_backend.epoch == 0 || _backend.IsCurrent) return true; // epoch 0: a validator's own library
            if (SkySystem.TryGetLoaded(out var b))
            {
                b.metersPerUnit = _backend.metersPerUnit;
                _backend = b;
                return true;
            }
            _backend = default;
            _hasSky = false;
            return false;
        }

        bool Acquire()
        {
            SkyBackend b;
            if (BackendOverride.HasValue) b = BackendOverride.Value;
            else if (!SkySystem.TryGetBackend(out b)) return false;

            if (_hasSky && b.ctx == _backend.ctx && b.epoch == _backend.epoch)
            {
                _backend = b;
                return true;
            }
            if (_hasSky)
            {
                var info = new AgesSkyInfo { size = (uint)sizeof(AgesSkyInfo), version = AgesSkyH.AGES_SKY_INFO_VERSION };
                if (b.api.sky_info(b.ctx, _sky, &info) >= 0)
                {
                    _backend = b; // swapped: state moved to the new image
                    return true;
                }
                Release();
            }
            var desc = new AgesSkyDesc
            {
                size = (uint)sizeof(AgesSkyDesc),
                version = AgesSkyH.AGES_SKY_DESC_VERSION,
                quality_preset = (int)qualityPreset,
            };
            AgesSky sky;
            AgesCore.Check(b.api.sky_create(b.ctx, &desc, &sky), "sky_create");
            _sky = sky;
            _hasSky = true;
            _backend = b;
            return true;
        }

        // ---- per frame -------------------------------------------------------

        /// <summary>Sends changed settings and updates the sun. Cheap when nothing changed.</summary>
        public void Tick()
        {
            if (!isActiveAndEnabled || !Acquire()) return;
            _tickCount++;
            try
            {
                PushQuality();
                PushAtmosphere();
                PushFog();
                PushClouds();
                PushLights();
                PushVolumes();
                PruneViews();
            }
            catch (AgesException e)
            {
                Debug.LogError("[ages:sky] " + e.Message, this);
            }
        }

        void Check(int result, string what) => AgesCore.Check(result, what);

        static bool Same<T>(ref T a, ref T b) where T : unmanaged =>
            UnsafeUtility.MemCmp(UnsafeUtility.AddressOf(ref a), UnsafeUtility.AddressOf(ref b), sizeof(T)) == 0;

        bool Changed<T>(ref Block<T> block, SkyBehaviour source, Matrix4x4 pose) where T : unmanaged =>
            !block.Sent || block.Source != (UnityEngine.Object)source ||
            (source != null && block.Version != source.Version) || block.Pose != pose;

        void Remember<T>(ref Block<T> block, SkyBehaviour source, Matrix4x4 pose, in T value) where T : unmanaged
        {
            block.Source = source;
            block.Version = source != null ? source.Version : 0;
            block.Pose = pose;
            block.Value = value;
            block.Sent = true;
        }

        void PushQuality()
        {
            AgesSkyQuality asset = quality != null ? quality.Resolve() : null;
            var clouds = SkyRegistry<AgesVolumetricClouds>.First;
            var level = clouds != null ? clouds.cloudQuality : SkyCloudQuality.FromQualitySettings;
            int key = asset != null ? HashCode.Combine(asset, asset.Version, (int)level) : HashCode.Combine((int)qualityPreset, 1, (int)level);
            if (_qualitySent && key == _qualityKey) return;

            var preset = asset != null ? asset.preset : qualityPreset;
            var q = new Ages.Sky.AgesSkyQuality
            {
                size = (uint)sizeof(Ages.Sky.AgesSkyQuality),
                version = AgesSkyH.AGES_SKY_QUALITY_VERSION,
            };
            Check(_backend.api.quality_preset(_backend.ctx, (int)preset, &q), "quality_preset");
            if (asset != null && asset.customise) NativeMap.ToNative(asset.settings, ref q);
            SkyCloudQualityMap.Apply(level, ref q);
            Check(_backend.api.set_quality(_backend.ctx, _sky, &q), "set_quality");
            QualityBlock = q;
            _qualityKey = key;
            _qualitySent = true;
        }

        static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };

        void PushAtmosphere()
        {
            var c = SkyRegistry<AgesSkyAtmosphere>.First;
            var pose = c != null ? Matrix4x4.Translate(c.transform.position) : Matrix4x4.identity;
            if (!Changed(ref _atmosphere, c, pose)) return;
            if (c != null && !c.EnsureDefaults()) return;

            var n = new Ages.Sky.AgesSkyAtmosphere
            {
                size = (uint)sizeof(Ages.Sky.AgesSkyAtmosphere),
                version = AgesSkyH.AGES_SKY_ATMOSPHERE_VERSION,
            };
            Check(_backend.api.default_atmosphere(_backend.ctx, &n), "default_atmosphere");
            if (c != null)
            {
                NativeMap.ToNative(c.settings, ref n);
                n.position = Vec(c.transform.position);
                n.enabled = 1;
            }
            else n.enabled = 0;
            Check(_backend.api.set_atmosphere(_backend.ctx, _sky, &n), "set_atmosphere");
            Remember(ref _atmosphere, c, pose, n);
        }

        void PushFog()
        {
            var c = SkyRegistry<AgesHeightFog>.First;
            var pose = c != null ? Matrix4x4.Translate(c.transform.position) : Matrix4x4.identity;
            if (!Changed(ref _fog, c, pose)) return;
            if (c != null && !c.EnsureDefaults()) return;

            var n = new Ages.Sky.AgesSkyHeightFog
            {
                size = (uint)sizeof(Ages.Sky.AgesSkyHeightFog),
                version = AgesSkyH.AGES_SKY_HEIGHT_FOG_VERSION,
            };
            Check(_backend.api.default_height_fog(_backend.ctx, &n), "default_height_fog");
            if (c != null)
            {
                NativeMap.ToNative(c.settings, ref n);
                n.origin = Vec(c.transform.position);
                n.enabled = 1;
                if (c.inscatteringCubemap != null)
                {
                    n.flags |= AgesSkyH.AGES_SKY_FOG_INSCATTERING_TEXTURE;
                    n.inscattering_texture_mip_count = c.inscatteringCubemap.mipmapCount;
                }
                else n.flags &= ~AgesSkyH.AGES_SKY_FOG_INSCATTERING_TEXTURE;
            }
            else n.enabled = 0;
            Check(_backend.api.set_height_fog(_backend.ctx, _sky, &n), "set_height_fog");
            Remember(ref _fog, c, pose, n);
        }

        /// <summary>The height fog block last sent (for shader keywords and the cubemap).</summary>
        internal Ages.Sky.AgesSkyHeightFog FogBlock => _fog.Value;
        internal AgesHeightFog FogComponent => (AgesHeightFog)_fog.Source;
        internal uint CloudSeed => _clouds.Value.model.seed;
        internal IDisposable CloudNoiseGpu;

        // ---- cloud shadows on surfaces ---------------------------------------

        RenderTexture _cookie;
        Light _cookieLight;

        internal RenderTexture CloudCookie(int size)
        {
            if (_cookie != null) return _cookie;
            _cookie = new RenderTexture(size, size, 0, UnityEngine.Experimental.Rendering.GraphicsFormat.R8_UNorm)
            {
                name = "AgesSkyCloudCookie",
                enableRandomWrite = true,
                wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            _cookie.Create();
            // No shadow until the first dispatch.
            var active = RenderTexture.active;
            RenderTexture.active = _cookie;
            GL.Clear(false, true, Color.white);
            RenderTexture.active = active;
            return _cookie;
        }

        /// <summary>Puts the cloud cookie on the sun. False when the light has a cookie of its own.</summary>
        internal bool SetCloudCookie(Light light, Texture cookie, Vector2 size, Vector2 offset)
        {
            if (_cookieLight != light) ClearCloudCookie();
            if (light.cookie != null && light.cookie != cookie) return false;
            _cookieLight = light;
            light.cookie = cookie;
            var data = light.GetUniversalAdditionalLightData();
            data.lightCookieSize = size;
            data.lightCookieOffset = offset;
            return true;
        }

        internal void ClearCloudCookie()
        {
            if (_cookieLight != null && _cookieLight.cookie == _cookie) _cookieLight.cookie = null;
            _cookieLight = null;
        }

        void ReleaseCookie()
        {
            ClearCloudCookie();
            if (_cookie == null) return;
            _cookie.Release();
            if (Application.isPlaying) Destroy(_cookie);
            else DestroyImmediate(_cookie);
            _cookie = null;
        }

        void PushClouds()
        {
            var c = SkyRegistry<AgesVolumetricClouds>.First;
            if (!Changed(ref _clouds, c, Matrix4x4.identity)) return;
            if (c != null && !c.EnsureDefaults()) return;

            var n = new Ages.Sky.AgesSkyClouds
            {
                size = (uint)sizeof(Ages.Sky.AgesSkyClouds),
                version = AgesSkyH.AGES_SKY_CLOUDS_VERSION,
            };
            Check(_backend.api.default_clouds(_backend.ctx, &n), "default_clouds");
            if (c != null)
            {
                NativeMap.ToNative(c.settings, ref n);
                n.enabled = 1;
            }
            else n.enabled = 0;
            Check(_backend.api.set_clouds(_backend.ctx, _sky, &n), "set_clouds");
            Remember(ref _clouds, c, Matrix4x4.identity, n);
        }

        void PushLights()
        {
            _lights[0] = _lights[1] = null;
            foreach (var l in SkyRegistry<AgesSkyLight>.All)
                if (l != null && _lights[Mathf.Clamp(l.index, 0, 1)] == null)
                    _lights[Mathf.Clamp(l.index, 0, 1)] = l;

            var blocks = stackalloc Ages.Sky.AgesSkyLight[2];
            uint count = 0;
            for (int i = 0; i < 2; i++)
            {
                var n = new Ages.Sky.AgesSkyLight();
                Check(_backend.api.default_light(_backend.ctx, &n), "default_light");
                var c = _lights[i];
                if (c != null && c.EnsureDefaults())
                {
                    NativeMap.ToNative(c.settings, ref n);
                    n.direction_to_light = Vec(c.DirectionToLight);
                    count = (uint)i + 1;
                }
                else n.flags &= ~AgesSkyH.AGES_SKY_LIGHT_ENABLED;
                blocks[i] = n;
            }

            var b0 = blocks[0];
            var b1 = blocks[1];
            if (count != _sentLightCount || !Same(ref b0, ref _light0) || !Same(ref b1, ref _light1))
            {
                Check(_backend.api.set_lights(_backend.ctx, _sky, blocks, count), "set_lights");
                _sentLightCount = count;
                _light0 = b0;
                _light1 = b1;
            }

            var results = stackalloc AgesSkyLightResult[2];
            Check(_backend.api.lights_evaluate(_backend.ctx, _sky, results, 2), "lights_evaluate");
            _result0 = results[0];
            _result1 = results[1];

            // URP's lights have no 1/pi in their diffuse term, UE's do: divide here so a
            // surface and the sky it sits under agree.
            float scale = PreExposure / Mathf.PI;
            for (int i = 0; i < 2; i++)
            {
                if (_lights[i] == null) continue;
                var e = results[i].ground_illuminance_lux;
                _lights[i].Apply(new Color(e.r * scale, e.g * scale, e.b * scale, 1f));
            }
        }

        /// <summary>The component lighting atmosphere light 0 or 1, if any.</summary>
        public AgesSkyLight LightComponent(int index) => _lights[Mathf.Clamp(index, 0, 1)];

        void PushVolumes()
        {
            var all = SkyRegistry<AgesLocalFogVolume>.All;
            for (int i = 0; i < all.Count; i++)
            {
                var c = all[i];
                if (c == null || !c.EnsureDefaults()) continue;
                var pose = c.transform.localToWorldMatrix;
                if (_volumes.TryGetValue(c, out var v))
                {
                    v.Seen = _tickCount;
                    if (v.Version == c.Version && v.Pose == pose) continue;
                    var desc = Describe(c);
                    var handle = v.Handle;
                    Check(_backend.api.fog_volumes_update(_backend.ctx, _sky, &handle, &desc, 1), "fog_volumes_update");
                    v.Version = c.Version;
                    v.Pose = pose;
                }
                else
                {
                    if (_volumes.Count >= AgesSkyH.AGES_SKY_MAX_FOG_VOLUMES) break;
                    var desc = Describe(c);
                    AgesSkyFogVolume handle;
                    Check(_backend.api.fog_volume_create(_backend.ctx, _sky, &desc, &handle), "fog_volume_create");
                    _volumes[c] = new Volume { Handle = handle, Version = c.Version, Pose = pose, Seen = _tickCount };
                }
            }

            _removed.Clear();
            foreach (var pair in _volumes)
                if (pair.Value.Seen != _tickCount) _removed.Add(pair.Key);
            foreach (var key in _removed)
            {
                Check(_backend.api.fog_volume_destroy(_backend.ctx, _sky, _volumes[key].Handle), "fog_volume_destroy");
                _volumes.Remove(key);
            }
        }

        AgesSkyFogVolumeDesc Describe(AgesLocalFogVolume c)
        {
            var n = new AgesSkyFogVolumeDesc();
            Check(_backend.api.default_fog_volume(_backend.ctx, &n), "default_fog_volume");
            NativeMap.ToNative(c.settings, ref n);
            var t = c.transform;
            var rot = t.rotation;
            var scale = t.lossyScale;
            n.transform.rot = new AgesQuat { x = rot.x, y = rot.y, z = rot.z, w = rot.w };
            n.transform.pos = Vec(t.position);
            n.transform.scale = Vec(new Vector3(Mathf.Abs(scale.x), Mathf.Abs(scale.y), Mathf.Abs(scale.z)));
            n.enabled = 1;
            return n;
        }

        // ---- views -----------------------------------------------------------

        /// <summary>The views alive now, for the debugger.</summary>
        internal IEnumerable<(object owner, int kind, ViewState state)> Views
        {
            get
            {
                foreach (var pair in _views) yield return (pair.Key.Item1, pair.Key.Item2, pair.Value);
            }
        }

        /// <summary>The view of (owner, kind), created on first use.</summary>
        internal ViewState GetView(object owner, int kind)
        {
            // A hot swap moves the function table: never call a stale one.
            if (!IsReady || !Acquire()) return null;
            if (!_views.TryGetValue((owner, kind), out var state))
            {
                if (_views.Count >= AgesSkyH.AGES_SKY_MAX_VIEWS) return null;
                var desc = new AgesSkyViewDesc
                {
                    size = (uint)sizeof(AgesSkyViewDesc),
                    version = AgesSkyH.AGES_SKY_VIEW_DESC_VERSION,
                    kind = kind,
                };
                AgesSkyView view;
                Check(_backend.api.view_create(_backend.ctx, _sky, &desc, &view), "view_create");
                state = new ViewState
                {
                    View = view,
                    Kind = kind,
                    Constants = new NativeArray<AgesSkyGpuConstants>(1, Allocator.Persistent),
                    FogVolumes = new NativeArray<AgesSkyGpuFogVolume>((int)AgesSkyH.AGES_SKY_MAX_FOG_VOLUMES_PER_VIEW, Allocator.Persistent),
                };
                _views[(owner, kind)] = state;
            }
            state.LastUsed = _tickCount;
            return state;
        }

        /// <summary>
        /// True while a camera is still and the clouds have not settled yet: an editor view that
        /// repaints only on demand should repaint until this is false.
        /// </summary>
        public bool CloudsConverging
        {
            get
            {
                double now = Now;
                foreach (var pair in _views)
                {
                    var v = pair.Value;
                    if (v.Kind == AgesSkyH.AGES_SKY_VIEW_MAIN && v.StillFrames < SkyCloudQualityMap.ConvergeFrames &&
                        (v.Output.passes & AgesSkyH.AGES_SKY_PASS_CLOUDS) != 0 && now - v.LastTime < 1.0)
                        return true;
                }
                return false;
            }
        }

        /// <summary>Frames in a row the main camera's cloud reconstruction has kept its history (0 after a reset).</summary>
        public uint CloudHistoryFrames
        {
            get
            {
                uint most = 0;
                foreach (var pair in _views)
                    if (pair.Value.Kind == AgesSkyH.AGES_SKY_VIEW_MAIN && pair.Value.HistoryFrames > most)
                        most = pair.Value.HistoryFrames;
                return most;
            }
        }

        internal bool BuildFrame(ViewState state, AgesSkyFrameInput input)
        {
            if (!IsReady || !Acquire()) return false;
            input.size = (uint)sizeof(AgesSkyFrameInput);
            input.version = AgesSkyH.AGES_SKY_FRAME_INPUT_VERSION;
            var output = new AgesSkyFrameOutput
            {
                size = (uint)sizeof(AgesSkyFrameOutput),
                version = AgesSkyH.AGES_SKY_FRAME_OUTPUT_VERSION,
            };
            var volumes = AgesCore.View(state.FogVolumes);
            var constants = (AgesSkyGpuConstants*)state.Constants.GetUnsafePtr();
            int r = _backend.api.build_frame(_backend.ctx, _sky, state.View, &input, &output, constants, &volumes);
            if (r < 0)
            {
                Debug.LogError($"[ages:sky] build_frame: {AgesCore.ResultName(r)}", this);
                return false;
            }
            state.Output = output;
            state.HistoryFrames = constants->clouds.render.w != 0u ? state.HistoryFrames + 1u : 0u;
            return true;
        }

        readonly List<(object, int)> _stale = new List<(object, int)>();

        void PruneViews()
        {
            _stale.Clear();
            foreach (var pair in _views)
            {
                bool dead = pair.Key.Item1 is UnityEngine.Object o && o == null;
                if (dead || _tickCount - pair.Value.LastUsed > 600) _stale.Add(pair.Key);
            }
            foreach (var key in _stale)
            {
                var state = _views[key];
                _backend.api.view_destroy(_backend.ctx, _sky, state.View);
                state.Dispose();
                _views.Remove(key);
            }
        }

        // ---- ambient and reflections ------------------------------------------

        bool _ambientSaved, _reflectionSaved;
        AmbientMode _savedAmbientMode;
        SphericalHarmonicsL2 _savedProbe, _probe;
        DefaultReflectionMode _savedReflectionMode;
        Texture _savedReflection, _reflection;
        bool _hasProbe;

        /// <summary>The ambient probe captured from the clear sky (zero until the first capture).</summary>
        public SphericalHarmonicsL2 AmbientProbe => _probe;
        /// <summary>The probe written to RenderSettings: the capture plus <see cref="ambientFill"/>.</summary>
        public SphericalHarmonicsL2 EffectiveAmbientProbe => ambientFill != null && ambientFill.enabled ? FilledProbe() : _probe;
        public Texture ReflectionTexture => _reflection;

        /// <summary>The renderer's capture and prefilter targets.</summary>
        internal IDisposable AmbientGpu;
        /// <summary>Pre-exposure the current probe was captured with.</summary>
        internal float ProbePreExposure { get; private set; } = 1f;
        internal bool HasProbe => _hasProbe;

        internal void SetAmbientProbe(SphericalHarmonicsL2 probe, float preExposure)
        {
            ProbePreExposure = preExposure;
            _probe = probe;
            _hasProbe = true;
            ApplyRenderSettings();
        }

        internal void SetReflection(Texture cube)
        {
            _reflection = cube;
            ApplyRenderSettings();
        }

        /// <summary>Writes the probe and cubemap into RenderSettings (again).</summary>
        public void ApplyRenderSettings()
        {
            if (Active != this) return;
            if (driveAmbient && _hasProbe)
            {
                if (!_ambientSaved)
                {
                    _savedAmbientMode = RenderSettings.ambientMode;
                    _savedProbe = RenderSettings.ambientProbe;
                    _ambientSaved = true;
                }
                RenderSettings.ambientMode = AmbientMode.Custom;
                RenderSettings.ambientProbe = EffectiveAmbientProbe;
            }
            if (driveReflections && _reflection != null)
            {
                if (!_reflectionSaved)
                {
                    _savedReflectionMode = RenderSettings.defaultReflectionMode;
                    _savedReflection = RenderSettings.customReflectionTexture;
                    _reflectionSaved = true;
                }
                RenderSettings.defaultReflectionMode = DefaultReflectionMode.Custom;
                RenderSettings.customReflectionTexture = _reflection;
            }
        }

        // ---- ambient fill ------------------------------------------------------

        readonly List<Light> _sceneLights = new List<Light>();
        float _sceneLightsAt = float.NegativeInfinity;
        readonly SkyFillLight[] _fillLights = new SkyFillLight[8];

        /// <summary>Sky state for the fill: cloud cover and transmittance from the Volumetric Clouds component.</summary>
        internal SkyFillSky FillSky()
        {
            var f = ambientFill;
            // Fixed exposure scales the world so the sun is 10 lux instead of about 100 000.
            float luxScale = exposureMode == SkyExposureMode.Fixed ? 1e-4f : 1f;
            var sky = new SkyFillSky
            {
                cloudTransmittance = Color.white,
                groundAlbedo = f.groundAlbedo,
                clearSkyScatter = f.clearSkyScatter,
                nightSky = SkyAmbientFill.NightSkyRadiance(PreExposure, f.nightSkyLux * luxScale),
            };
            var clouds = SkyRegistry<AgesVolumetricClouds>.First;
            if (f.overcast && clouds != null && clouds.isActiveAndEnabled && clouds.settings != null && clouds.settings.model != null)
            {
                var m = clouds.settings.model;
                sky.cloudCover = Mathf.Clamp01(m.coverage);
                sky.cloudTransmittance = SkyAmbientFill.CloudTransmittance(m.densityPerM, clouds.settings.layerHeightKm * 1000f, m.phaseG, m.albedo);
            }
            return sky;
        }

        /// <summary>Directional lights for the fill: the atmosphere lights, then (if enabled) the scene's other directional lights.</summary>
        internal int FillLights(SkyFillLight[] into)
        {
            int n = 0;
            for (int i = 0; i < 2 && n < into.Length; i++)
            {
                var l = _lights[i] != null ? _lights[i].Light : null;
                if (l != null && l.isActiveAndEnabled && l.intensity > 0f)
                    into[n++] = new SkyFillLight { directionToLight = -l.transform.forward, color = LinearColor(l), inCapture = true };
            }
            if (!ambientFill.sceneLights) return n;
            float now = Time.realtimeSinceStartup;
            if (now - _sceneLightsAt > 1f || now < _sceneLightsAt)
            {
                SceneDirectionalLights(_sceneLights);
                _sceneLightsAt = now;
            }
            foreach (var l in _sceneLights)
            {
                if (n >= into.Length) break;
                if (l == null || l.type != LightType.Directional || !l.isActiveAndEnabled || l.intensity <= 0f) continue;
                if ((_lights[0] != null && _lights[0].Light == l) || (_lights[1] != null && _lights[1].Light == l)) continue;
                into[n++] = new SkyFillLight { directionToLight = -l.transform.forward, color = LinearColor(l), inCapture = false };
            }
            return n;
        }

        /// <summary>
        /// The directional lights in loaded scenes, including lights made at runtime with HideFlags.DontSave
        /// (FindObjectsByType skips those), without prefab and other asset lights.
        /// </summary>
        internal static void SceneDirectionalLights(List<Light> into)
        {
            into.Clear();
            foreach (var l in Resources.FindObjectsOfTypeAll<Light>())
                if (l != null && l.type == LightType.Directional && l.gameObject.scene.IsValid()) into.Add(l);
        }

        /// <summary>A light's colour × intensity as URP shades it.</summary>
        internal static Color LinearColor(Light l)
        {
            var c = QualitySettings.activeColorSpace == ColorSpace.Linear ? l.color.linear : l.color;
            if (l.useColorTemperature && GraphicsSettings.lightsUseColorTemperature)
                c *= Mathf.CorrelatedColorTemperatureToRGB(l.colorTemperature);
            return c * l.intensity;
        }

        SphericalHarmonicsL2 FilledProbe()
        {
            int n = FillLights(_fillLights);
            return SkyAmbientFill.Compose(_probe, new ReadOnlySpan<SkyFillLight>(_fillLights, 0, n), FillSky());
        }

        /// <summary>Puts the scene's own ambient and reflection back (disable, or before saving).</summary>
        public void RestoreRenderSettings()
        {
            ClearCloudCookie();
            if (_ambientSaved)
            {
                RenderSettings.ambientMode = _savedAmbientMode;
                RenderSettings.ambientProbe = _savedProbe;
                _ambientSaved = false;
            }
            if (_reflectionSaved)
            {
                RenderSettings.defaultReflectionMode = _savedReflectionMode;
                RenderSettings.customReflectionTexture = _savedReflection;
                _reflectionSaved = false;
            }
        }
    }
}
