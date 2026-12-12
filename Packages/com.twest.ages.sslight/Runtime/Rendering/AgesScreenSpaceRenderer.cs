// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The frame of one camera: build_frame, then our surface pass, Hi-Z, ambient
// occlusion and sun contact shadows before the opaques; subsurface and
// reflections after them.
using System;
using System.Collections.Generic;
using System.Linq;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using K = Ages.ScreenSpace.AgesScreenSpaceKernels;

namespace Ages.ScreenSpace
{
    internal sealed unsafe class AgesScreenSpaceRenderer : IDisposable
    {
        readonly AgesScreenSpaceRendererFeature _f;
        readonly Dictionary<Camera, AgesScreenSpaceView> _views = new Dictionary<Camera, AgesScreenSpaceView>();
        readonly Material _resolve;
        readonly RenderTargetIdentifier[] _targets4 = new RenderTargetIdentifier[4];
        readonly RenderTargetIdentifier[] _targets2 = new RenderTargetIdentifier[2];

        public AgesScreenSpaceRenderer(AgesScreenSpaceRendererFeature feature)
        {
            _f = feature;
            _resolve = CoreUtils.CreateEngineMaterial(feature.shadowResolve);
        }

        public Shader SurfaceShader => _f.surface;

        public AgesScreenSpaceView Find(Camera camera) => _views.TryGetValue(camera, out var v) ? v : null;

        public void Dispose()
        {
            var handle = AgesScreenSpaceSystem.Handle;
            foreach (var view in _views.Values)
            {
                if (handle.IsAttached) handle.Api.view_destroy(handle.Context, view.handle);
                view.Dispose();
            }
            _views.Clear();
            CoreUtils.Destroy(_resolve);
        }

        static int Id(string name) => Shader.PropertyToID(name);

        // ---- per camera, main thread -----------------------------------------

        public AgesScreenSpaceView Prepare(Camera camera, Matrix4x4 worldToCamera, Matrix4x4 projection,
                                           int width, int height, GraphicsFormat color)
        {
            var handle = AgesScreenSpaceSystem.Handle;
            var volume = VolumeManager.instance.stack.GetComponent<AgesScreenSpaceVolume>();
            if (!_views.TryGetValue(camera, out var view))
            {
                var desc = new AgesSslightViewDesc { size = (uint)sizeof(AgesSslightViewDesc), version = AgesSslightH.AGES_SSLIGHT_VIEW_DESC_VERSION };
                AgesSslightView created;
                AgesCore.Check(handle.Api.view_create(handle.Context, &desc, &created), "view_create");
                _views[camera] = view = new AgesScreenSpaceView { handle = created };
            }

            var settings = Settings(volume);
            AgesCore.Check(handle.Api.set_settings(handle.Context, view.handle, &settings), "set_settings");

            Vector3 position = camera.transform.position;
            AgesScreenSpaceConventions.ToViewSpace(worldToCamera, GL.GetGPUProjectionMatrix(projection, true), position,
                                                   out var crToView, out var viewToClip);
            var input = new AgesSslightFrameInput
            {
                size = (uint)sizeof(AgesSslightFrameInput),
                version = AgesSslightH.AGES_SSLIGHT_FRAME_INPUT_VERSION,
                clip_flags = AgesScreenSpaceConventions.ClipFlags(camera.orthographic),
                viewport_width = (uint)width,
                viewport_height = (uint)height,
                buffer_width = (uint)width,
                buffer_height = (uint)height,
                frame_index = view.frameIndex++,
                delta_time = 1f / 30f,
                pre_exposure = 1f,
            };
            for (int i = 0; i < 3; i++) input.camera_position[i] = position[i];
            for (int i = 0; i < 16; i++)
            {
                input.camera_relative_to_view[i] = crToView[i];
                input.view_to_clip[i] = viewToClip[i];
            }
            Light sun = Sun();
            if (volume.contactShadows.value && sun)
            {
                Vector3 toLight = -sun.transform.forward;
                sun.TryGetComponent<AgesContactShadowLight>(out var contact);
                input.light_count = 1;
                input.lights_0.kind = AgesSslightH.AGES_SSLIGHT_LIGHT_DIRECTIONAL;
                input.lights_0.vector = new AgesVec3 { x = toLight.x, y = toLight.y, z = toLight.z };
                input.lights_0.length = contact ? contact.length : 0f;
                input.lights_0.intensity = contact ? contact.intensity : 1f;
            }

            var output = new AgesSslightFrameOutput { size = (uint)sizeof(AgesSslightFrameOutput), version = AgesSslightH.AGES_SSLIGHT_FRAME_OUTPUT_VERSION };
            var constants = new NativeArray<AgesSslightGpuConstants>(1, Allocator.Temp);
            var pointer = (AgesSslightGpuConstants*)Unity.Collections.LowLevel.Unsafe.NativeArrayUnsafeUtility.GetUnsafePtr(constants);
            AgesCore.Check(handle.Api.build_frame(handle.Context, view.handle, &input, &output, pointer), "build_frame");
            view.output = output;
            view.constants.SetData(constants);

            if ((output.dirty & AgesSslightH.AGES_SSLIGHT_DIRTY_RESOURCES) != 0 || view.depth == null || !view.depth.IsCreated())
                view.Allocate(width, height, color, output.sizes);
            if (output.sizes.profile_rows > 0
                && ((output.dirty & AgesSslightH.AGES_SSLIGHT_DIRTY_PROFILES) != 0 || !view.profiles))
                UploadProfiles(view);
            return view;
        }

