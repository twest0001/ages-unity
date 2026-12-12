// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Stand-in for the native library's build_frame, written against the same
// contract (ages_manylight.h): frustum culled, camera-relative light records,
// the previous-frame index and power ratio of each, and the constant block.
// Main thread, managed, no hot-swap state. Replace with the native binding.
using System;
using System.Collections.Generic;
using Unity.Mathematics;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.ManyLight
{
    public sealed class AgesManyLightManagedSource : IAgesManyLightFrameSource, IDisposable
    {
        const int MaxViewLights = 32767;

        sealed class View
        {
            public GraphicsBuffer lights, prevIndex, powerRatio;
            public AgesManyLightGpuLight[] lightData = new AgesManyLightGpuLight[64];
            public uint[] prevData = new uint[64];
            public float[] ratioData = new float[64];
            public Dictionary<EntityId, (int index, float power)> last = new Dictionary<EntityId, (int, float)>();
            public Dictionary<EntityId, (int index, float power)> next = new Dictionary<EntityId, (int, float)>();
            public Matrix4x4 prevViewProj;
            public Vector3 prevPosition;
            public Vector2Int size;
            public Vector4 shape;
            public int frame;
            public bool hasHistory;

            public void Release()
            {
                lights?.Release();
                prevIndex?.Release();
                powerRatio?.Release();
                lights = prevIndex = powerRatio = null;
            }
        }

        readonly Dictionary<EntityId, View> _views = new Dictionary<EntityId, View>();
        readonly Plane[] _planes = new Plane[6];

        public AgesManyLightQuality Quality = new AgesManyLightQuality();

        public bool TryBuildFrame(Camera camera, int viewWidth, int viewHeight, out AgesManyLightFrame frame)
        {
            frame = default;
            if (AgesManyLightSource.All.Count == 0 || camera.orthographic) return false;
            if (!_views.TryGetValue(camera.GetEntityId(), out var view))
                _views.Add(camera.GetEntityId(), view = new View());

            int capacity = Mathf.Min(AgesManyLightSource.All.Count, MaxViewLights);
            if (view.lightData.Length < capacity)
            {
                int n = Mathf.NextPowerOfTwo(capacity);
                view.lightData = new AgesManyLightGpuLight[n];
                view.prevData = new uint[n];
                view.ratioData = new float[n];
            }

            var position = camera.transform.position;
            GeometryUtility.CalculateFrustumPlanes(camera, _planes);
            view.next.Clear();
            int count = 0;
            foreach (var source in AgesManyLightSource.All)
            {
                if (count >= MaxViewLights) break;
                var t = source.transform;
                var linear = source.color.linear * source.intensity;
                float power = 0.2126f * linear.r + 0.7152f * linear.g + 0.0722f * linear.b;
                if (!(power > 0f) || !(source.range > 0f) || !InFrustum(t.position, source.range)) continue;
                var record = new AgesManyLightGpuLight
                {
                    positionCr = t.position - position,
                    invRange = 1f / source.range,
                    color = new Vector3(linear.r, linear.g, linear.b),
                    direction = t.forward,
                    tangent = t.right,
                    sourceRadius = Mathf.Max(source.sourceRadius, 0.01f),
                    sourceLength = source.sourceLength,
                    spotCosOuter = -1f,
                    diffuseScale = 1f,
                    specularScale = 1f,
                    flags = (uint)source.type | (source.castShadows ? 1u << 3 : 0u) |
                            (source.sourceRadius > 0f || source.sourceLength > 0f ? 1u << 4 : 0u) | (0xFFFFu << 16),
                };
                if (source.type == AgesManyLightType.Rect)
                {
                    record.sourceRadius = Mathf.Max(0.5f * source.rectSize.x, 0.01f);
                    record.sourceLength = 0.5f * source.rectSize.y;
                    record.flags &= ~(1u << 4);
                    if (source.rectSize.x > 0f || source.rectSize.y > 0f) record.flags |= 1u << 4;
                }
                else if (source.type == AgesManyLightType.Spot)
                {
                    float outer = Mathf.Cos(source.outerAngle * Mathf.Deg2Rad);
                    float inner = Mathf.Cos(Mathf.Min(source.innerAngle, source.outerAngle) * Mathf.Deg2Rad);
                    record.spotCosOuter = outer;
                    record.spotScale = 1f / Mathf.Max(inner - outer, 1e-4f);
                }

                var id = source.GetEntityId();
                uint previous = 0xFFFFFFFFu;
                float ratio = 1f;
                if (view.last.TryGetValue(id, out var old))
                {
                    previous = (uint)old.index;
                    ratio = old.power / Mathf.Max(power, 0.01f);
                }
                view.lightData[count] = record;
                view.prevData[count] = previous;
                view.ratioData[count] = ratio;
                view.next[id] = (count, power);
                count++;
            }
            (view.last, view.next) = (view.next, view.last);

            int size = Mathf.Max(count, 1);
            if (view.lights == null || view.lights.count < size)
            {
                view.Release();
                int n = Mathf.NextPowerOfTwo(size);
                view.lights = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, AgesManyLightGpuLight.Size);
                view.prevIndex = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, 4);
                view.powerRatio = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, 4);
            }
            if (count > 0)
            {
                view.lights.SetData(view.lightData, 0, 0, count);
                view.prevIndex.SetData(view.prevData, 0, 0, count);
                view.powerRatio.SetData(view.ratioData, 0, 0, count);
            }

            var viewSize = new Vector2Int(viewWidth, viewHeight);
            var shape = new Vector4(Quality.Downsample.x, Quality.Downsample.y, Quality.SampleLayout.x, Quality.SampleLayout.y);
            bool historyValid = view.hasHistory && view.size == viewSize && view.shape == shape;
            frame.constants = Constants(camera, viewSize, count, view, historyValid);
            frame.lights = view.lights;
            frame.prevIndex = view.prevIndex;
            frame.powerRatio = view.powerRatio;
            frame.resetHistory = !historyValid;

            view.size = viewSize;
            view.shape = shape;
            view.hasHistory = true;
            view.frame++;
            return true;
        }

        AgesManyLightGpuConstants Constants(Camera camera, Vector2Int size, int lights, View view, bool historyValid)
        {
            var q = Quality;
            var position = camera.transform.position;
            var viewMatrix = camera.worldToCameraMatrix;
            viewMatrix.SetColumn(3, new Vector4(0f, 0f, 0f, 1f)); // camera-relative input
            var viewProj = GL.GetGPUProjectionMatrix(camera.nonJitteredProjectionMatrix, true) * viewMatrix;
            var previous = historyValid
                ? view.prevViewProj * Matrix4x4.Translate(position - view.prevPosition)
                : viewProj;
            view.prevViewProj = viewProj;
            view.prevPosition = position;

            var down = q.Downsample;
            var layout = q.SampleLayout;
            int dw = (size.x + down.x - 1) / down.x, dh = (size.y + down.y - 1) / down.y;
            int slices = Mathf.Max(q.gridSlices, 1);
            int stride = 1 + q.maxLightsPerCell;
            int cellPixels = Mathf.Max(q.gridPixelSize, 8);
            // Keep the cell buffer under 2^26 words whatever the settings ask for.
            int gx, gy;
            while (true)
            {
                gx = (size.x + cellPixels - 1) / cellPixels;
                gy = (size.y + cellPixels - 1) / cellPixels;
                if ((long)gx * gy * slices * stride <= 1L << 26) break;
                cellPixels *= 2;
            }
            // Exponential depth slices from the near plane (at least 0.1 m) to the far end.
            float near = Mathf.Max(camera.nearClipPlane, 0.1f);
            float far = q.gridMaxDistance > 0f ? q.gridMaxDistance : camera.farClipPlane;
            far = Mathf.Max(far, 2f * near);
            float zScale = slices > 1 ? slices / Mathf.Log(far / near, 2f) : 0f;

            var api = SystemInfo.graphicsDeviceType;
            int flags = 0;
            if (api != GraphicsDeviceType.OpenGLCore && api != GraphicsDeviceType.OpenGLES3)
                flags |= AgesManyLightGpuConstants.ClipDepthZeroToOne;
            if (SystemInfo.usesReversedZBuffer) flags |= AgesManyLightGpuConstants.ClipReversedZ;
            if (SystemInfo.graphicsUVStartsAtTop) flags |= AgesManyLightGpuConstants.ClipUvYDown;
            if (historyValid) flags |= AgesManyLightGpuConstants.HistoryValid;

            bool rays = q.hardwareRays && SystemInfo.supportsInlineRayTracing;
            int features = 0;
            if (q.guideByHistory) features |= AgesManyLightGpuConstants.FeatureGuideByHistory;
            if (q.temporal) features |= AgesManyLightGpuConstants.FeatureTemporal;
            if (q.spatial) features |= AgesManyLightGpuConstants.FeatureSpatial;
            if (q.screenTraces) features |= AgesManyLightGpuConstants.FeatureScreenTraces;
            if (rays) features |= AgesManyLightGpuConstants.FeatureHardwareRays;
            if (q.softShadows) features |= AgesManyLightGpuConstants.FeatureSoftShadows;

            var forward = camera.transform.forward;
            int hx = (size.x + 7) / 8, hy = (size.y + 7) / 8;
            return new AgesManyLightGpuConstants
            {
                worldCrToClip = viewProj,
                clipToWorldCr = viewProj.inverse,
                prevWorldCrToClip = previous,
                cameraForwardNear = new Vector4(forward.x, forward.y, forward.z, camera.nearClipPlane),
                viewSize = new Vector4(size.x, size.y, 1f / size.x, 1f / size.y),
                downsampledSize = new Vector4(dw, dh, 1f / dw, 1f / dh),
                sampleLayout = new int4(down.x, down.y, layout.x, layout.y),
                grid = new int4(gx, gy, slices, stride),
                gridZ = new Vector4(cellPixels, zScale, -Mathf.Log(near, 2f) * zScale, q.maxLightsPerCell),
                counts = new int4(lights, view.frame & 0x7FFFFFFF, flags | (features << AgesManyLightGpuConstants.FeatureShift), 0),
                sampling = new Vector4(q.minSampleWeight, q.hiddenWeight, q.hiddenWeightHistoryMiss, 1f),
                shading = new Vector4(q.maxShadingWeight, q.maxShadingWeightHidden, 1f, 0f),
                temporal = new Vector4(q.minFramesOnHistoryMiss, q.temporal ? q.maxFramesAccumulated : 1,
                                       q.neighborhoodClampScale, q.historyDistanceThreshold),
                spatial = new Vector4(q.spatialDepthWeightScale, q.spatialKernelRadius, q.spatialSamples,
                                      q.spatialMaxDisocclusionFrames),
                spatial2 = new Vector4(q.disocclusionDiffuseScale, q.disocclusionSpecularScale, q.historyStdDevThreshold, 0f),
                screenTrace = new Vector4(q.traceIterations, q.traceMaxDistance,
                                          // Nothing resumes an occluded ray without hardware rays.
                                          rays ? q.traceDepthThickness
                                               : Mathf.Max(q.traceDepthThickness, q.traceDepthThicknessNoRays),
                                          q.traceNormalBias),
                hash = new int4(hx, hy, hx, hy),
            };
        }

        bool InFrustum(Vector3 centre, float radius)
        {
            foreach (var plane in _planes)
                if (plane.GetDistanceToPoint(centre) < -radius) return false;
            return true;
        }

        public void ReleaseCamera(Camera camera)
        {
            if (!_views.TryGetValue(camera.GetEntityId(), out var view)) return;
            view.Release();
            _views.Remove(camera.GetEntityId());
        }

        public void Dispose()
        {
            foreach (var view in _views.Values) view.Release();
            _views.Clear();
        }
    }
}
