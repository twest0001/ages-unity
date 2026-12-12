// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Engine/Private/SceneView.cpp
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapProjectionCommon.ush
// Original: Engine/Source/Runtime/Renderer/Private/VirtualShadowMaps/VirtualShadowMapArray.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Fills the _AgesVsmViewConstants block of Shaders/AgesVsmViewConstants.hlsl
// (16 float4 rows, same order): view matrices, the world size of a pixel, the
// screen ray scale and the marking defaults.
using System;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace Ages.Shadows.Gpu
{
    /// <summary>The camera as the marking and projection kernels see it.</summary>
    internal struct AgesVsmViewData
    {
        public Matrix4x4 View;              // world to view
        public Matrix4x4 Projection;        // as authored on the camera
        public Matrix4x4 GpuProjection;     // as used to render the depth texture
        public Vector3 CameraPosition;
        public int Width, Height;
        public bool Orthographic;
        public uint FrameIndex;             // 0 when nothing accumulates over time

        public static AgesVsmViewData From(AgesVsmFrameContext ctx, int width, int height)
        {
            var v = new AgesVsmViewData { Width = width, Height = height };
            var data = ctx.CameraData;
            Camera camera = ctx.Camera != null ? ctx.Camera : data.camera;
            if (data != null)
            {
                v.View = data.GetViewMatrix();
                v.Projection = data.GetProjectionMatrix();
                // URP renders the camera depth into a texture.
                v.GpuProjection = GL.GetGPUProjectionMatrix(v.Projection, true);
                v.CameraPosition = data.worldSpaceCameraPos;
                v.FrameIndex = data.antialiasing == AntialiasingMode.TemporalAntiAliasing ? ctx.FrameNumber : 0u;
            }
            else
            {
                v.View = camera.worldToCameraMatrix;
                v.Projection = camera.projectionMatrix;
                v.GpuProjection = GL.GetGPUProjectionMatrix(camera.projectionMatrix, true);
                v.CameraPosition = camera.transform.position;
            }
            v.Orthographic = camera.orthographic;
            return v;
        }

        /// <summary>Translated world (world minus camera position) to clip.</summary>
        public Matrix4x4 TranslatedViewProjection
        {
            get
            {
                Matrix4x4 rotation = View;
                rotation.SetColumn(3, new Vector4(0, 0, 0, 1));
                return GpuProjection * rotation;
            }
        }

        /// <summary>(pixel x, pixel y, device depth, 1) to translated world, column-vector form.</summary>
        public Matrix4x4 PixelToTranslatedWorld
        {
            get
            {
                Matrix4x4 pixelToClip = Matrix4x4.identity;
                pixelToClip.m00 = 2f / Width;
                pixelToClip.m03 = -1f;
                pixelToClip.m11 = -2f / Height;
                pixelToClip.m13 = 1f;
                return TranslatedViewProjection.inverse * pixelToClip;
            }
        }

        public void Write(NativeArray<Vector4> rows, in Settings settings)
        {
            if (rows.Length != RowCount) throw new ArgumentException("view constant rows", nameof(rows));

            Matrix4x4 toWorld = PixelToTranslatedWorld;
            Matrix4x4 clipToPixel = Matrix4x4.identity;
            clipToPixel.m00 = Width * 0.5f;
            clipToPixel.m03 = Width * 0.5f;
            clipToPixel.m11 = -Height * 0.5f;
            clipToPixel.m13 = Height * 0.5f;
            Matrix4x4 toPixel = clipToPixel * TranslatedViewProjection;
            // HLSL multiplies row vectors, so its rows are the columns here.
            for (int i = 0; i < 4; i++)
            {
                rows[i] = toWorld.GetColumn(i);
                rows[4 + i] = toPixel.GetColumn(i);
            }

            float p00 = Mathf.Abs(Projection.m00);
            float p11 = Mathf.Abs(Projection.m11);
            float pixelRadius = Mathf.Min(1f / (Width * p00), 1f / (Height * p11));
            Vector3 preView = -CameraPosition;
            rows[8] = new Vector4(preView.x, preView.y, preView.z, pixelRadius);
            rows[9] = new Vector4(0, 0, 0, Orthographic ? 0f : 1f);
            var forward = new Vector3(-View.m20, -View.m21, -View.m22);
            rows[10] = new Vector4(forward.x, forward.y, forward.z, Orthographic ? 1f : 0f);
            rows[11] = new Vector4(Width, Height, 1f / Width, 1f / Height);
            rows[12] = AsFloats(0u, 0u, (uint)settings.MarkingStride, (uint)settings.MarkingStride);
            rows[13] = new Vector4(settings.PageDilationDirectional, settings.PageDilationLocal,
                                   settings.CullBackfacingPixels ? 1f : 0f, settings.MarkCoarsePagesLocal ? 1f : 0f);
            rows[14] = AsFloats((uint)settings.DirectionalLightCount, (uint)settings.LocalLightCount, 0u, FrameIndex);
            rows[15] = new Vector4(settings.MinNormalBias,
                                   Orthographic ? 0f : 1f / p00,
                                   Orthographic ? 1f / p00 : 0f,
                                   1f / p11);
        }

        public const int RowCount = 16;

        static Vector4 AsFloats(uint x, uint y, uint z, uint w) =>
            new Vector4(BitConverter.Int32BitsToSingle((int)x), BitConverter.Int32BitsToSingle((int)y),
                        BitConverter.Int32BitsToSingle((int)z), BitConverter.Int32BitsToSingle((int)w));

        /// <summary>Marking and projection tuning (defaults as in the source engine).</summary>
        public struct Settings
        {
            public int MarkingStride;
            public float PageDilationDirectional, PageDilationLocal;
            public bool CullBackfacingPixels, MarkCoarsePagesLocal;
            public int DirectionalLightCount, LocalLightCount;
            public float MinNormalBias;     // host units

            public static Settings Default => new Settings
            {
                MarkingStride = 2,
                PageDilationDirectional = 0.05f,
                PageDilationLocal = 0.05f,
                CullBackfacingPixels = true,
                MarkCoarsePagesLocal = true,
                MinNormalBias = 0.0002f,
            };
        }
    }
}