        static Light Sun()
        {
            if (RenderSettings.sun) return RenderSettings.sun;
            return UnityEngine.Object.FindObjectsByType<Light>().FirstOrDefault(l => l.type == LightType.Directional);
        }

        static AgesSslightSettings Settings(AgesScreenSpaceVolume v)
        {
            var handle = AgesScreenSpaceSystem.Handle;
            var s = new AgesSslightSettings { size = (uint)sizeof(AgesSslightSettings), version = AgesSslightH.AGES_SSLIGHT_SETTINGS_VERSION };
            AgesCore.Check(handle.Api.default_settings(handle.Context, (int)v.quality.value, &s), "default_settings");
            s.effects = (v.ambientOcclusion.value ? AgesSslightH.AGES_SSLIGHT_EFFECT_AO : 0u)
                        | (v.contactShadows.value ? AgesSslightH.AGES_SSLIGHT_EFFECT_SHADOWS : 0u)
                        | (v.reflections.value ? AgesSslightH.AGES_SSLIGHT_EFFECT_SSR : 0u)
                        | (v.subsurface.value ? AgesSslightH.AGES_SSLIGHT_EFFECT_SSS : 0u);
            s.ao_intensity = v.aoIntensity.value;
            s.ao_power = v.aoPower.value;
            s.ao_radius_m = v.aoRadius.value;
            s.ao_falloff_end_m = v.aoRadius.value;
            s.ao_thickness_blend = v.aoThicknessBlend.value;
            s.ao_fade_distance_m = v.aoFadeDistance.value;
            s.ao_fade_radius_m = v.aoFadeRadius.value;
            s.ao_temporal_weight = v.aoTemporalWeight.value;
            s.shadow_length = v.shadowLength.value;
            if (v.shadowLengthInWorld.value) s.shadow_flags |= AgesSslightH.AGES_SSLIGHT_SHADOW_LENGTH_IN_WORLD;
            s.shadow_casting_intensity = v.shadowCastingIntensity.value;
            s.shadow_surface_thickness = v.shadowSurfaceThickness.value;
            s.shadow_contrast = v.shadowContrast.value;
            s.shadow_intensity_mode = AgesSslightH.AGES_SSLIGHT_SHADOW_INTENSITY_FORCE_CASTING;
            s.ssr_intensity = v.reflectionIntensity.value;
            s.ssr_max_roughness = v.reflectionMaxRoughness.value;
            s.sss_scale = v.subsurfaceScale.value;
            return s;
        }

        void UploadProfiles(AgesScreenSpaceView view)
        {
            var handle = AgesScreenSpaceSystem.Handle;
            int rows = (int)view.output.sizes.profile_rows;
            var data = new float[rows * (int)AgesSslightH.AGES_SSLIGHT_PROFILE_ROW_TEXELS * 4];
            uint written;
            fixed (float* p = data)
                AgesCore.Check(handle.Api.profile_table(handle.Context, p, (ulong)data.Length, &written), "profile_table");
            if (view.profiles) CoreUtils.Destroy(view.profiles);
            view.profiles = new Texture2D((int)AgesSslightH.AGES_SSLIGHT_PROFILE_ROW_TEXELS, rows, TextureFormat.RGBAFloat, false, true)
            { name = "AGES SS profiles", hideFlags = HideFlags.HideAndDontSave, filterMode = FilterMode.Point };
            view.profiles.SetPixelData(data, 0);
            view.profiles.Apply(false);
        }

        // ---- dispatch helpers --------------------------------------------------

