// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Runtime.InteropServices;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Sky.Rendering
{
    /// <summary>
    /// URP's visible point and spot lights for the sky's local light hook
    /// (AgesSkyUnityHooks.hlsl, keyword AGES_SKY_CLOUD_SAMPLE_LOCAL_LIGHTS), with
    /// URP's own distance and cone attenuation. Unshadowed.
    /// </summary>
    internal sealed class SkyLocalLights : IDisposable
    {
        public const int MaxLights = 16;

        [StructLayout(LayoutKind.Sequential)]
        public struct Record
        {
            public Vector4 positionRange;   // camera-relative position (host units), 1 / range^2
            public Vector4 color;           // rgb: URP colour x intensity x pi / pre-exposure (lux at 1 unit)
            public Vector4 spotDirection;   // xyz toward where the spot points; w 1 for a spot
            public Vector4 spotAttenuation; // URP: x 1 / (cos inner - cos outer), y -cos outer * x
        }

        public readonly Record[] Records = new Record[MaxLights];
        public int Count;
        GraphicsBuffer _buffer;

        public GraphicsBuffer Buffer =>
            _buffer ??= new GraphicsBuffer(GraphicsBuffer.Target.Structured, MaxLights, Marshal.SizeOf<Record>());

        /// <summary>Fills the records for this camera; returns the count.</summary>
        public int Gather(UniversalLightData lights, Vector3 cameraPosition, float preExposure)
        {
            Count = 0;
            if (lights == null) return 0;
            NativeArray<VisibleLight> visible = lights.visibleLights;
            float scale = Mathf.PI / Mathf.Max(preExposure, 1e-6f);
            for (int i = 0; i < visible.Length && Count < MaxLights; i++)
            {
                var v = visible[i];
                if (v.lightType != LightType.Point && v.lightType != LightType.Spot) continue;
                Color c = v.finalColor;
                if (!(c.maxColorComponent > 0f) || !(v.range > 0f)) continue;
                var toWorld = v.localToWorldMatrix;
                Vector3 position = (Vector3)toWorld.GetColumn(3) - cameraPosition;
                var r = new Record
                {
                    positionRange = new Vector4(position.x, position.y, position.z, 1f / (v.range * v.range)),
                    color = new Vector4(c.r * scale, c.g * scale, c.b * scale, 0f),
                };
                if (v.lightType == LightType.Spot)
                {
                    Vector3 forward = ((Vector3)toWorld.GetColumn(2)).normalized;
                    float cosOuter = Mathf.Cos(Mathf.Deg2Rad * v.spotAngle * 0.5f);
                    float inner = v.light != null ? v.light.innerSpotAngle : v.spotAngle * 0.8f;
                    float cosInner = Mathf.Cos(Mathf.Deg2Rad * inner * 0.5f);
                    float invRange = 1f / Mathf.Max(cosInner - cosOuter, 0.001f);
                    r.spotDirection = new Vector4(forward.x, forward.y, forward.z, 1f);
                    r.spotAttenuation = new Vector4(invRange, -cosOuter * invRange, 0f, 0f);
                }
                Records[Count++] = r;
            }
            return Count;
        }

        public void Dispose()
        {
            _buffer?.Dispose();
            _buffer = null;
        }
    }
}
