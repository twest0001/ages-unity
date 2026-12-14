// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Sky.Components;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Rendering
{
    /// <summary>
    /// Everything the sky does for one camera, after the skybox and before
    /// transparents: LUTs, volumes, the sky behind the scene, fog over it, and the
    /// fog volume transparent materials sample.
    /// </summary>
    internal sealed unsafe partial class AgesSkyRenderPass : ScriptableRenderPass
    {
        static readonly Vector3Int s_TranslucencySize = new Vector3Int(48, 27, 64);
        const float TranslucencyFirstDepthMeters = 10f;

        static readonly int s_TranslucencyFog = Shader.PropertyToID("_AgesSkyTranslucencyFog");
        static readonly int s_TranslucencyParams = Shader.PropertyToID("_AgesSkyTranslucencyParams");
        static readonly ProfilingSampler s_Luts = new ProfilingSampler("AGES Sky LUTs");
        static readonly ProfilingSampler s_Fog = new ProfilingSampler("AGES Sky Fog Volumes");
        static readonly ProfilingSampler s_Composite = new ProfilingSampler("AGES Sky Composite");
        static readonly ProfilingSampler s_Ambient = new ProfilingSampler("AGES Sky Ambient");

        readonly SkyShaderSet _shaders;
        readonly Material _composite;
        readonly MaterialPropertyBlock _block = new MaterialPropertyBlock();
        readonly SkyBindings _bindings = new SkyBindings();
        readonly SkyBindings _captureBindings = new SkyBindings();
        readonly SkyLocalLights _localLights = new SkyLocalLights();

        class PassData
        {
            public AgesSkyRenderPass pass;
            public AgesSkyEnvironment env;
            public AgesSkyFrameOutput output;
            public SkyViewGpu gpu;
            public uint dirty;
            public TextureHandle color, depth, shadow;
            public int mainLight;
            public bool drawSky, drawFog, translucency;
            public float farDepth;
            public bool cameraCut;
            public Vector3 cameraPosition;
            public float denoise;
            public AgesSkyGpuClouds clouds;
            public CookieJob cookie;
            public int localLightCount; // point and spot lights for the clouds (SkyLocalLights)

            public bool ambient;
            public AgesSkyFrameOutput captureOutput;
            public SkyViewGpu captureGpu;
            public uint captureDirty;
        }

        public AgesSkyRenderPass(SkyShaderSet shaders)
        {
            _shaders = shaders;
            _composite = CoreUtils.CreateEngineMaterial(shaders.composite);
            if (shaders.composite != null && !shaders.composite.isSupported)
                Debug.LogError($"AGES Sky: {shaders.composite.name} did not compile for this player: no sky, clouds or fog will draw. " +
                               "Player builds fail on this (SkyShaderBuildGuard); check the build log for the shader error or compiler timeout.");
            renderPassEvent = RenderPassEvent.AfterRenderingSkybox;
            requiresIntermediateTexture = true;
        }

        public void Dispose()
        {
            CoreUtils.Destroy(_composite);
            _localLights.Dispose();
        }

        public static void ClearGlobals()
        {
            Shader.SetGlobalVector(s_TranslucencyParams, Vector4.zero);
            SkyBindings.BindFallbackBuffers();
        }

        // ---- recording (main thread) ------------------------------------------

        // One camera's frame, built once and shared by the shadow pass and the main pass.
        struct Frame
        {
            public Camera camera;
            public AgesSkyEnvironment env;
            public AgesSkyEnvironment.ViewState state;
            public SkyViewGpu gpu;
            public AgesSkyFrameInput input;
            public bool fogShown;
        }

        Frame _frame;

        bool Build(ContextContainer frameData, out Frame frame)
        {
            frame = default;
            var env = AgesSkyEnvironment.Active;
            if (env == null || !env.IsReady) return false;
            var cameraData = frameData.Get<UniversalCameraData>();
            var camera = cameraData.camera;
            bool reflection = camera.cameraType == CameraType.Reflection;
            var state = env.GetView(camera, reflection ? AgesSkyH.AGES_SKY_VIEW_REFLECTION : AgesSkyH.AGES_SKY_VIEW_MAIN);
            if (state == null) return false;

            var desc = cameraData.cameraTargetDescriptor;
            var view = cameraData.GetViewMatrix();
            var jittered = cameraData.GetProjectionMatrix();
            var projection = jittered;
            var plain = camera.projectionMatrix;
            projection.m02 = plain.m02;
            projection.m12 = plain.m12;
            projection.m03 = plain.m03;
            projection.m13 = plain.m13;

            bool fogShown = camera.cameraType != CameraType.SceneView || CoreUtils.IsSceneViewFogEnabled(camera);
            // The main pass asks for an intermediate target, which URP renders flipped
            // wherever texture rows start at the top.
            var input = Input(env, state, view, projection, jittered, true, desc.width, desc.height,
                              camera.nearClipPlane, camera.orthographic, fogShown);
            if (!env.BuildFrame(state, input)) return false;

            var gpu = state.Gpu as SkyViewGpu;
            if (gpu == null) state.Gpu = gpu = new SkyViewGpu();
            var output = state.Output;
            if (gpu.Ensure(output.sizes)) gpu.PendingDirty = ~0u;
            gpu.PendingDirty |= output.dirty;
            gpu.Constants.SetData(state.Constants);
            if (output.fog_volume_count > 0)
                gpu.FogInstances.SetData(state.FogVolumes, 0, 0, (int)output.fog_volume_count);

            frame = new Frame { camera = camera, env = env, state = state, gpu = gpu, input = input, fogShown = fogShown };
            return true;
        }

        static void Fill(PassData data, in Frame frame)
        {
            data.env = frame.env;
            data.output = frame.state.Output;
            data.gpu = frame.gpu;
            data.cameraCut = (frame.input.flags & AgesSkyH.AGES_SKY_FRAME_CAMERA_CUT) != 0;
            data.cameraPosition = frame.camera != null ? frame.camera.transform.position : Vector3.zero;
            data.clouds = frame.state.Constants[0].clouds;
            data.denoise = AgesSkyEnvironment.CloudNoiseFilter;
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var cameraData = frameData.Get<UniversalCameraData>();
            var resources = frameData.Get<UniversalResourceData>();
            var camera = cameraData.camera;
            Frame frame = _frame;
            bool built = frame.camera == camera;
            _frame = default;
            if (!resources.cameraDepthTexture.IsValid() || (!built && !Build(frameData, out frame)))
            {
                ClearGlobals();
                return;
            }
            var env = frame.env;
            bool reflection = camera.cameraType == CameraType.Reflection;

            using var builder = renderGraph.AddUnsafePass<PassData>("AGES Sky", out var data);
            data.pass = this;
            Fill(data, frame);
            data.color = resources.activeColorTexture;
            data.depth = resources.cameraDepthTexture;
            data.shadow = resources.mainShadowsTexture;
            var lightData = frameData.Get<UniversalLightData>();
            data.mainLight = MainAtmosphereLight(env, lightData);
            // Clouds lit by point and spot lights: game and scene views, as the original.
            data.localLightCount = !reflection && (env.QualityBlock.cloud_flags & AgesSkyH.AGES_SKY_CLOUD_LOCAL_LIGHTS) != 0
                ? _localLights.Gather(lightData, new Vector3((float)frame.input.camera_position[0],
                    (float)frame.input.camera_position[1], (float)frame.input.camera_position[2]), env.PreExposure)
                : 0;
            // The scene view clears to a colour when its skybox toggle is off.
            data.drawSky = camera.cameraType != CameraType.SceneView || camera.clearFlags == CameraClearFlags.Skybox;
            data.drawFog = frame.fogShown;
            data.translucency = !reflection;
            data.farDepth = Mathf.Max(camera.farClipPlane, 1000f);
            data.ambient = false;
            if (camera.cameraType == CameraType.Game || camera.cameraType == CameraType.SceneView)
                PrepareAmbient(env, data);

            _composite.SetFloat("_AgesSkySrcBlend", (float)UnityEngine.Rendering.BlendMode.One);
            _composite.SetFloat("_AgesSkyDstBlend",
                (float)(env.keepSkybox ? UnityEngine.Rendering.BlendMode.SrcAlpha : UnityEngine.Rendering.BlendMode.Zero));

            builder.UseTexture(data.color, AccessFlags.ReadWrite);
            builder.UseTexture(data.depth);
            if (data.shadow.IsValid()) builder.UseTexture(data.shadow);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
                d.pass.Execute(d, CommandBufferHelpers.GetNativeCommandBuffer(context.cmd)));
        }

        static AgesSkyFrameInput Input(AgesSkyEnvironment env, AgesSkyEnvironment.ViewState state, Matrix4x4 view,
                                       Matrix4x4 projection, Matrix4x4 jittered, bool flipped, int width, int height,
                                       float near, bool orthographic, bool fogShown)
        {
            var toWorld = view.inverse;
            Vector3 position = toWorld.GetColumn(3);
            Vector3 forward = -((Vector3)toWorld.GetColumn(2)).normalized;

            uint clip = 0;
            if (SystemInfo.graphicsDeviceType != GraphicsDeviceType.OpenGLCore &&
                SystemInfo.graphicsDeviceType != GraphicsDeviceType.OpenGLES3)
                clip |= AgesSkyH.AGES_SKY_CLIP_DEPTH_ZERO_TO_ONE;
            if (SystemInfo.usesReversedZBuffer) clip |= AgesSkyH.AGES_SKY_CLIP_REVERSED_Z;
            if (SystemInfo.graphicsUVStartsAtTop) clip |= AgesSkyH.AGES_SKY_CLIP_UV_Y_DOWN;
            if (orthographic) clip |= AgesSkyH.AGES_SKY_CLIP_ORTHOGRAPHIC;

            var rotation = view;
            rotation.m03 = rotation.m13 = rotation.m23 = 0f;
            var gpu = GL.GetGPUProjectionMatrix(projection, flipped);
            var clipFromRelative = gpu * rotation;

            // The jitter as pixels: where a point on the axis moves.
            var point = new Vector4(0f, 0f, -1f, 1f);
            Vector4 a = gpu * point, b = GL.GetGPUProjectionMatrix(jittered, flipped) * point;
            float sign = SystemInfo.graphicsUVStartsAtTop ? -1f : 1f;
            var jitter = new Vector2((b.x / b.w - a.x / a.w) * 0.5f * width,
                                     (b.y / b.w - a.y / a.w) * sign * 0.5f * height);

            double now = env.Now;
            float dt = state.LastTime < 0 ? 0f : Mathf.Clamp((float)(now - state.LastTime), 0f, 0.5f);
            bool cut = state.LastTime < 0 || (position - state.Position).sqrMagnitude > 50f * 50f ||
                       Vector3.Dot(forward, state.Forward) < 0.5f;
            bool moved = cut || (position - state.Position).sqrMagnitude > 1e-8f ||
                         Vector3.Dot(forward, state.Forward) < 0.9999999f;
            state.StillFrames = moved ? 0u : state.StillFrames + 1u;
            state.LastTime = now;
            state.Position = position;
            state.Forward = forward;

            var input = new AgesSkyFrameInput
            {
                camera_forward = new AgesVec3 { x = forward.x, y = forward.y, z = forward.z },
                clip_flags = clip,
                jitter_pixels = new AgesVec3 { x = jitter.x, y = jitter.y },
                near_plane = Mathf.Max(near, 1e-4f),
                viewport_width = (uint)Mathf.Max(width, 1),
                viewport_height = (uint)Mathf.Max(height, 1),
                buffer_width = (uint)Mathf.Max(width, 1),
                buffer_height = (uint)Mathf.Max(height, 1),
                frame_index = state.Frame++,
                flags = (cut ? AgesSkyH.AGES_SKY_FRAME_CAMERA_CUT : 0u) |
                        (fogShown ? AgesSkyH.AGES_SKY_FRAME_FOG_SHOW : 0u),
                delta_time = dt,
                pre_exposure = env.PreExposure,
            };
            input.camera_position[0] = position.x;
            input.camera_position[1] = position.y;
            input.camera_position[2] = position.z;
            for (int i = 0; i < 16; i++) input.camera_relative_to_clip[i] = clipFromRelative[i];
            return input;
        }

        static int MainAtmosphereLight(AgesSkyEnvironment env, UniversalLightData lights)
        {
            int main = lights.mainLightIndex;
            if (main < 0 || main >= lights.visibleLights.Length) return -1;
            var light = lights.visibleLights[main].light;
            for (int i = 0; i < 2; i++)
                if (env.LightComponent(i) != null && env.LightComponent(i).Light == light)
                    return i;
            return -1;
        }

        // The ambient capture happens when a camera's frame finds it out of date.
        void PrepareAmbient(AgesSkyEnvironment env, PassData data)
        {
            if (!env.driveAmbient && !env.driveReflections) return;
            var state = env.GetView(env, AgesSkyH.AGES_SKY_VIEW_SKY_CAPTURE);
            if (state == null) return;

            var view = Matrix4x4.Scale(new Vector3(1, 1, -1)) * Matrix4x4.Translate(-env.transform.position);
            var projection = Matrix4x4.Perspective(90f, 1f, 0.1f, 1000f);
            var input = Input(env, state, view, projection, projection, false, SkyAmbient.Size, SkyAmbient.Size,
                              0.1f, false, true);
            if (!env.BuildFrame(state, input)) return;

            var gpu = state.Gpu as SkyViewGpu;
            if (gpu == null) state.Gpu = gpu = new SkyViewGpu();
            if (gpu.Ensure(state.Output.sizes)) gpu.PendingDirty = ~0u;
            gpu.PendingDirty |= state.Output.dirty;

            var ambient = env.AmbientGpu as SkyAmbient;
            if (ambient == null)
            {
                env.AmbientGpu = ambient = new SkyAmbient();
                gpu.PendingDirty |= AgesSkyH.AGES_SKY_DIRTY_AMBIENT;
            }
            if (!Mathf.Approximately(env.ProbePreExposure, env.PreExposure))
                gpu.PendingDirty |= AgesSkyH.AGES_SKY_DIRTY_AMBIENT;
            // Settings may have been restored behind us (a scene save).
            env.ApplyRenderSettings();

            if ((gpu.PendingDirty & AgesSkyH.AGES_SKY_DIRTY_AMBIENT) == 0 || ambient.Pending) return;
            gpu.Constants.SetData(state.Constants);
            ambient.PrepareFaces(state.Constants);
            data.ambient = true;
            data.captureOutput = state.Output;
            data.captureGpu = gpu;
        }

        // ---- execution ----------------------------------------------------------

        void Execute(PassData d, CommandBuffer cmd)
        {
            var env = d.env;
            uint passes = d.output.passes;
            uint atmosphereFlags = env.QualityBlock.atmosphere_flags;
            bool secondLight = (passes & AgesSkyH.AGES_SKY_PASS_SECOND_LIGHT) != 0;
            bool shadows = d.shadow.IsValid() && d.mainLight >= 0 &&
                           (atmosphereFlags & AgesSkyH.AGES_SKY_ATMO_SAMPLE_LIGHT_SHADOW) != 0;
            bool matchFog = (env.FogBlock.flags & AgesSkyH.AGES_SKY_FOG_MATCH_VOLUMETRIC) != 0;

            if (d.ambient) ExecuteAmbient(d, cmd, matchFog);

            var b = _bindings;
            Prepare(b, env, d.gpu, d.cameraPosition);
            b.SceneDepthTexture = d.depth;
            b.BindGlobals(cmd);
            if (shadows)
            {
                cmd.SetGlobalInteger("AgesSkyUnityMainLight", d.mainLight);
            }

            using (new ProfilingScope(cmd, s_Luts))
                Luts(cmd, b, d.gpu, passes, atmosphereFlags, secondLight, shadows ? d.shadow : default, d.mainLight);

            using (new ProfilingScope(cmd, s_Fog))
            {
                if ((passes & AgesSkyH.AGES_SKY_PASS_LOCAL_FOG) != 0) LocalFog(cmd, b, d);
                if ((passes & AgesSkyH.AGES_SKY_PASS_VOLUMETRIC_FOG) != 0)
                    VolumetricFog(cmd, b, d, matchFog, shadows);
                if (d.translucency) Translucency(cmd, b, d, matchFog);
            }

            CloudTrace(cmd, b, d, matchFog);

            using (new ProfilingScope(cmd, s_Composite))
                Composite(cmd, b, d, secondLight, shadows, matchFog);
        }

        void Prepare(SkyBindings b, AgesSkyEnvironment env, SkyViewGpu gpu, Vector3 cameraPosition)
        {
            var fog = env.FogComponent;
            if (fog != null)
                SkyFogBoundary.Pack(fog.settings.boundary, fog.transform.position.y, cameraPosition,
                                    out b.BoundaryA, out b.BoundaryB, out b.BoundaryC, out b.BoundaryD, fog.settings.cloudHorizonFadeDeg);
            else SkyFogBoundary.Pack(null, 0f, cameraPosition, out b.BoundaryA, out b.BoundaryB, out b.BoundaryC, out b.BoundaryD);
            b.Gpu = gpu;
            b.BlueNoiseTexture = _shaders.blueNoise;
            b.Noise = env.CloudNoiseGpu as SkyCloudNoise;
            b.Inscattering = env.FogComponent != null ? env.FogComponent.inscatteringCubemap : null;
            var probe = env.AmbientProbe;
            float scale = env.HasProbe ? 1f / env.ProbePreExposure : 0f;
            b.SkyR = Row(probe, 0) * scale;
            b.SkyG = Row(probe, 1) * scale;
            b.SkyB = Row(probe, 2) * scale;
        }

        // unity_SHAr/g/b: linear terms, with the constant part of L2's z^2 term.
        static Vector4 Row(SphericalHarmonicsL2 sh, int c) => new Vector4(sh[c, 3], sh[c, 1], sh[c, 2], sh[c, 0] - sh[c, 6]);

        void Luts(CommandBuffer cmd, SkyBindings b, SkyViewGpu gpu, uint passes, uint atmosphereFlags, bool secondLight,
                  TextureHandle shadow, int mainLight)
        {
            const uint atmosphere = AgesSkyH.AGES_SKY_PASS_SKY_VIEW_LUT | AgesSkyH.AGES_SKY_PASS_AP_VOLUME |
                                    AgesSkyH.AGES_SKY_PASS_SKY | AgesSkyH.AGES_SKY_PASS_AERIAL_PERSPECTIVE;
            if ((passes & atmosphere) == 0) return;

            var cs = _shaders.luts;
            bool shadows = shadow.IsValid();
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_SECOND_LIGHT"), secondLight);
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_MS_HIGH_QUALITY"),
                           (atmosphereFlags & AgesSkyH.AGES_SKY_ATMO_MS_HIGH_QUALITY) != 0);
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_UNITY_SHADOWS"), shadows);
            cmd.SetComputeIntParam(cs, "AgesSkyUnityMainLight", Mathf.Max(mainLight, 0));
            var sizes = gpu.Transmittance;

            bool transmittance = (gpu.PendingDirty & AgesSkyH.AGES_SKY_DIRTY_TRANSMITTANCE_LUT) != 0;
            if (transmittance)
                Dispatch(cmd, b, cs, "AgesSkyTransmittanceLutCS", sizes.width, sizes.height, 1, 8, 1);
            bool multi = transmittance || (gpu.PendingDirty & AgesSkyH.AGES_SKY_DIRTY_MULTI_SCATTERING) != 0;
            if (multi)
                Dispatch(cmd, b, cs, "AgesSkyMultiScatteringLutCS", gpu.MultiScattering.width, gpu.MultiScattering.height, 1, 8, 1);
            if (multi || (gpu.PendingDirty & AgesSkyH.AGES_SKY_DIRTY_DISTANT_SKY_LIGHT) != 0)
                Dispatch(cmd, b, cs, "AgesSkyDistantSkyLightCS", 1, 1, 1, 8, 1);
            gpu.PendingDirty &= ~(AgesSkyH.AGES_SKY_DIRTY_TRANSMITTANCE_LUT | AgesSkyH.AGES_SKY_DIRTY_MULTI_SCATTERING |
                                  AgesSkyH.AGES_SKY_DIRTY_DISTANT_SKY_LIGHT);

            if ((passes & AgesSkyH.AGES_SKY_PASS_SKY_VIEW_LUT) != 0)
            {
                if (shadows) BindShadow(cmd, cs, "AgesSkyViewLutCS", shadow);
                Dispatch(cmd, b, cs, "AgesSkyViewLutCS", gpu.ViewLut.width, gpu.ViewLut.height, 1, 8, 1);
            }
            if ((passes & AgesSkyH.AGES_SKY_PASS_AP_VOLUME) != 0)
            {
                if (shadows) BindShadow(cmd, cs, "AgesSkyApVolumeCS", shadow);
                Dispatch(cmd, b, cs, "AgesSkyApVolumeCS", gpu.ApVolume.width, gpu.ApVolume.height, gpu.ApVolume.volumeDepth, 4, 4);
            }
        }

        static void BindShadow(CommandBuffer cmd, ComputeShader cs, string kernel, TextureHandle shadow) =>
            cmd.SetComputeTextureParam(cs, cs.FindKernel(kernel), "_MainLightShadowmapTexture", shadow);

        static void Dispatch(CommandBuffer cmd, SkyBindings b, ComputeShader cs, string name, int x, int y, int z, int group,
                             int groupZ)
        {
            int kernel = cs.FindKernel(name);
            b.Bind(cmd, cs, kernel);
            cmd.DispatchCompute(cs, kernel, (x + group - 1) / group, (y + group - 1) / group, (z + groupZ - 1) / groupZ);
        }

        void LocalFog(CommandBuffer cmd, SkyBindings b, PassData d)
        {
            var cs = _shaders.localFog;
            Dispatch(cmd, b, cs, "AgesSkyLocalFogResetArgsCS", 1, 1, 1, 1, 1);
            // local_fog_tiles is (x, y, slices); a thread per tile.
            Dispatch(cmd, b, cs, "AgesSkyLocalFogCullCS", d.gpu.LocalFogTiles.width, d.gpu.LocalFogTiles.height, 1, 8, 1);
        }

        void VolumetricFog(CommandBuffer cmd, SkyBindings b, PassData d, bool matchFog, bool shadows)
        {
            var cs = _shaders.volumetricFog;
            var q = d.env.QualityBlock;
            bool conservative = (q.fog_flags & AgesSkyH.AGES_SKY_VFOG_CONSERVATIVE_DEPTH) != 0;
            bool localFog = (d.output.passes & AgesSkyH.AGES_SKY_PASS_LOCAL_FOG) != 0 &&
                            (q.local_fog_flags & AgesSkyH.AGES_SKY_LFOG_INTO_VOLUMETRIC_FOG) != 0;
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_FOG_MATCHES_VFOG"), matchFog);
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_VFOG_HEIGHT_FOG_COLORS"),
                           (d.env.FogBlock.flags & AgesSkyH.AGES_SKY_FOG_OVERRIDE_LIGHT_COLORS) != 0);
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_VFOG_USE_LOCAL_FOG"), localFog);
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_UNITY_SHADOWS"), shadows);
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_UNITY_NO_CONSERVATIVE_DEPTH"), !conservative);
            cmd.SetComputeIntParam(cs, "AgesSkyUnityMainLight", Mathf.Max(d.mainLight, 0));

            d.gpu.Current ^= 1; // this frame's histories
            var grid = d.output.sizes;
            int x = (int)grid.fog_grid_view[0], y = (int)grid.fog_grid_view[1], z = (int)grid.fog_grid_view[2];
            if (conservative) Dispatch(cmd, b, cs, "AgesSkyFogConservativeDepthCS", x, y, 1, 8, 1);
            Dispatch(cmd, b, cs, "AgesSkyFogMaterialSetupCS", x, y, z, 4, 4);
            if (shadows) BindShadow(cmd, cs, "AgesSkyFogLightScatteringCS", d.shadow);
            Dispatch(cmd, b, cs, "AgesSkyFogLightScatteringCS", x, y, z, 4, 4);
            Dispatch(cmd, b, cs, "AgesSkyFogFinalIntegrationCS", x, y, 1, 8, 1);
        }

        void Translucency(CommandBuffer cmd, SkyBindings b, PassData d, bool matchFog)
        {
            var cs = _shaders.translucency;
            var gpu = d.gpu;
            gpu.EnsureTranslucency(s_TranslucencySize);
            bool localFog = (d.output.passes & AgesSkyH.AGES_SKY_PASS_LOCAL_FOG) != 0 &&
                            (d.env.QualityBlock.local_fog_flags & AgesSkyH.AGES_SKY_LFOG_ON_TRANSLUCENT) != 0;
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_FOG_LOCAL_VOLUMES"), localFog);
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_FOG_MATCHES_VFOG"), matchFog);

            float first = TranslucencyFirstDepthMeters, range = Mathf.Log(1f + d.farDepth / first, 2f);
            int kernel = cs.FindKernel("AgesSkyTranslucencyCS");
            cmd.SetComputeVectorParam(cs, "AgesSkyTranslucencySize", new Vector4(s_TranslucencySize.x, s_TranslucencySize.y, s_TranslucencySize.z, 0f));
            cmd.SetComputeVectorParam(cs, "AgesSkyTranslucencyDepth", new Vector4(first, range, 0f, 0f));
            b.Bind(cmd, cs, kernel);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyTranslucencyUav", gpu.Translucency);
            cmd.DispatchCompute(cs, kernel, (s_TranslucencySize.x + 3) / 4, (s_TranslucencySize.y + 3) / 4, (s_TranslucencySize.z + 3) / 4);

            cmd.SetGlobalTexture(s_TranslucencyFog, gpu.Translucency);
            cmd.SetGlobalVector(s_TranslucencyParams, new Vector4(1f / first, 1f / range, d.drawFog ? 1f : 0f, 0f));
        }

        void Composite(CommandBuffer cmd, SkyBindings b, PassData d, bool secondLight, bool shadows, bool matchFog)
        {
            const uint fogPasses = AgesSkyH.AGES_SKY_PASS_AERIAL_PERSPECTIVE | AgesSkyH.AGES_SKY_PASS_HEIGHT_FOG |
                                   AgesSkyH.AGES_SKY_PASS_VOLUMETRIC_FOG | AgesSkyH.AGES_SKY_PASS_LOCAL_FOG;
            uint passes = d.output.passes;
            bool sky = d.drawSky && (passes & AgesSkyH.AGES_SKY_PASS_SKY) != 0;
            bool fog = d.drawFog && (passes & fogPasses) != 0;
            if (!sky && !fog) return;

            _block.Clear();
            b.Fill(_block);
            CoreUtils.SetRenderTarget(cmd, d.color);
            var flags = d.env.QualityBlock.atmosphere_flags;
            if (sky)
            {
                Keyword(cmd, "AGES_SKY_SECOND_LIGHT", secondLight);
                Keyword(cmd, "AGES_SKY_UNITY_NO_FAST_SKY", (flags & AgesSkyH.AGES_SKY_ATMO_FAST_SKY_LUT) == 0);
                Keyword(cmd, "AGES_SKY_UNITY_SHADOWS", shadows);
                Keyword(cmd, "AGES_SKY_PER_PIXEL_NOISE", (flags & AgesSkyH.AGES_SKY_ATMO_PER_PIXEL_NOISE) != 0);
                if (shadows) cmd.SetGlobalTexture("_MainLightShadowmapTexture", d.shadow);
                cmd.DrawProcedural(Matrix4x4.identity, _composite, 0, MeshTopology.Triangles, 3, 1, _block);
            }
            if (fog)
            {
                Keyword(cmd, "AGES_SKY_FOG_LOCAL_VOLUMES", (passes & AgesSkyH.AGES_SKY_PASS_LOCAL_FOG) != 0);
                Keyword(cmd, "AGES_SKY_FOG_MATCHES_VFOG", matchFog);
                cmd.DrawProcedural(Matrix4x4.identity, _composite, 1, MeshTopology.Triangles, 3, 1, _block);
            }
            CloudCompose(cmd, d, matchFog);
        }

        void Keyword(CommandBuffer cmd, string name, bool on) =>
            cmd.SetKeyword(_composite, new LocalKeyword(_composite.shader, name), on);

        void ExecuteAmbient(PassData d, CommandBuffer cmd, bool matchFog)
        {
            var env = d.env;
            var ambient = (SkyAmbient)env.AmbientGpu;
            var output = d.captureOutput;
            var gpu = d.captureGpu;
            var b = _captureBindings;
            Prepare(b, env, gpu, d.cameraPosition);
            b.SceneDepthTexture = Texture2D.blackTexture;
            using (new ProfilingScope(cmd, s_Ambient))
            {
                bool secondLight = (output.passes & AgesSkyH.AGES_SKY_PASS_SECOND_LIGHT) != 0;
                Luts(cmd, b, gpu, output.passes, env.QualityBlock.atmosphere_flags, secondLight, default, -1);
                ambient.Record(cmd, _shaders, b, env, secondLight, matchFog,
                               (output.passes & AgesSkyH.AGES_SKY_PASS_HEIGHT_FOG) != 0);
            }
            gpu.PendingDirty &= ~AgesSkyH.AGES_SKY_DIRTY_AMBIENT;
        }
    }
}