        int Bind(CommandBuffer cmd, AgesScreenSpaceView view, ComputeShader cs, string kernel)
        {
            int k = cs.FindKernel(kernel);
            cmd.SetComputeConstantBufferParam(cs, Id("AgesSslight"), view.constants, 0, sizeof(AgesSslightGpuConstants));
            return k;
        }

        static void Tex(CommandBuffer cmd, ComputeShader cs, int k, string name, Texture t) =>
            cmd.SetComputeTextureParam(cs, k, name, t);

        static void Dispatch(CommandBuffer cmd, ComputeShader cs, int k, int w, int h, int gx = 8, int gy = 8) =>
            cmd.DispatchCompute(cs, k, (w + gx - 1) / gx, (h + gy - 1) / gy, 1);

        // ---- before the opaques ------------------------------------------------

        public void Surface(CommandBuffer cmd, AgesScreenSpaceView v, RendererList opaques, Matrix4x4 worldToCamera)
        {
            var normalMatrix = worldToCamera;
            normalMatrix.SetRow(2, -normalMatrix.GetRow(2));
            cmd.SetGlobalMatrix("_AgesSSWorldToView", normalMatrix);
            _targets4[0] = v.normalRoughness;
            _targets4[1] = v.specular;
            _targets4[2] = v.environment;
            _targets4[3] = v.baseColor;
            cmd.SetRenderTarget(_targets4, v.depth);
            cmd.ClearRenderTarget(true, true, new Color(0f, 0f, 0f, 0f));
            cmd.DrawRendererList(opaques);
        }

        public void BuildHzb(CommandBuffer cmd, AgesScreenSpaceView v)
        {
            var cs = _f.hzb;
            int mips = v.hzbScratchFurthest.Length;
            for (int m = 0; m < mips; m++)
            {
                int k = Bind(cmd, v, cs, m == 0 ? K.HzbFirst : K.HzbDownsample);
                var furthest = v.hzbScratchFurthest[m];
                if (m == 0) Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
                else
                {
                    var source = v.hzbScratchFurthest[m - 1];
                    cmd.SetComputeIntParams(cs, "AgesSS_HzbSourceSize", source.width, source.height, 0, 0);
                    Tex(cmd, cs, k, "AgesSS_HzbSourceClosest", v.hzbScratchClosest[m - 1]);
                    Tex(cmd, cs, k, "AgesSS_HzbSourceFurthest", source);
                }
                Tex(cmd, cs, k, "AgesSS_HzbClosestOutput", v.hzbScratchClosest[m]);
                Tex(cmd, cs, k, "AgesSS_HzbFurthestOutput", furthest);
                Dispatch(cmd, cs, k, furthest.width, furthest.height);
                cmd.CopyTexture(v.hzbScratchClosest[m], 0, 0, v.hzbClosest, 0, m);
                cmd.CopyTexture(furthest, 0, 0, v.hzbFurthest, 0, m);
            }
        }

        public void AmbientOcclusion(CommandBuffer cmd, AgesScreenSpaceView v)
        {
            var cs = _f.ao;
            uint passes = v.output.passes;
            int k = Bind(cmd, v, cs, K.AoCombined);
            Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
            Tex(cmd, cs, k, "AgesSS_NormalRoughnessTexture", v.normalRoughness);
            Tex(cmd, cs, k, "AgesSS_HzbFurthest", v.hzbFurthest);
            Tex(cmd, cs, k, "AgesSS_AOOutput", v.aoRaw);
            Dispatch(cmd, cs, k, v.aoRaw.width, v.aoRaw.height);

            bool upsample = (passes & AgesSslightH.AGES_SSLIGHT_PASS_AO_UPSAMPLE) != 0;
            bool temporal = (passes & AgesSslightH.AGES_SSLIGHT_PASS_AO_TEMPORAL) != 0;
            k = Bind(cmd, v, cs, K.AoSpatial);
            Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
            Tex(cmd, cs, k, "AgesSS_AoInput", v.aoRaw);
            Tex(cmd, cs, k, "AgesSS_AOOutput", v.aoSpatial);
            Dispatch(cmd, cs, k, v.aoSpatial.width, v.aoSpatial.height, 16, 8);
            RenderTexture result = v.aoSpatial;

            if (temporal)
            {
                int i = (int)v.output.history_index;
                k = Bind(cmd, v, cs, K.AoTemporal);
                Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
                Tex(cmd, cs, k, "AgesSS_AoInput", result);
                Tex(cmd, cs, k, "AgesSS_AoHistory", v.aoHistory[1 - i]);
                cmd.SetComputeIntParam(cs, "AgesSS_AoHistoryValid",
                    (v.output.dirty & AgesSslightH.AGES_SSLIGHT_DIRTY_AO_HISTORY) != 0 ? 0 : 1);
                Tex(cmd, cs, k, "AgesSS_AOOutput", v.aoHistory[i]);
                Dispatch(cmd, cs, k, result.width, result.height);
                result = v.aoHistory[i];
            }
            if (upsample)
            {
                k = Bind(cmd, v, cs, K.AoUpsample);
                Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
                Tex(cmd, cs, k, "AgesSS_AoInput", result);
                Tex(cmd, cs, k, "AgesSS_AOOutput", v.aoResult);
                Dispatch(cmd, cs, k, v.aoResult.width, v.aoResult.height);
            }
            else cmd.CopyTexture(result, v.aoResult);

            cmd.SetGlobalTexture("_ScreenSpaceOcclusionTexture", v.aoResult);
            // x: use the texture; w: how much the occlusion also dims direct light.
            cmd.SetGlobalVector("_AmbientOcclusionParam", new Vector4(1f, 0f, 0f, 0.25f));
            cmd.EnableShaderKeyword("_SCREEN_SPACE_OCCLUSION");
        }

