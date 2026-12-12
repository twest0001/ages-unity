// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Our own code: the URP RenderGraph adapter of the GI passes.
//   before deferred lighting    all compute work (one unsafe pass)
//   before the skybox           composite as indirect diffuse (deferred only)
//   before post processing      keep the scene colour for next frame's screen traces
// The result is also published as the global texture _AgesGiIrradiance.
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.RenderGraphModule.Util;
using UnityEngine.Rendering.Universal;

namespace Ages.Gi
{
    [DisallowMultipleRendererFeature("AGES Global Illumination")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.gi/Editor/Icons/AgesGiAsset.png")]
    public sealed class AgesGIRendererFeature : ScriptableRendererFeature
    {
        public AgesGiRenderSettings settings = new AgesGiRenderSettings();

        /// <summary>
        /// World positions of this frame's screen probes, read back a few frames late:
        /// pass them to view_update as probe_points.
        /// </summary>
        public static event Action<Camera, Vector3[]> ProbePointsReady;

        static readonly int s_Irradiance = Shader.PropertyToID("_AgesGiIrradiance");
        static readonly int s_Albedo = Shader.PropertyToID("_AgesGiAlbedo");
        static readonly int s_Intensity = Shader.PropertyToID("_AgesGiIntensity");
        static readonly int s_Reflections = Shader.PropertyToID("_AgesGiReflections");
        static readonly int s_Specular = Shader.PropertyToID("_AgesGiSpecular");
        static readonly int s_Normals = Shader.PropertyToID("_AgesGiNormals");
        static readonly int s_ViewProjInv = Shader.PropertyToID("_AgesGiViewProjInv");
        static readonly int s_Platform = Shader.PropertyToID("_AgesGiPlatform");
        static readonly int s_ScreenSize = Shader.PropertyToID("_AgesGiScreenSize");

        sealed class CameraState
        {
            public int Frame; // our own: Time.frameCount stands still in edit mode
            public readonly AgesGiResources Resources = new AgesGiResources();
            public AgesGiSceneData Data;
            public AgesGiFrameConstants Constants;
        }

        sealed class ComputePass : ScriptableRenderPass
        {
            public CameraState State;
            public AgesGiDispatcher Dispatcher;
            public AgesGiRenderSettings Settings;
            public bool Recorded;
            public TextureHandle Irradiance, Reflection; // imported once per frame; Reflection only when on

            static readonly Vector3[] s_UpDown = { Vector3.up, Vector3.down };
            readonly Color[] _sky = new Color[2];
            readonly AgesGiLightRecord[] _lights = new AgesGiLightRecord[AgesGiResources.MaxLights];

            class PassData
            {
                public ComputePass Pass;
                public CameraState State;
                public TextureHandle Depth, Normals;
                public int LightCount;
                public bool ClearAtlas, ClearProbes;
                public Camera Camera;
            }

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame)
            {
                Recorded = false;
                var camera = frame.Get<UniversalCameraData>();
                var resources = frame.Get<UniversalResourceData>();
                var depth = resources.cameraDepthTexture;
                var normals = resources.cameraNormalsTexture;
                if (!depth.IsValid() || !normals.IsValid()) return;

                var r = State.Resources;
                var scene = State.Data;
                int width = camera.cameraTargetDescriptor.width, height = camera.cameraTargetDescriptor.height;
                r.Prepare(width, height, scene, Settings.reflections, out bool newAtlas, out bool newProbes);
                int lights = GatherLights(frame.Get<UniversalLightData>(), scene.CameraPosition);
                BuildConstants(camera, lights);

                Irradiance = rg.ImportTexture(r.IrradianceHandle);
                // The slot this frame writes: Execute flips Current afterwards.
                Reflection = Settings.reflections ? rg.ImportTexture(r.ReflectionHandles[r.Current]) : TextureHandle.nullHandle;
                using var builder = rg.AddUnsafePass<PassData>("AGES GI", out var data);
                data.Pass = this;
                data.State = State;
                data.Depth = depth;
                data.Normals = normals;
                data.LightCount = lights;
                data.ClearAtlas = newAtlas || (scene.ResetFlags & 1) != 0;
                data.ClearProbes = newProbes || (scene.ResetFlags & 2) != 0;
                data.Camera = camera.camera;
                builder.UseTexture(depth);
                builder.UseTexture(normals);
                builder.UseTexture(Irradiance, AccessFlags.Write);
                if (Reflection.IsValid()) builder.UseTexture(Reflection, AccessFlags.Write);
                builder.AllowPassCulling(false);
                builder.AllowGlobalStateModification(true);
                builder.SetRenderFunc(static (PassData d, UnsafeGraphContext ctx) =>
                    d.Pass.Execute(CommandBufferHelpers.GetNativeCommandBuffer(ctx.cmd), d));
                Recorded = true;
            }

            void Execute(CommandBuffer cmd, PassData d)
            {
                var r = d.State.Resources;
                var scene = d.State.Data;

                scene.RecordCapture?.Invoke(cmd);

                if (d.ClearAtlas)
                    foreach (var t in new[] { r.CardDirect, r.CardIndirect, r.CardRadiance, r.RadiosityTrace,
                                              r.RadiosityFiltered, r.RadiosityShR, r.RadiosityShG, r.RadiosityShB })
                    {
                        cmd.SetRenderTarget(t);
                        cmd.ClearRenderTarget(false, true, Color.clear);
                    }
                if (!r.HistoryValid)
                    foreach (var t in new[] { r.HistoryColor, r.History[0], r.History[1], r.HistoryLength[0], r.HistoryLength[1] })
                    {
                        cmd.SetRenderTarget(t);
                        cmd.ClearRenderTarget(false, true, Color.clear);
                    }
                if (Settings.reflections && !r.ReflectionValid)
                    foreach (var t in new[] { r.Reflection[0], r.Reflection[1], r.ReflectionLength[0], r.ReflectionLength[1] })
                    {
                        cmd.SetRenderTarget(t);
                        cmd.ClearRenderTarget(false, true, Color.clear);
                    }
                if (d.ClearProbes)
                {
                    cmd.SetRenderTarget(r.RcAtlas);
                    cmd.ClearRenderTarget(false, true, Color.clear);
                    cmd.SetRenderTarget(r.RcTraces);
                    cmd.ClearRenderTarget(false, true, Color.clear);
                    cmd.SetBufferData(r.RcSh, new Vector4[r.RcSh.count]);
                }
                if (d.LightCount > 0) cmd.SetBufferData(r.Lights, _lights, 0, 0, d.LightCount);
                if (scene.ResetTiles.Count > 0) cmd.SetBufferData(r.ResetTiles, scene.ResetTiles);
                if (scene.DirectTiles.Count > 0) cmd.SetBufferData(r.DirectTiles, scene.DirectTiles);
                if (scene.IndirectTiles.Count > 0) cmd.SetBufferData(r.IndirectTiles, scene.IndirectTiles);

                Dispatcher.Record(cmd, r, scene, d.State.Constants, d.Depth, d.Normals, Settings);

                cmd.SetGlobalTexture(s_Irradiance, r.Irradiance);

                var camera = d.Camera;
                Vector3 origin = scene.CameraPosition;
                if (ProbePointsReady != null)
                    cmd.RequestAsyncReadback(r.ProbePosition, request =>
                    {
                        if (request.hasError || camera == null) return;
                        NativeArray<Vector4> texels = request.GetData<Vector4>();
                        var points = new List<Vector3>(texels.Length);
                        for (int i = 0; i < texels.Length; i++)
                            if (texels[i].w > 0) points.Add(origin + (Vector3)texels[i]);
                        ProbePointsReady?.Invoke(camera, points.ToArray());
                    });

                r.ReflectionValid = Settings.reflections;
                r.Current ^= 1;
                r.HistoryValid = true;
            }

            int GatherLights(UniversalLightData lightData, Vector3 cameraPosition)
            {
                int count = 0;
                var visible = lightData.visibleLights;
                for (int i = 0; i < visible.Length && count < _lights.Length; i++)
                {
                    var light = visible[i];
                    uint type;
                    if (light.lightType == LightType.Directional) type = 0;
                    else if (light.lightType == LightType.Point) type = 1;
                    else if (light.lightType == LightType.Spot) type = 2;
                    else continue;
                    Matrix4x4 m = light.localToWorldMatrix;
                    // URP's light colour includes the factor pi that its Lambert term leaves out.
                    Color color = light.finalColor * Mathf.PI;
                    _lights[count++] = new AgesGiLightRecord
                    {
                        Position = (Vector3)m.GetColumn(3) - cameraPosition,
                        Range = light.range,
                        Color = new Vector3(color.r, color.g, color.b),
                        Type = type,
                        Direction = ((Vector3)m.GetColumn(2)).normalized,
                        SpotCos = Mathf.Cos(light.spotAngle * 0.5f * Mathf.Deg2Rad),
                    };
                }
                return count;
            }

            void BuildConstants(UniversalCameraData camera, int lights)
            {
                var r = State.Resources;
                var scene = State.Data;
                ref var c = ref State.Constants;

                Matrix4x4 worldViewProj = GL.GetGPUProjectionMatrix(camera.GetProjectionMatrix(), true) * camera.GetViewMatrix();
                Matrix4x4 fromRelative = Matrix4x4.Translate(scene.CameraPosition);
                c.ViewProj = worldViewProj * fromRelative;
                c.ViewProjInv = c.ViewProj.inverse;
                c.PrevViewProj = (r.HistoryValid ? r.PreviousViewProj : worldViewProj) * fromRelative;
                r.PreviousViewProj = worldViewProj;

                float near = camera.camera.nearClipPlane, far = camera.camera.farClipPlane;
                float x = far / near - 1;
                c.ZParams = new Vector4(x, 1, x / far, 1 / far); // reversed Z
                c.Platform = new Vector4(SystemInfo.graphicsUVStartsAtTop ? -1 : 1, 0, 0, 0);
                int w = r.Screen.x, h = r.Screen.y;
                c.ScreenSize = new Vector4(w, h, 1f / w, 1f / h);
                c.HzbInfo = new Vector4(w / (2f * r.Hzb.width), h / (2f * r.Hzb.height), 1f / r.Hzb.width, 1f / r.Hzb.height);
                c.CameraPosition = new Vector4(0, 0, 0, near);
                c.ProbeCount = new Vector4(r.Probes.x, r.Probes.y, State.Frame++ % (1 << 20), Settings.shortRayDistance);

                int volumes = scene.DistanceFieldCount;
                c.SdfInfo = new Vector4(volumes, volumes > 0 ? scene.DistanceFields[0].width : 1, 0, 0);
                float cell = Settings.cardGridCell;
                float half = AgesGiResources.CardGridSide * cell * 0.5f;
                c.CardGridOrigin = new Vector4(-half, -half, -half, cell);
                c.CardGridDims = new Vector4(AgesGiResources.CardGridSide, AgesGiResources.CardGridSide,
                                             AgesGiResources.CardGridSide, scene.CardCount);
                var sky = _sky;
                RenderSettings.ambientProbe.Evaluate(s_UpDown, sky);
                c.SkyColor = sky[0];
                c.GroundColor = sky[1];
                c.LightCount = new Vector4(lights, 0, 0, 0);
                c.RcInfo = new Vector4(scene.ClipmapCount, scene.ProbeResolution, 0, 0);
                c.RcAtlas = new Vector4(r.ProbesPerRow, 0, r.RcAtlas.width, r.RcAtlas.height);
                c.ScreenTrace = new Vector4(Settings.screenTraceDistance, Settings.screenTraceSteps, Settings.screenTraceThickness, 0);
                c.SurfaceParams = new Vector4(Settings.surfaceShadowDistance, Settings.surfaceRayDistance,
                                              Settings.surfaceHistory, 0);
                c.RcTrace = new Vector4(Settings.probeRayDistance, Settings.probeBlend, 0, 0);
                c.Space = new Vector4(0, 1, 0, 1); // Unity: y up, metres
            }
        }

        sealed class CompositePass : ScriptableRenderPass
        {
            public ComputePass Source;
            public Material Material;

            class PassData
            {
                public Material Material;
                public TextureHandle Irradiance, Albedo, Specular, Normals, Reflection;
                public Matrix4x4 ViewProjInv;
                public Vector4 Platform, ScreenSize;
                public float Intensity;
            }

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame)
            {
                var resources = frame.Get<UniversalResourceData>();
                // Forward rendering has no albedo to composite with.
                if (!Source.Recorded || resources.gBuffer == null || !resources.gBuffer[0].IsValid()) return;
                using var builder = rg.AddRasterRenderPass<PassData>("AGES GI Composite", out var data);
                data.Material = Material;
                data.Irradiance = Source.Irradiance;
                data.Albedo = resources.gBuffer[0];
                data.Intensity = Source.Settings.intensity;
                data.Specular = resources.gBuffer[1];
                data.Normals = resources.gBuffer[2];
                data.Reflection = Source.Reflection;
                data.ViewProjInv = Source.State.Constants.ViewProjInv;
                data.Platform = Source.State.Constants.Platform;
                data.ScreenSize = Source.State.Constants.ScreenSize;
                builder.UseTexture(data.Specular);
                builder.UseTexture(data.Normals);
                if (data.Reflection.IsValid()) builder.UseTexture(data.Reflection);
                builder.UseTexture(data.Irradiance);
                builder.UseTexture(data.Albedo);
                builder.SetRenderAttachment(resources.activeColorTexture, 0, AccessFlags.ReadWrite);
                builder.AllowGlobalStateModification(true);
                builder.SetRenderFunc(static (PassData d, RasterGraphContext ctx) =>
                {
                    ctx.cmd.SetGlobalTexture(s_Irradiance, d.Irradiance);
                    ctx.cmd.SetGlobalTexture(s_Albedo, d.Albedo);
                    ctx.cmd.SetGlobalTexture(s_Specular, d.Specular);
                    ctx.cmd.SetGlobalFloat(s_Intensity, d.Intensity);
                    Blitter.BlitTexture(ctx.cmd, new Vector4(1, 1, 0, 0), d.Material, 0);
                    if (!d.Reflection.IsValid()) return;
                    ctx.cmd.SetGlobalTexture(s_Reflections, d.Reflection);
                    ctx.cmd.SetGlobalTexture(s_Normals, d.Normals);
                    ctx.cmd.SetGlobalMatrix(s_ViewProjInv, d.ViewProjInv);
                    ctx.cmd.SetGlobalVector(s_Platform, d.Platform);
                    ctx.cmd.SetGlobalVector(s_ScreenSize, d.ScreenSize);
                    Blitter.BlitTexture(ctx.cmd, new Vector4(1, 1, 0, 0), d.Material, 1);
                });
            }
        }

