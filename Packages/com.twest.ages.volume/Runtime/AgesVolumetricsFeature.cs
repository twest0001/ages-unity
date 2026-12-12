// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Collections;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace Ages.Volumetrics
{
    /// <summary>The AGES_VOLUME_PRESET_* values.</summary>
    public enum AgesVolumeQualityPreset
    {
        Desktop = 0,
        LowEnd = 1,
        Cinematic = 2,
    }

    /// <summary>
    /// URP renderer feature: relights the lighting cache, marches each volume front to
    /// back into one target and composites it over the opaque scene and sky.
    /// </summary>
    [UnityEngine.Icon("Packages/com.twest.ages.volume/Editor/Icons/AgesVolumeAsset.png")]
    public sealed class AgesVolumetricsFeature : ScriptableRendererFeature
    {
        [Tooltip("March resolution, step counts, lighting cache and streaming budgets.")]
        public AgesVolumeQualityPreset quality = AgesVolumeQualityPreset.Desktop;

        [Tooltip("Blur the march with a 3x3 Gaussian when compositing. Off keeps edges crisp.")]
        public bool softenComposite;

        [Tooltip("Smooth the cached lighting (cubic filter) and keep the ray jitter fixed from frame to frame, so edges do not shimmer. Off is the older behavior.")]
        public bool antiAlias = true;

        [Tooltip("Accumulate the jittered march over a few frames with a reprojected, neighbourhood-clamped history.")]
        public bool temporalAccumulation = true;
        [Tooltip("Weight of the newest frame in the accumulation."), Range(0.03f, 1f)]
        public float temporalWeight = 0.1f;
        [Tooltip("Multiplies the preset's per-frame tile request and byte budgets (for fast animated volumes)."), Min(1f)]
        public float streamingBudgetScale = 1f;

        VolumetricsPass m_Pass;

        public override void Create()
        {
            m_Pass?.Dispose();
            m_Pass = new VolumetricsPass { renderPassEvent = RenderPassEvent.BeforeRenderingTransparents };
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            var type = renderingData.cameraData.cameraType;
            if (type == CameraType.Preview || type == CameraType.Reflection || AgesSparseVolume.Active.Count == 0) return;
            if (!m_Pass.Ready) return;
            m_Pass.quality = quality;
            m_Pass.soften = softenComposite;
            m_Pass.antiAlias = antiAlias;
            m_Pass.temporal = temporalAccumulation;
            m_Pass.temporalWeight = temporalWeight;
            m_Pass.budget = streamingBudgetScale;
            m_Pass.ConfigureInput(ScriptableRenderPassInput.Depth);
            renderer.EnqueuePass(m_Pass);
        }

        protected override void Dispose(bool disposing)
        {
            m_Pass?.Dispose();
            m_Pass = null;
        }

        sealed class VolumetricsPass : ScriptableRenderPass
        {
            readonly ComputeShader m_March;
            readonly Material m_Composite;
            NativeArray<AgesVolumeLight> m_Lights;
            RenderTexture m_Cache;
            public AgesVolumeQualityPreset quality;
            public bool soften;
            public bool antiAlias;
            public bool temporal;
            public float temporalWeight = 0.1f, budget = 1f;

            sealed class History
            {
                public RenderTexture[] rt = new RenderTexture[2];
                public int index;                 // the one to read next
                public Matrix4x4 clip;
                public Vector3 position;
                public uint frame;
                public bool Valid(int w, int h) => rt[0] != null && rt[0].width == w && rt[0].height == h;
            }
            readonly System.Collections.Generic.Dictionary<Camera, History> m_History = new System.Collections.Generic.Dictionary<Camera, History>();

            public bool Ready => m_March != null && m_Composite != null && AgesGraphics.CanRun("Volumetrics");

            public VolumetricsPass()
            {
                m_March = Resources.Load<ComputeShader>("AgesVolumeMarch");
                var composite = Resources.Load<Shader>("AgesVolumeComposite");
                if (composite != null) m_Composite = CoreUtils.CreateEngineMaterial(composite);
            }

            public void Dispose()
            {
                if (m_Lights.IsCreated) m_Lights.Dispose();
                if (m_Cache != null) m_Cache.Release();
                foreach (var h in m_History.Values) foreach (var t in h.rt) if (t != null) t.Release();
                m_History.Clear();
                CoreUtils.Destroy(m_Composite);
            }

            class PassData
            {
                public VolumetricsPass pass;
                public AgesVolumetricsWorld world;
                public TextureHandle march, depth, target, hitT, resolved;
                public History history;
                public bool prevValid;
                public Matrix4x4 prevClip;
                public Vector3 prevDelta;
                public int width, height, instances, caches;
            }

            public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
            {
                var world = AgesVolumetricsWorld.Instance;
                if (world == null) return;
                world.SetQualityPreset(quality, budget);
                var cameraData = frameData.Get<UniversalCameraData>();
                var resources = frameData.Get<UniversalResourceData>();
                var input = Input(cameraData, out var clipMatrix);
                int lightCount = GatherLights(frameData.Get<UniversalLightData>());
                if (!world.BuildFrame(cameraData.camera, ref input, m_Lights.GetSubArray(0, lightCount), out var output))
                    return;
                EnsureCache((int)world.LastView.cache.x);

                var desc = new TextureDesc((int)output.march_width, (int)output.march_height)
                {
                    colorFormat = GraphicsFormat.R16G16B16A16_SFloat,
                    enableRandomWrite = true,
                    name = "_AgesVolumeColor",
                };
                using var builder = renderGraph.AddUnsafePass<PassData>("AGES Volumetrics", out var data);
                data.pass = this;
                // The march kernel always writes the hit distance, so the texture is bound even without accumulation.
                var hitDesc = desc;
                hitDesc.colorFormat = GraphicsFormat.R32_SFloat;
                hitDesc.name = "_AgesVolumeHitT";
                data.hitT = renderGraph.CreateTexture(hitDesc);
                builder.UseTexture(data.hitT, AccessFlags.ReadWrite);
                bool useTemporal = temporal && antiAlias;
                if (useTemporal)
                {
                    var resolvedDesc = desc;
                    resolvedDesc.name = "_AgesVolumeResolved";
                    data.resolved = renderGraph.CreateTexture(resolvedDesc);
                    int w = (int)output.march_width, h = (int)output.march_height;
                    if (!m_History.TryGetValue(cameraData.camera, out var hist)) m_History[cameraData.camera] = hist = new History();
                    if (!hist.Valid(w, h))
                    {
                        for (int i = 0; i < 2; i++)
                        {
                            if (hist.rt[i] != null) hist.rt[i].Release();
                            hist.rt[i] = new RenderTexture(w, h, 0, GraphicsFormat.R16G16B16A16_SFloat) { enableRandomWrite = true, name = "AgesVolumeHistory" };
                            hist.rt[i].Create();
                        }
                        hist.frame = 0;
                    }
                    var camPos = cameraData.camera.transform.position;
                    data.history = hist;
                    data.prevValid = hist.frame != 0 && world.FrameIndex - hist.frame <= 2;
                    data.prevClip = hist.clip;
                    data.prevDelta = camPos - hist.position;
                    hist.clip = clipMatrix;
                    hist.position = camPos;
                    hist.frame = world.FrameIndex;
                    builder.UseTexture(data.resolved, AccessFlags.ReadWrite);
                }
                data.world = world;
                data.march = renderGraph.CreateTexture(desc);
                data.depth = resources.cameraDepthTexture;
                data.target = resources.activeColorTexture;
                data.width = (int)output.march_width;
                data.height = (int)output.march_height;
                data.instances = (int)output.instance_count;
                data.caches = (int)output.cache_update_count;
                builder.UseTexture(data.march, AccessFlags.ReadWrite);
                builder.UseTexture(data.depth, AccessFlags.Read);
                builder.UseTexture(data.target, AccessFlags.ReadWrite);
                builder.AllowPassCulling(false);
                builder.SetRenderFunc(static (PassData d, UnsafeGraphContext ctx) =>
                    d.pass.Execute(d, CommandBufferHelpers.GetNativeCommandBuffer(ctx.cmd)));
            }

            void Execute(PassData d, CommandBuffer cmd)
            {
                bool temporalOn = d.history != null;
                cmd.SetComputeFloatParam(m_March, "_AgesVolumeAA", !antiAlias ? 0f : (temporalOn ? 2f : 1f));
                cmd.SetRenderTarget(d.march);
                cmd.ClearRenderTarget(false, true, new Color(0, 0, 0, 1));
                cmd.SetRenderTarget(d.hitT);
                cmd.ClearRenderTarget(false, true, Color.clear);

                int relight = m_March.FindKernel("AgesVolumeRelight");
                for (int i = 0; i < d.caches; i++)
                {
                    var u = d.world.CacheUpdate(i);
                    if (!Bind(cmd, d, relight, (int)u.instance_index)) continue;
                    cmd.SetComputeIntParams(m_March, "_AgesVolumeSliceRange", (int)u.slice_begin, (int)u.slice_end);
                    int slices = d.world.CacheUpdateSlices(i);
                    cmd.DispatchCompute(m_March, relight, 16, 16, (slices + 3) / 4);
                }

                int march = m_March.FindKernel("AgesVolumeMarch");
                for (int i = 0; i < d.instances; i++)
                {
                    if (!Bind(cmd, d, march, i)) continue;
                    cmd.SetComputeTextureParam(m_March, march, "_AgesVolumeColor", d.march);
                    cmd.SetComputeTextureParam(m_March, march, "_AgesVolumeDepth", d.depth);
                    cmd.SetComputeTextureParam(m_March, march, "_AgesVolumeHitT", d.hitT);
                    cmd.DispatchCompute(m_March, march, (d.width + 7) / 8, (d.height + 7) / 8, 1);
                }

                m_Composite.SetFloat("_AgesVolumeSoften", soften ? 1f : 0f);
                var shown = d.march;
                if (temporalOn)
                {
                    int resolve = m_March.FindKernel("AgesVolumeResolve");
                    var h = d.history;
                    cmd.SetComputeTextureParam(m_March, resolve, "_AgesVolumeCurrent", d.march);
                    cmd.SetComputeTextureParam(m_March, resolve, "_AgesVolumeHitTIn", d.hitT);
                    cmd.SetComputeTextureParam(m_March, resolve, "_AgesVolumeHistory", h.rt[h.index]);
                    cmd.SetComputeTextureParam(m_March, resolve, "_AgesVolumeResolved", d.resolved);
                    cmd.SetComputeTextureParam(m_March, resolve, "_AgesVolumeHistoryOut", h.rt[1 - h.index]);
                    cmd.SetComputeConstantBufferParam(m_March, "AgesVolumeView", d.world.ViewBuffer, 0, d.world.ViewBuffer.stride);
                    cmd.SetComputeMatrixParam(m_March, "_AgesVolumePrevClip", d.prevClip);
                    cmd.SetComputeVectorParam(m_March, "_AgesVolumePrevDelta",
                        new Vector4(d.prevDelta.x, d.prevDelta.y, d.prevDelta.z, d.prevValid ? 1f : 0f));
                    cmd.SetComputeVectorParam(m_March, "_AgesVolumeTemporal", new Vector4(temporalWeight, 1.25f, 0f, 0f));
                    cmd.DispatchCompute(m_March, resolve, (d.width + 7) / 8, (d.height + 7) / 8, 1);
                    h.index = 1 - h.index;
                    shown = d.resolved;
                }
                cmd.SetRenderTarget(d.target);
                Blitter.BlitTexture(cmd, shown, new Vector4(1, 1, 0, 0), m_Composite, 0);
            }

            bool Bind(CommandBuffer cmd, PassData d, int kernel, int instance)
            {
                var pool = d.world.PoolOf(instance);
                if (pool == null) return false;
                cmd.SetComputeConstantBufferParam(m_March, "AgesVolumeView", d.world.ViewBuffer, 0, d.world.ViewBuffer.stride);
                cmd.SetComputeBufferParam(m_March, kernel, "_AgesVolumeInstances", d.world.InstanceBuffer);
                cmd.SetComputeBufferParam(m_March, kernel, "_AgesVolumeLights", d.world.LightBuffer);
                cmd.SetComputeBufferParam(m_March, kernel, "_AgesVolumePages", d.world.PageBuffer);
                cmd.SetComputeTextureParam(m_March, kernel, "_AgesVolumeAtlasA", pool.atlasA);
                cmd.SetComputeTextureParam(m_March, kernel, "_AgesVolumeAtlasB",
                    pool.atlasB != null ? pool.atlasB : pool.atlasA);
                cmd.SetComputeTextureParam(m_March, kernel, "_AgesVolumeCache", m_Cache);
                cmd.SetComputeIntParam(m_March, "_AgesVolumeInstanceIndex", instance);
                return true;
            }

            void EnsureCache(int dim)
            {
                dim = Mathf.Clamp(dim, 16, 512);
                if (m_Cache != null && m_Cache.width == dim) return;
                if (m_Cache != null) m_Cache.Release();
                m_Cache = new RenderTexture(new RenderTextureDescriptor(dim, dim)
                {
                    dimension = TextureDimension.Tex3D,
                    volumeDepth = dim,
                    graphicsFormat = GraphicsFormat.R16_SFloat,
                    enableRandomWrite = true,
                    msaaSamples = 1,
                }) { name = "AgesVolumeCache", filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp };
                m_Cache.Create();
            }

            static unsafe AgesVolumeFrameInput Input(UniversalCameraData cameraData, out Matrix4x4 clipMatrix)
            {
                var camera = cameraData.camera;
                var t = camera.transform;
                var view = cameraData.GetViewMatrix();
                view.m03 = view.m13 = view.m23 = 0f; // camera-relative
                var clip = GL.GetGPUProjectionMatrix(cameraData.GetProjectionMatrix(), true) * view;
                clipMatrix = clip;
                var input = new AgesVolumeFrameInput
                {
                    size = (uint)sizeof(AgesVolumeFrameInput),
                    version = AgesVolumeH.AGES_VOLUME_FRAME_INPUT_VERSION,
                    camera_forward = new AgesVec3 { x = t.forward.x, y = t.forward.y, z = t.forward.z },
                    clip_flags = AgesVolumeH.AGES_VOLUME_CLIP_DEPTH_ZERO_TO_ONE
                        | (SystemInfo.usesReversedZBuffer ? AgesVolumeH.AGES_VOLUME_CLIP_REVERSED_Z : 0u)
                        | (SystemInfo.graphicsUVStartsAtTop ? AgesVolumeH.AGES_VOLUME_CLIP_UV_Y_DOWN : 0u)
                        | (camera.orthographic ? AgesVolumeH.AGES_VOLUME_CLIP_ORTHOGRAPHIC : 0u),
                    viewport_width = (uint)cameraData.cameraTargetDescriptor.width,
                    viewport_height = (uint)cameraData.cameraTargetDescriptor.height,
                    frame_index = (uint)Time.frameCount,
                    delta_time = Time.deltaTime,
                    pre_exposure = 1f,
                    near_plane = camera.nearClipPlane,
                };
                input.camera_position[0] = t.position.x;
                input.camera_position[1] = t.position.y;
                input.camera_position[2] = t.position.z;
                for (int i = 0; i < 16; i++) input.camera_relative_to_clip[i] = clip[i]; // column-major
                return input;
            }

            int GatherLights(UniversalLightData lightData)
            {
                if (!m_Lights.IsCreated)
                    m_Lights = new NativeArray<AgesVolumeLight>((int)AgesVolumeH.AGES_VOLUME_MAX_LOCAL_LIGHTS + 1,
                        Allocator.Persistent);
                int n = 0;
                var visible = lightData.visibleLights;
                for (int i = 0; i < visible.Length && n < m_Lights.Length; i++)
                {
                    var v = visible[i];
                    bool directional = v.lightType == LightType.Directional;
                    if (directional && i != lightData.mainLightIndex) continue;
                    if (!directional && v.lightType != LightType.Point && v.lightType != LightType.Spot) continue;
                    m_Lights[n++] = ToNative(v, directional);
                }
                return n;
            }

            static unsafe AgesVolumeLight ToNative(VisibleLight v, bool directional)
            {
                var m = v.localToWorldMatrix;
                Vector3 position = m.GetColumn(3);
                Vector3 forward = m.GetColumn(2);
                var l = new AgesVolumeLight
                {
                    type = directional ? AgesVolumeH.AGES_VOLUME_LIGHT_DIRECTIONAL
                        : v.lightType == LightType.Point ? AgesVolumeH.AGES_VOLUME_LIGHT_POINT
                        : AgesVolumeH.AGES_VOLUME_LIGHT_SPOT,
                    range = v.range,
                    cos_inner = 1f,
                    cos_outer = -1f,
                };
                if (v.lightType == LightType.Spot && v.light != null)
                {
                    l.cos_outer = Mathf.Cos(0.5f * v.spotAngle * Mathf.Deg2Rad);
                    l.cos_inner = Mathf.Cos(0.5f * v.light.innerSpotAngle * Mathf.Deg2Rad);
                }
                var dir = directional ? -forward : forward;
                l.position[0] = position.x; l.position[1] = position.y; l.position[2] = position.z;
                l.direction[0] = dir.x; l.direction[1] = dir.y; l.direction[2] = dir.z;
                l.color[0] = v.finalColor.r; l.color[1] = v.finalColor.g; l.color[2] = v.finalColor.b;
                return l;
            }
        }
    }
}