        public void SunShadows(CommandBuffer cmd, AgesScreenSpaceView v, Matrix4x4 clipToWorld)
        {
            var cs = _f.shadows;
            var output = v.output;
            cmd.SetRenderTarget(v.shadowContact);
            cmd.ClearRenderTarget(false, true, Color.white);
            var light = output.shadows_0;
            int k = Bind(cmd, v, cs, K.ShadowBend);
            Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
            Tex(cmd, cs, k, "AgesSS_ShadowOutput", v.shadowContact);
            cmd.SetComputeIntParam(cs, "AgesSS_LightIndex", 0);
            cmd.SetComputeFloatParam(cs, "AgesSS_LightIntensity", 1f);
            cmd.SetComputeVectorParam(cs, "AgesSS_LightCoordinate", new Vector4(light.light_coordinate[0],
                light.light_coordinate[1], light.light_coordinate[2], light.light_coordinate[3]));
            var dispatch = &light.dispatches_0;
            for (int d = 0; d < light.dispatch_count; d++)
            {
                cmd.SetComputeIntParams(cs, "AgesSS_WaveOffset", dispatch[d].wave_offset[0], dispatch[d].wave_offset[1], 0, 0);
                cmd.DispatchCompute(cs, k, dispatch[d].wave_count[0], dispatch[d].wave_count[1], dispatch[d].wave_count[2]);
            }

            // Cascade shadow of the sun times the contact term, where URP looks for
            // screen-space main light shadows.
            cmd.SetGlobalTexture("_AgesSSContactShadow", v.shadowContact);
            cmd.SetGlobalTexture("_AgesSSDepth", v.depth);
            cmd.SetGlobalMatrix("_AgesSSClipToWorld", clipToWorld);
            cmd.SetRenderTarget(v.shadowScreen);
            cmd.DrawProcedural(Matrix4x4.identity, _resolve, 0, MeshTopology.Triangles, 3);
            cmd.SetGlobalTexture("_ScreenSpaceShadowmapTexture", v.shadowScreen);
            cmd.DisableShaderKeyword("_MAIN_LIGHT_SHADOWS");
            cmd.DisableShaderKeyword("_MAIN_LIGHT_SHADOWS_CASCADE");
            cmd.EnableShaderKeyword("_MAIN_LIGHT_SHADOWS_SCREEN");
        }

        // ---- after the opaques -------------------------------------------------

