// Main light shadows for virtual geometry: per cascade, cull clusters against the light frustum with the camera's LOD cut
// (so the caster surface is the receiver surface), then draw them depth-only into URP's shadow map.
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace VirtualGeometry.Raster
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public sealed class VGShadowPass : ScriptableRenderPass
    {
        const int MaxCascades = 4;
        static readonly int ShadowViewProj = Shader.PropertyToID("_VGShadowViewProj");
        static readonly int FrontSign = Shader.PropertyToID("_VGFrontSign");
        static readonly int ChunkTriangles = Shader.PropertyToID("_VGHwChunkTriangles");
        const int ShadowChunkTriangles = 32;
        static readonly int ShadowBias = Shader.PropertyToID("_VGShadowBias");
        static readonly int LightDirection = Shader.PropertyToID("_VGLightDirection");
        static readonly int BaseMapsId = Shader.PropertyToID("_VGBaseMaps");

        sealed class Cascade : System.IDisposable
        {
            public void Dispose() => View.Dispose();
            public readonly VGViewResources View = new VGViewResources();
            public readonly VGFrameContext Ctx = new VGFrameContext();
            public readonly Vector4[] Planes = new Vector4[6];
            public readonly Vector4[] Receivers = new Vector4[6];
            public ShadowSliceData Slice;
            public Vector4 Bias;
            public float FrontSign;
        }

        sealed class PassData
        {
            public Cascade[] Cascades;
            public int Count;
            public Vector4 LightDirection;
            public float SlopeBias;
        }

        readonly VGSettings m_Source;
        readonly VGSettings m_Settings = new VGSettings();
        readonly Dictionary<Camera, Cascade[]> m_Views = new Dictionary<Camera, Cascade[]>();
        readonly Plane[] m_Planes = new Plane[6];
        readonly Vector4[] m_ReceiverVolume = new Vector4[6];
        readonly MaterialPropertyBlock m_Block = new MaterialPropertyBlock();
        IVGCullingBackend m_Culling;
        Material m_Material;
        Mesh m_CasterMesh;
        Bounds m_CasterBounds;
        int m_CasterVersion = -1;

        /// <summary>Counters of the cascade culled last (validation and debugging).</summary>
        public static GraphicsBuffer LastCounters { get; private set; }
        /// <summary>Views (counters and cluster lists) of every cascade culled in the last shadow pass, in cascade order (diagnostics).</summary>
        public static readonly List<VGViewResources> LastCascadeViews = new List<VGViewResources>();

        public VGShadowPass(VGSettings settings) { m_Source = settings; }

        Material Material
        {
            get
            {
                if (m_Material == null)
                {
                    var shader = Resources.Load<Shader>("VirtualGeometry/Raster/VGShadowCaster");
                    if (shader != null && shader.isSupported) m_Material = CoreUtils.CreateEngineMaterial(shader);
                }
                return m_Material;
            }
        }

        /// <summary>
        /// URP only renders a shadow map when culling finds a shadow caster, and virtual geometry has no Renderers.
        /// This submits one invisible (degenerate) shadow-only triangle whose bounds cover all instances.
        /// </summary>
        public void SubmitCasterBounds(Camera camera)
        {
            VGScene.EnsureGpuData();
            if (VGScene.InstanceCount == 0 || Material == null) return;
            if (m_CasterVersion != VGScene.Version) { m_CasterVersion = VGScene.Version; m_CasterBounds = SceneBounds(); }
            if (m_CasterMesh == null)
            {
                m_CasterMesh = new Mesh { name = "VG shadow bounds", hideFlags = HideFlags.HideAndDontSave };
                m_CasterMesh.vertices = new Vector3[3];
                m_CasterMesh.triangles = new[] { 0, 1, 2 };
            }
            var rp = new RenderParams(Material)
            {
                camera = camera,
                worldBounds = m_CasterBounds,
                shadowCastingMode = ShadowCastingMode.ShadowsOnly,
            };
            Graphics.RenderMesh(rp, m_CasterMesh, 0, Matrix4x4.identity);
        }

        static Bounds SceneBounds()
        {
            var min = Vector3.positiveInfinity;
            var max = Vector3.negativeInfinity;
            foreach (var i in VGScene.Instances)
            {
                Vector3 c = i.localBoundsCenter, e = i.localBoundsExtents, center, extents;
                (center.x, extents.x) = Axis(i.localToWorld0, c, e);
                (center.y, extents.y) = Axis(i.localToWorld1, c, e);
                (center.z, extents.z) = Axis(i.localToWorld2, c, e);
                min = Vector3.Min(min, center - extents);
                max = Vector3.Max(max, center + extents);
            }
            var b = new Bounds();
            b.SetMinMax(min, max);
            return b;

            static (float, float) Axis(Vector4 row, Vector3 c, Vector3 e) =>
                (row.x * c.x + row.y * c.y + row.z * c.z + row.w, Mathf.Abs(row.x) * e.x + Mathf.Abs(row.y) * e.y + Mathf.Abs(row.z) * e.z);
        }

        public override void RecordRenderGraph(RenderGraph rg, ContextContainer frameData)
        {
            VGScene.EnsureGpuData();
            if (VGScene.InstanceCount == 0 || VGScene.ClusterBuffer == null || Material == null) return;

            var lightData = frameData.Get<UniversalLightData>();
            var shadowData = frameData.Get<UniversalShadowData>();
            var renderingData = frameData.Get<UniversalRenderingData>();
            var cameraData = frameData.Get<UniversalCameraData>();
            var shadowMap = frameData.Get<UniversalResourceData>().mainShadowsTexture;

            int lightIndex = lightData.mainLightIndex;
            if (!shadowData.supportsMainLightShadows || lightIndex < 0 || cameraData.maxShadowDistance <= 0f || !shadowMap.IsValid()) return;
            var light = lightData.visibleLights[lightIndex];
            if (light.light == null || light.light.shadows == LightShadows.None) return;
            // The same condition under which URP renders the map; otherwise mainShadowsTexture is a 1x1 placeholder.
            if (!renderingData.cullResults.GetShadowCasterBounds(lightIndex, out _)) return;
            var map = rg.GetTextureDesc(shadowMap);
            if (map.width <= 1) return;

            VGPassMarks.Mark?.Invoke(rg, "URP shadow casters");
            m_Culling ??= VGBackends.CreateCulling(false);
            var camera = cameraData.camera;
            if (!m_Views.TryGetValue(camera, out var cascades))
            {
                VirtualGeometryRendererFeature.PurgeDestroyedCameras(m_Views);
                m_Views[camera] = cascades = new Cascade[MaxCascades];
            }

            m_Settings.lodThresholdPx = m_Source.lodThresholdPx;
            m_Settings.maxVisibleClusters = m_Source.maxVisibleClusters;
            m_Settings.maxVisibleClustersBudget = m_Source.maxVisibleClustersBudget;
            m_Settings.handleListOverflow = m_Source.handleListOverflow;
            m_Settings.lodRangeCulling = m_Source.lodRangeCulling;
            m_Settings.shadowReceiverCulling = m_Source.shadowReceiverCulling;
            m_Settings.swMaxExtentPx = -1f; // everything goes to the hardware list

            int count = Mathf.Min(shadowData.mainLightShadowCascadesCount, MaxCascades);
            int resolution = ShadowUtils.GetMaxTileResolutionInAtlas(shadowData.mainLightShadowmapWidth, shadowData.mainLightShadowmapHeight, count);
            int drawn = 0;
            LastCascadeViews.Clear();
            // Receiver volume: the camera frustum, its far plane at the shadow distance (URP fades shadows out by
            // distance from the camera, which never exceeds view depth). Shadows travel along the light's forward axis.
            Vector3 shadowSweep = ((Vector3)light.localToWorldMatrix.GetColumn(2)).normalized;
            if (m_Source.shadowReceiverCulling)
            {
                var view = cameraData.GetViewMatrix();
                GeometryUtility.CalculateFrustumPlanes(cameraData.GetProjectionMatrix() * view, m_Planes);
                for (int p = 0; p < 6; p++)
                {
                    Vector3 n = m_Planes[p].normal;
                    m_ReceiverVolume[p] = new Vector4(n.x, n.y, n.z, m_Planes[p].distance);
                }
                Vector3 forward = -((Vector3)view.GetRow(2)).normalized;
                Vector3 eye = view.inverse.GetColumn(3);
                // maxShadowDistance is already clamped to the camera's far plane.
                m_ReceiverVolume[5] = new Vector4(-forward.x, -forward.y, -forward.z, Vector3.Dot(forward, eye) + cameraData.maxShadowDistance);
            }
            for (int i = 0; i < count; i++)
            {
                // The same call, with the same arguments, that URP uses for its own casters.
                if (!ShadowUtils.ExtractDirectionalLightMatrix(ref renderingData.cullResults, shadowData, lightIndex, i,
                        map.width, map.height, resolution, light.light.shadowNearPlane, out _, out var slice)) continue;

                var cascade = cascades[drawn] ??= new Cascade();
                cascade.Slice = slice;
                cascade.Bias = ShadowUtils.GetShadowBias(ref light, lightIndex, shadowData, slice.projectionMatrix, resolution);
                // A shadow view has no vis buffer or HZB, hence the 1x1 size and no history (so no occlusion culling).
                cascade.View.Ensure(1, 1, m_Settings.maxVisibleClusters);
                var ctx = cascade.Ctx;
                ctx.Setup(rg, cameraData, cascade.View, m_Settings); // LOD constants come from the camera
                var gpuProjection = GL.GetGPUProjectionMatrix(slice.projectionMatrix, true);
                ctx.ViewProj = ctx.PrevViewProj = gpuProjection * slice.viewMatrix;
                cascade.FrontSign = gpuProjection.m11 < 0 ? -1f : 1f; // as VGGpuRaster.Front
                GeometryUtility.CalculateFrustumPlanes(slice.projectionMatrix * slice.viewMatrix, m_Planes);
                for (int p = 0; p < 6; p++)
                {
                    Vector3 n = m_Planes[p].normal;
                    cascade.Planes[p] = new Vector4(n.x, n.y, n.z, m_Planes[p].distance);
                }
                cascade.Planes[4] = new Vector4(0, 0, 0, 1); // no near plane: casters in front of it are clamped onto it
                ctx.CullPlanes = cascade.Planes;
                // Shadow LOD floor: where it is coarser than the camera's cut, a cascade may draw casters whose LOD error
                // is up to shadowLodTexels texels (texel = ortho width 2 / m00 over the resolution). The caster is then no
                // longer exactly the receiver surface, so it also moves that far away from the light: URP's slope-scale
                // mode biases light-facing casters by only 0.05 texel, which would not hide the difference.
                ctx.LodFloorWS = m_Source.shadowLodTexels * 2f / (Mathf.Abs(slice.projectionMatrix.m00) * Mathf.Max(1, slice.resolution));
                cascade.Bias.x -= ctx.LodFloorWS; // x is along the light, negative = away from it (ShadowUtils.GetShadowBias)
                // Hardware entries of 32 triangles: shadow clusters are mostly coarse and small, and a whole-cluster
                // instance always runs 384 vertex invocations.
                ctx.HwChunkTriangles = Culling.VGCullingDebug.ShadowWholeClusters ? 0 : ShadowChunkTriangles;
                if (m_Source.shadowReceiverCulling)
                {
                    // Widened by 8 texels of this cascade: the soft-shadow filter (up to 7x7 taps) and the normal bias
                    // reach that far from a receiver, so a caster just outside the frustum can still shade inside it.
                    float margin = 8f * 2f / (Mathf.Abs(slice.projectionMatrix.m00) * Mathf.Max(1, slice.resolution));
                    for (int p = 0; p < 6; p++) cascade.Receivers[p] = m_ReceiverVolume[p] + new Vector4(0f, 0f, 0f, margin);
                    ctx.ReceiverPlanes = cascade.Receivers;
                    ctx.ShadowSweepWS = shadowSweep;
                }
                m_Culling.RecordCull(rg, ctx, VGPhase.Main);
                LastCounters = cascade.View.Counters;
                LastCascadeViews.Add(cascade.View);
                drawn++;
            }
            if (drawn == 0) return;
            VGPassMarks.Mark?.Invoke(rg, "VG shadow cull");

            using (var builder = rg.AddRasterRenderPass<PassData>("VG Shadow Raster", out var data))
            {
                data.Cascades = cascades;
                data.Count = drawn;
                data.LightDirection = -light.localToWorldMatrix.GetColumn(2);
                data.SlopeBias = ShadowUtils.GetSlopeScaleDepthBias(ref light, shadowData, lightIndex);
                builder.SetRenderAttachmentDepth(shadowMap, AccessFlags.ReadWrite);
                for (int i = 0; i < drawn; i++)
                {
                    var ctx = cascades[i].Ctx;
                    builder.UseBuffer(ctx.HwClusters, AccessFlags.Read);
                    builder.UseBuffer(ctx.Counters, AccessFlags.Read);
                    builder.UseBuffer(ctx.Args, AccessFlags.Read);
                }
                builder.UseBuffer(cascades[0].Ctx.Clusters, AccessFlags.Read);
                builder.UseBuffer(cascades[0].Ctx.Vertices, AccessFlags.Read);
                builder.UseBuffer(cascades[0].Ctx.Triangles, AccessFlags.Read);
                builder.UseBuffer(cascades[0].Ctx.Instances, AccessFlags.Read);
                builder.UseBuffer(cascades[0].Ctx.Materials, AccessFlags.Read);
                builder.AllowGlobalStateModification(true); // depth bias
                builder.AllowPassCulling(false);
                builder.SetRenderFunc((PassData d, RasterGraphContext c) => Draw(d, c.cmd));
            }
            VGPassMarks.Mark?.Invoke(rg, "VG shadow raster");
        }

        void Draw(PassData d, RasterCommandBuffer cmd)
        {
            cmd.SetGlobalDepthBias(1f, d.SlopeBias);
            for (int i = 0; i < d.Count; i++)
            {
                var cascade = d.Cascades[i];
                var slice = cascade.Slice;
                var view = cascade.View;
                var mpb = m_Block;
                mpb.SetBuffer(VGShaderIds.Clusters, VGScene.ClusterBuffer);
                mpb.SetBuffer(VGShaderIds.Vertices, VGScene.VertexBuffer);
                mpb.SetBuffer(VGShaderIds.Triangles, VGScene.TriangleBuffer);
                mpb.SetBuffer(VGShaderIds.Instances, VGScene.InstanceBuffer);
                mpb.SetBuffer(VGShaderIds.Materials, VGScene.MaterialBuffer);
                mpb.SetFloat(FrontSign, cascade.FrontSign);
                mpb.SetInteger(ChunkTriangles, cascade.Ctx.HwChunkTriangles);
                mpb.SetTexture(BaseMapsId, VGGpuRaster.BaseMapsOrWhite); // alpha test of VGMaterial.AlphaClip
                mpb.SetBuffer(VGShaderIds.HwClusters, view.HwClusters);
                mpb.SetBuffer(VGShaderIds.Counters, view.Counters);
                mpb.SetMatrix(ShadowViewProj, cascade.Ctx.ViewProj);
                mpb.SetVector(ShadowBias, cascade.Bias);
                mpb.SetVector(LightDirection, d.LightDirection);
                cmd.SetViewport(new Rect(slice.offsetX, slice.offsetY, slice.resolution, slice.resolution));
                cmd.DrawProceduralIndirect(Matrix4x4.identity, m_Material, 0, MeshTopology.Triangles,
                    view.Args, VGConstants.ArgsHwDraw * 4, mpb);
            }
            cmd.SetGlobalDepthBias(0f, 0f);
        }

        public void Dispose()
        {
            foreach (var cascades in m_Views.Values)
                foreach (var c in cascades) c?.View.Dispose();
            m_Views.Clear();
            LastCounters = null;
            LastCascadeViews.Clear();
            m_Culling?.Dispose(); m_Culling = null;
            CoreUtils.Destroy(m_Material); m_Material = null;
            CoreUtils.Destroy(m_CasterMesh); m_CasterMesh = null;
        }
    }
}