        sealed class HistoryPass : ScriptableRenderPass
        {
            public ComputePass Source;

            public override void RecordRenderGraph(RenderGraph rg, ContextContainer frame)
            {
                if (!Source.Recorded) return;
                var resources = frame.Get<UniversalResourceData>();
                if (resources.isActiveTargetBackBuffer) return; // the back buffer cannot be sampled
                var history = rg.ImportTexture(Source.State.Resources.HistoryColorHandle);
                rg.AddBlitPass(resources.activeColorTexture, history, Vector2.one, Vector2.zero, passName: "AGES GI History Color");
            }
        }

        readonly Dictionary<Camera, CameraState> _cameras = new Dictionary<Camera, CameraState>();
        AgesGiDispatcher _dispatcher;
        ComputePass _compute;
        CompositePass _composite;
        HistoryPass _history;
        Material _material;

        public override void Create()
        {
            Release();
            _dispatcher = new AgesGiDispatcher();
            var shader = Shader.Find("Hidden/AGES/GI/Composite");
            _material = shader != null ? CoreUtils.CreateEngineMaterial(shader) : null;
            _compute = new ComputePass
            {
                renderPassEvent = RenderPassEvent.BeforeRenderingDeferredLights, Dispatcher = _dispatcher, Settings = settings,
            };
            _composite = new CompositePass
            {
                renderPassEvent = RenderPassEvent.BeforeRenderingSkybox, Source = _compute, Material = _material,
            };
            _history = new HistoryPass { renderPassEvent = RenderPassEvent.BeforeRenderingPostProcessing, Source = _compute };
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var cameraData = renderingData.cameraData;
            var camera = cameraData.camera;
            if (cameraData.cameraType == CameraType.Preview || cameraData.cameraType == CameraType.Reflection ||
                cameraData.renderType != CameraRenderType.Base || camera.orthographic)
                return;
            if (!SystemInfo.usesReversedZBuffer || !_dispatcher.Ready || !AgesGraphics.CanRun("Global Illumination")) return;
            if (AgesGi.Source == null || !AgesGi.Source.TryGetFrame(camera, out var data) || !data.IsComplete) return;

            if (!_cameras.TryGetValue(camera, out var state)) _cameras[camera] = state = new CameraState();
            state.Data = data;
            var quality = AgesGIWorld.Active != null ? AgesGIWorld.Active.Quality : null;
            _compute.Settings = quality != null ? quality.shading : settings;
            _compute.State = state;
            _compute.Recorded = false;
            _compute.ConfigureInput(ScriptableRenderPassInput.Depth | ScriptableRenderPassInput.Normal);
            renderer.EnqueuePass(_compute);
            if (_material != null) renderer.EnqueuePass(_composite);
            renderer.EnqueuePass(_history);
        }

        void Release()
        {
            foreach (var state in _cameras.Values) state.Resources.Dispose();
            _cameras.Clear();
            _dispatcher?.Dispose();
            _dispatcher = null;
            CoreUtils.Destroy(_material);
            _material = null;
        }

        protected override void Dispose(bool disposing) => Release();
    }
}