        public void Subsurface(CommandBuffer cmd, AgesScreenSpaceView v, RendererList diffuse,
                               RenderTargetIdentifier color)
        {
            var cs = _f.subsurface;
            _targets2[0] = v.sssDiffuse;
            _targets2[1] = v.sssData;
            cmd.SetRenderTarget(_targets2, v.depth);
            cmd.ClearRenderTarget(false, true, new Color(0f, 0f, 0f, 0f));
            cmd.DrawRendererList(diffuse);
            cmd.Blit(color, v.sceneCopy);

            void Common(int kernel)
            {
                Tex(cmd, cs, kernel, "AgesSS_DepthTexture", v.depth);
                Tex(cmd, cs, kernel, "AgesSS_SssDataTexture", v.sssData);
                Tex(cmd, cs, kernel, "AgesSS_ProfileTable", v.profiles);
            }
            int w = v.sssSetup.width, h = v.sssSetup.height;
            int k = Bind(cmd, v, cs, K.SubsurfaceSetup);
            Common(k);
            Tex(cmd, cs, k, "AgesSS_SssDiffuse", v.sssDiffuse);
            Tex(cmd, cs, k, "AgesSS_SssOutput", v.sssSetup);
            Dispatch(cmd, cs, k, w, h);

            k = Bind(cmd, v, cs, K.SubsurfaceBlur);
            Common(k);
            cmd.SetComputeIntParams(cs, "AgesSS_SssDirection", 1, 0, 0, 0);
            Tex(cmd, cs, k, "AgesSS_SssInput", v.sssSetup);
            Tex(cmd, cs, k, "AgesSS_SssOutput", v.sssBlur);
            Dispatch(cmd, cs, k, w, h);
            cmd.SetComputeIntParams(cs, "AgesSS_SssDirection", 0, 1, 1, 0);
            Tex(cmd, cs, k, "AgesSS_SssInput", v.sssBlur);
            Tex(cmd, cs, k, "AgesSS_SssOutput", v.sssFiltered);
            Dispatch(cmd, cs, k, w, h);

            k = Bind(cmd, v, cs, K.SubsurfaceRecombine);
            Common(k);
            Tex(cmd, cs, k, "AgesSS_SceneColor", v.sceneCopy);
            Tex(cmd, cs, k, "AgesSS_BaseColor", v.baseColor);
            Tex(cmd, cs, k, "AgesSS_SssDiffuse", v.sssDiffuse);
            Tex(cmd, cs, k, "AgesSS_SssFiltered", v.sssFiltered);
            Tex(cmd, cs, k, "AgesSS_SssOutput", v.sssOutput);
            Dispatch(cmd, cs, k, v.sssOutput.width, v.sssOutput.height);
            cmd.Blit(v.sssOutput, color);
        }

        public void Reflections(CommandBuffer cmd, AgesScreenSpaceView v, RenderTargetIdentifier color)
        {
            uint passes = v.output.passes;
            if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_SSR) != 0)
            {
                var cs = _f.reflections;
                int k = Bind(cmd, v, cs, K.Reflections);
                Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
                Tex(cmd, cs, k, "AgesSS_NormalRoughnessTexture", v.normalRoughness);
                Tex(cmd, cs, k, "AgesSS_HzbFurthest", v.hzbFurthest);
                Tex(cmd, cs, k, "AgesSS_PrevColorTexture", v.previousColor);
                Tex(cmd, cs, k, "AgesSS_SsrOutput", v.ssrTrace);
                Dispatch(cmd, cs, k, v.ssrTrace.width, v.ssrTrace.height);
                RenderTexture reflection = v.ssrTrace;

                if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_SSR_TEMPORAL) != 0)
                {
                    var t = _f.reflectionTemporal;
                    int i = (int)v.output.history_index;
                    k = Bind(cmd, v, t, K.ReflectionTemporal);
                    Tex(cmd, t, k, "AgesSS_DepthTexture", v.depth);
                    Tex(cmd, t, k, "AgesSS_SsrInput", reflection);
                    Tex(cmd, t, k, "AgesSS_SsrHistory", v.ssrHistory[1 - i]);
                    cmd.SetComputeIntParam(t, "AgesSS_SsrHistoryValid",
                        (v.output.dirty & AgesSslightH.AGES_SSLIGHT_DIRTY_SSR_HISTORY) != 0 ? 0 : 1);
                    Tex(cmd, t, k, "AgesSS_SsrOutput", v.ssrHistory[i]);
                    Dispatch(cmd, t, k, reflection.width, reflection.height);
                    reflection = v.ssrHistory[i];
                }

                cmd.Blit(color, v.sceneCopy);
                k = Bind(cmd, v, cs, K.ReflectionComposite);
                Tex(cmd, cs, k, "AgesSS_DepthTexture", v.depth);
                Tex(cmd, cs, k, "AgesSS_NormalRoughnessTexture", v.normalRoughness);
                Tex(cmd, cs, k, "AgesSS_SpecularTexture", v.specular);
                Tex(cmd, cs, k, "AgesSS_EnvReflection", v.environment);
                cmd.SetComputeIntParam(cs, "AgesSS_HasEnvReflection", 1);
                Tex(cmd, cs, k, "AgesSS_SceneColor", v.sceneCopy);
                Tex(cmd, cs, k, "AgesSS_SsrInput", reflection);
                Tex(cmd, cs, k, "AgesSS_SsrOutput", v.ssrComposite);
                Dispatch(cmd, cs, k, v.ssrComposite.width, v.ssrComposite.height);
                cmd.Blit(v.ssrComposite, color);
            }
            if ((passes & AgesSslightH.AGES_SSLIGHT_PASS_COLOR_HISTORY) != 0)
                cmd.Blit(color, v.previousColor);
        }
    }
}
