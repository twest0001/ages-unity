// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Sky.Components;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Rendering
{
    // The volumetric clouds: shadow maps and sky occlusion before the sky LUTs,
    // the ray march and reconstruction after the fog volume, composed last.
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    internal sealed unsafe partial class AgesSkyRenderPass
    {
        static readonly ProfilingSampler s_CloudShadows = new ProfilingSampler("AGES Sky Cloud Shadows");
        static readonly ProfilingSampler s_Clouds = new ProfilingSampler("AGES Sky Clouds");

        const uint CloudPasses = AgesSkyH.AGES_SKY_PASS_CLOUDS | AgesSkyH.AGES_SKY_PASS_CLOUD_SHADOW_0 |
                                 AgesSkyH.AGES_SKY_PASS_CLOUD_SHADOW_1 | AgesSkyH.AGES_SKY_PASS_CLOUD_SKY_AO;

        static readonly int s_CookieUav = Shader.PropertyToID("AgesSkyCookieUav"),
            s_CookieOrigin = Shader.PropertyToID("AgesSkyCookieOrigin"),
            s_CookieX = Shader.PropertyToID("AgesSkyCookieX"),
            s_CookieY = Shader.PropertyToID("AgesSkyCookieY"),
            s_CookieDirection = Shader.PropertyToID("AgesSkyCookieDirection"),
            s_CookieLight = Shader.PropertyToID("AgesSkyCookieLight");

        /// <summary>Before opaques: the cloud shadow maps and the sun's cookie.</summary>
        internal void RecordCloudShadows(RenderGraph renderGraph, ContextContainer frameData)
        {
            _frame = default;
            if (!Build(frameData, out _frame)) return;
            var env = _frame.env;
            if (_frame.gpu.Clouds != null)
                _frame.gpu.Clouds.Shadow0 = _frame.gpu.Clouds.Shadow1 = _frame.gpu.Clouds.SkyOcclusion = null;
            if ((_frame.state.Output.passes & CloudPasses) == 0)
            {
                env.ClearCloudCookie();
                return;
            }

            using var builder = renderGraph.AddUnsafePass<PassData>("AGES Sky Cloud Shadows", out var data);
            data.pass = this;
            Fill(data, _frame);
            data.mainLight = MainAtmosphereLight(env, frameData.Get<UniversalLightData>());
            data.cookie = PrepareCookie(env, data, _frame.input);
            builder.AllowPassCulling(false);
            builder.AllowGlobalStateModification(true);
            builder.SetRenderFunc(static (PassData d, UnsafeGraphContext context) =>
                d.pass.ExecuteCloudShadows(d, CommandBufferHelpers.GetNativeCommandBuffer(context.cmd)));
        }

        void ExecuteCloudShadows(PassData d, CommandBuffer cmd)
        {
            var b = _bindings;
            Prepare(b, d.env, d.gpu);
            b.SceneDepthTexture = Texture2D.blackTexture;
            CloudShadows(cmd, b, d);
            if (d.cookie.target != null) Cookie(cmd, b, d);
        }

        struct CookieJob
        {
            public RenderTexture target;
            public Vector4 origin, x, y, direction;
            public int light;
        }

        // Places the cookie of the main light over the shadow map and gives it to the Light.
        CookieJob PrepareCookie(AgesSkyEnvironment env, PassData d, in AgesSkyFrameInput input)
        {
            int i = d.mainLight;
            var shadowPass = i == 0 ? AgesSkyH.AGES_SKY_PASS_CLOUD_SHADOW_0 : AgesSkyH.AGES_SKY_PASS_CLOUD_SHADOW_1;
            var light = i >= 0 && env.LightComponent(i) != null ? env.LightComponent(i).Light : null;
            var parameters = i == 0 ? d.clouds.shadow_map_params_0 : d.clouds.shadow_map_params_1;
            if (!env.cloudShadowsOnSurfaces || light == null || (d.output.passes & shadowPass) == 0 || !(parameters.y > 0f))
            {
                env.ClearCloudCookie();
                return default;
            }

            var toRelative = i == 0 ? d.clouds.shadow_map_light_clip_to_cr_0 : d.clouds.shadow_map_light_clip_to_cr_1;
            var clipToRelative = new Matrix4x4();
            for (int k = 0; k < 16; k++) clipToRelative[k] = toRelative.m[k];
            float extent = (clipToRelative.MultiplyPoint(new Vector3(1f, 0f, 0.5f)) -
                            clipToRelative.MultiplyPoint(new Vector3(-1f, 0f, 0.5f))).magnitude;
            if (!(extent > 0f)) return default;

            var camera = new Vector3((float)input.camera_position[0], (float)input.camera_position[1], (float)input.camera_position[2]);
            var anchor = i == 0 ? d.clouds.shadow_map_anchor_pos_0 : d.clouds.shadow_map_anchor_pos_1;
            var t = light.transform;
            var lightToWorld = Matrix4x4.TRS(t.position, t.rotation, Vector3.one);
            Vector3 local = lightToWorld.inverse.MultiplyPoint3x4(camera + new Vector3(anchor.x, anchor.y, anchor.z));
            const int Size = 512;
            float texel = extent / Size;
            var offset = new Vector2(Mathf.Round(local.x / texel) * texel, Mathf.Round(local.y / texel) * texel);

            var target = env.CloudCookie(Size);
            if (!env.SetCloudCookie(light, target, new Vector2(extent, extent), offset)) return default;
            Vector3 origin = lightToWorld.MultiplyPoint3x4(new Vector3(offset.x - extent * 0.5f, offset.y - extent * 0.5f, 0f)) - camera;
            return new CookieJob
            {
                target = target,
                origin = origin,
                x = t.right * extent,
                y = t.up * extent,
                direction = t.forward,
                light = i,
            };
        }

        void Cookie(CommandBuffer cmd, SkyBindings b, PassData d)
        {
            var cs = _shaders.cloudCookie;
            var job = d.cookie;
            int kernel = Kernel(cmd, b, cs, "AgesSkyCloudCookieCS");
            cmd.SetComputeVectorParam(cs, s_CookieOrigin, job.origin);
            cmd.SetComputeVectorParam(cs, s_CookieX, job.x);
            cmd.SetComputeVectorParam(cs, s_CookieY, job.y);
            cmd.SetComputeVectorParam(cs, s_CookieDirection, job.direction);
            cmd.SetComputeIntParam(cs, s_CookieLight, job.light);
            cmd.SetComputeTextureParam(cs, kernel, s_CookieUav, job.target);
            cmd.DispatchCompute(cs, kernel, Groups(job.target.width), Groups(job.target.height), 1);
        }

        // The noise, then the maps the sky kernels sample.
        void CloudShadows(CommandBuffer cmd, SkyBindings b, PassData d)
        {
            var gpu = d.gpu;
            var clouds = gpu.Clouds;

            if (clouds == null) gpu.Clouds = clouds = new SkyViewClouds();
            var noise = d.env.CloudNoiseGpu as SkyCloudNoise;
            if (noise == null) d.env.CloudNoiseGpu = noise = new SkyCloudNoise();
            noise.Record(cmd, _shaders, d.env.CloudSeed);
            b.Noise = noise;
            gpu.PendingDirty &= ~AgesSkyH.AGES_SKY_DIRTY_CLOUD_NOISE;

            using var scope = new ProfilingScope(cmd, s_CloudShadows);
            if ((d.output.passes & AgesSkyH.AGES_SKY_PASS_CLOUD_SHADOW_0) != 0)
                clouds.Shadow0 = ShadowMap(cmd, b, d, 0);
            if ((d.output.passes & AgesSkyH.AGES_SKY_PASS_CLOUD_SHADOW_1) != 0)
                clouds.Shadow1 = ShadowMap(cmd, b, d, 1);
            if ((d.output.passes & AgesSkyH.AGES_SKY_PASS_CLOUD_SKY_AO) != 0)
                clouds.SkyOcclusion = SkyOcclusion(cmd, b, d);
        }

        Texture ShadowMap(CommandBuffer cmd, SkyBindings b, PassData d, int light)
        {
            var cs = _shaders.cloudShadows;
            var map = d.gpu.Clouds.Shadows[light];
            var tracing = light == 0 ? d.clouds.shadow_map_tracing_size_0 : d.clouds.shadow_map_tracing_size_1;
            uint size = d.output.sizes.cloud_shadow_map[light];
            uint tx = (uint)Mathf.Max(tracing.x, 1f), ty = (uint)Mathf.Max(tracing.y, 1f);
            if (d.cameraCut) map.Reset();

            SkyViewClouds.Ensure(ref map.Trace, tx, ty, "AgesSkyCloudShadowTrace" + light);
            int kernel = Kernel(cmd, b, cs, light == 0 ? "AgesSkyCloudShadowTrace0CS" : "AgesSkyCloudShadowTrace1CS");
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowUav", map.Trace);
            cmd.DispatchCompute(cs, kernel, Groups((int)tx), Groups((int)ty), 1);
            var result = map.Trace;

            if (tx != size || ty != size)
            {
                map.Current ^= 1;
                for (int i = 0; i < 2; i++)
                    if (SkyViewClouds.Ensure(ref map.Temporal[i], size, size, "AgesSkyCloudShadow" + light))
                        map.Reset();
                kernel = Kernel(cmd, b, cs, light == 0 ? "AgesSkyCloudShadowTemporal0CS" : "AgesSkyCloudShadowTemporal1CS");
                cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowSource", map.Trace);
                cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowHistory", map.Temporal[map.Current ^ 1]);
                cmd.SetComputeBufferParam(cs, kernel, "AgesSkyCloudShadowState", map.State);
                cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowUav", map.Temporal[map.Current]);
                cmd.DispatchCompute(cs, kernel, Groups((int)size), Groups((int)size), 1);
                result = map.Temporal[map.Current];

                kernel = Kernel(cmd, b, cs, light == 0 ? "AgesSkyCloudShadowStore0CS" : "AgesSkyCloudShadowStore1CS");
                cmd.SetComputeBufferParam(cs, kernel, "AgesSkyCloudShadowStateUav", map.State);
                cmd.DispatchCompute(cs, kernel, 1, 1, 1);
            }

            int filters = (int)Math.Min(d.env.QualityBlock.cloud_shadow_map_spatial_filtering, (uint)map.Filtered.Length);
            uint filtered = (uint)result.width;
            for (int i = 0; i < filters && filtered > 1; i++)
            {
                filtered /= 2;
                SkyViewClouds.Ensure(ref map.Filtered[i], filtered, filtered, "AgesSkyCloudShadowFiltered" + light);
                kernel = Kernel(cmd, b, cs, "AgesSkyCloudShadowFilterCS");
                cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowSource", result);
                cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowUav", map.Filtered[i]);
                cmd.DispatchCompute(cs, kernel, Groups((int)filtered), Groups((int)filtered), 1);
                result = map.Filtered[i];
            }
            return result;
        }

        Texture SkyOcclusion(CommandBuffer cmd, SkyBindings b, PassData d)
        {
            var cs = _shaders.cloudShadows;
            var clouds = d.gpu.Clouds;
            uint size = Math.Max(d.output.sizes.cloud_sky_ao, 1u);
            SkyViewClouds.Ensure(ref clouds.SkyAo, size, size, "AgesSkyCloudSkyAo");
            int kernel = Kernel(cmd, b, cs, "AgesSkyCloudSkyAoTraceCS");
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowUav", clouds.SkyAo);
            cmd.DispatchCompute(cs, kernel, Groups((int)size), Groups((int)size), 1);
            if ((d.env.QualityBlock.cloud_flags & AgesSkyH.AGES_SKY_CLOUD_SKY_AO_FILTERING) == 0)
                return clouds.SkyAo;

            SkyViewClouds.Ensure(ref clouds.SkyAoFiltered, size, size, "AgesSkyCloudSkyAoFiltered");
            kernel = Kernel(cmd, b, cs, "AgesSkyCloudSkyAoFilterCS");
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowSource", clouds.SkyAo);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudShadowUav", clouds.SkyAoFiltered);
            cmd.DispatchCompute(cs, kernel, Groups((int)size), Groups((int)size), 1);
            return clouds.SkyAoFiltered;
        }

        // The ray march, and in modes 0 and 2 the reconstruction over the history.
        void CloudTrace(CommandBuffer cmd, SkyBindings b, PassData d, bool matchFog)
        {
            if ((d.output.passes & AgesSkyH.AGES_SKY_PASS_CLOUDS) == 0 || !d.drawSky) return;
            var clouds = d.gpu.Clouds;
            var sizes = d.output.sizes;
            using var scope = new ProfilingScope(cmd, s_Clouds);

            uint tw = sizes.cloud_trace[0], th = sizes.cloud_trace[1];
            SkyViewClouds.Ensure(ref clouds.Trace, tw, th, "AgesSkyCloudTrace");
            SkyViewClouds.Ensure(ref clouds.TraceSecondary, tw, th, "AgesSkyCloudTraceSecondary");
            SkyViewClouds.Ensure(ref clouds.TraceDepth, tw, th, "AgesSkyCloudTraceDepth");

            var cs = _shaders.cloudTrace;
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_FOG_MATCHES_VFOG"), matchFog);
            // Main views only: a coarse pass finds how far each screen tile is empty.
            bool skip = d.translucency &&
                        (d.env.QualityBlock.cloud_flags & AgesSkyH.AGES_SKY_CLOUD_EMPTY_SPACE_SKIPPING) != 0;
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_CLOUD_SKIP_EMPTY_SPACE"), skip);
            if (skip)
            {
                clouds.EnsureStartDistance();
                int coarse = Kernel(cmd, b, cs, "AgesSkyCloudEmptySpaceSkippingCS");
                cmd.SetComputeTextureParam(cs, coarse, "AgesSkyCloudStartDistanceUav", clouds.StartDistance);
                cmd.DispatchCompute(cs, coarse, clouds.StartDistance.width, clouds.StartDistance.height, 1);
            }
            bool lit = d.localLightCount > 0;
            cmd.SetKeyword(cs, new LocalKeyword(cs, "AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS"), lit);
            int kernel = Kernel(cmd, b, cs, "AgesSkyCloudTraceCS");
            if (lit)
            {
                cmd.SetBufferData(_localLights.Buffer, _localLights.Records, 0, 0, d.localLightCount);
                cmd.SetComputeBufferParam(cs, kernel, "AgesSkyUnityLocalLights", _localLights.Buffer);
                cmd.SetComputeIntParam(cs, "AgesSkyUnityLocalLightCount", d.localLightCount);
            }
            if (skip) cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudStartDistance", clouds.StartDistance);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudTraceUav", clouds.Trace);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudTraceSecondaryUav", clouds.TraceSecondary);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudTraceDepthUav", clouds.TraceDepth);
            cmd.DispatchCompute(cs, kernel, Groups((int)d.clouds.trace_size.x), Groups((int)d.clouds.trace_size.y), 1);

            if (!Reconstructs(d))
            {
                Denoise(cmd, d, clouds.Trace, clouds.TraceSecondary, clouds.TraceDepth, tw, th);
                return;
            }
            int current = (int)(d.output.cloud_reconstruct_index & 1u), previous = current ^ 1;
            uint rw = sizes.cloud_reconstruct[0], rh = sizes.cloud_reconstruct[1];
            for (int i = 0; i < 2; i++)
            {
                SkyViewClouds.Ensure(ref clouds.Color[i], rw, rh, "AgesSkyCloudColor" + i);
                SkyViewClouds.Ensure(ref clouds.Secondary[i], rw, rh, "AgesSkyCloudSecondary" + i);
                SkyViewClouds.Ensure(ref clouds.Depth[i], rw, rh, "AgesSkyCloudDepth" + i);
            }
            cs = _shaders.cloudReconstruct;
            kernel = Kernel(cmd, b, cs, "AgesSkyCloudReconstructCS");
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudTrace", clouds.Trace);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudTraceSecondary", clouds.TraceSecondary);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudTraceDepth", clouds.TraceDepth);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudHistory", clouds.Color[previous]);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudHistorySecondary", clouds.Secondary[previous]);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudHistoryDepth", clouds.Depth[previous]);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudReconstructUav", clouds.Color[current]);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudReconstructSecondaryUav", clouds.Secondary[current]);
            cmd.SetComputeTextureParam(cs, kernel, "AgesSkyCloudReconstructDepthUav", clouds.Depth[current]);
            cmd.DispatchCompute(cs, kernel, Groups((int)d.clouds.reconstruct_size.x), Groups((int)d.clouds.reconstruct_size.y), 1);
            // The history keeps the raw result; only what is composed is filtered.
            Denoise(cmd, d, clouds.Color[current], clouds.Secondary[current], clouds.Depth[current], rw, rh);
        }

        static readonly int s_DenoiseSource = Shader.PropertyToID("AgesSkyCloudDenoiseSource"),
            s_DenoiseSourceSecondary = Shader.PropertyToID("AgesSkyCloudDenoiseSourceSecondary"),
            s_DenoiseSourceDepth = Shader.PropertyToID("AgesSkyCloudDenoiseSourceDepth"),
            s_DenoiseUav = Shader.PropertyToID("AgesSkyCloudDenoiseUav"),
            s_DenoiseSecondaryUav = Shader.PropertyToID("AgesSkyCloudDenoiseSecondaryUav"),
            s_DenoiseSize = Shader.PropertyToID("AgesSkyCloudDenoiseSize"),
            s_DenoiseStep = Shader.PropertyToID("AgesSkyCloudDenoiseStep"),
            s_DenoiseStrength = Shader.PropertyToID("AgesSkyCloudDenoiseStrength");

        // Edge-preserving blur of the composed image: one 3x3 pass up to strength 0.5, two
        // (spacing 1, then 2) above. Leaves ComposeColor null when off.
        void Denoise(CommandBuffer cmd, PassData d, Texture color, Texture secondary, Texture depth, uint width, uint height)
        {
            var clouds = d.gpu.Clouds;
            clouds.ComposeColor = clouds.ComposeSecondary = null;
            if (!(d.denoise > 0.001f) || width == 0 || height == 0) return;

            // Without history (modes 1 and 3) nothing averages the noise over time: filter at least this much.
            float strength = Reconstructs(d) ? d.denoise : Mathf.Max(d.denoise, SkyCloudQualityMap.NoHistoryFilter);
            int passes = strength > 0.5f ? 2 : 1;
            for (int i = 0; i < 2; i++)
            {
                SkyViewClouds.Ensure(ref clouds.Denoise[i], width, height, "AgesSkyCloudDenoise" + i);
                SkyViewClouds.Ensure(ref clouds.DenoiseSecondary[i], width, height, "AgesSkyCloudDenoiseSecondary" + i);
            }
            var cs = _shaders.cloudReconstruct;
            int kernel = cs.FindKernel("AgesSkyCloudDenoiseCS");
            cmd.SetComputeTextureParam(cs, kernel, s_DenoiseSourceDepth, depth);
            cmd.SetComputeIntParams(cs, s_DenoiseSize, (int)width, (int)height);
            cmd.SetComputeFloatParam(cs, s_DenoiseStrength, strength);
            Texture from = color, fromSecondary = secondary;
            for (int i = 0; i < passes; i++)
            {
                cmd.SetComputeIntParam(cs, s_DenoiseStep, 1 << i);
                cmd.SetComputeTextureParam(cs, kernel, s_DenoiseSource, from);
                cmd.SetComputeTextureParam(cs, kernel, s_DenoiseSourceSecondary, fromSecondary);
                cmd.SetComputeTextureParam(cs, kernel, s_DenoiseUav, clouds.Denoise[i]);
                cmd.SetComputeTextureParam(cs, kernel, s_DenoiseSecondaryUav, clouds.DenoiseSecondary[i]);
                cmd.DispatchCompute(cs, kernel, Groups((int)width), Groups((int)height), 1);
                from = clouds.Denoise[i];
                fromSecondary = clouds.DenoiseSecondary[i];
            }
            clouds.ComposeColor = from;
            clouds.ComposeSecondary = fromSecondary;
        }

        static bool Reconstructs(PassData d) => d.clouds.render.x == 0u || d.clouds.render.x == 2u;

        // After the sky and the fog: clouds over the scene.
        void CloudCompose(CommandBuffer cmd, PassData d, bool matchFog)
        {
            if ((d.output.passes & AgesSkyH.AGES_SKY_PASS_CLOUDS) == 0 || !d.drawSky) return;
            var clouds = d.gpu.Clouds;
            bool reconstructed = Reconstructs(d);
            int current = (int)(d.output.cloud_reconstruct_index & 1u);
            _block.SetTexture("AgesSkyCloudColor", clouds.ComposeColor != null ? clouds.ComposeColor : reconstructed ? clouds.Color[current] : clouds.Trace);
            _block.SetTexture("AgesSkyCloudSecondary", clouds.ComposeSecondary != null ? clouds.ComposeSecondary : reconstructed ? clouds.Secondary[current] : clouds.TraceSecondary);
            _block.SetTexture("AgesSkyCloudDepth", reconstructed ? clouds.Depth[current] : clouds.TraceDepth);
            Keyword(cmd, "AGES_SKY_FOG_MATCHES_VFOG", matchFog);
            cmd.DrawProcedural(Matrix4x4.identity, _composite, 2, MeshTopology.Triangles, 3, 1, _block);
        }

        // A kernel with every shared resource bound.
        static int Kernel(CommandBuffer cmd, SkyBindings b, ComputeShader cs, string name)
        {
            int kernel = cs.FindKernel(name);
            b.Bind(cmd, cs, kernel);
            return kernel;
        }

        static int Groups(int size) => (Mathf.Max(size, 1) + 7) / 8;
    }

    /// <summary>The cloud shadow part of the sky, recorded before shadows and opaques.</summary>
    internal sealed class AgesSkyCloudShadowPass : ScriptableRenderPass
    {
        readonly AgesSkyRenderPass _sky;

        public AgesSkyCloudShadowPass(AgesSkyRenderPass sky)
        {
            _sky = sky;
            renderPassEvent = RenderPassEvent.BeforeRenderingShadows;
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData) =>
            _sky.RecordCloudShadows(renderGraph, frameData);
    }
}
