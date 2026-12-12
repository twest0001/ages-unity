// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Sky.Components;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Sky.Rendering
{
    /// <summary>
    /// The sky as light: six faces rendered from the capture view, projected to
    /// spherical harmonics (ambient probe) and prefiltered (reflections).
    /// </summary>
    internal sealed unsafe class SkyAmbient : IDisposable
    {
        public const int Size = 64, Mips = 7, PrefilterSamples = 64;
        const int Rows = 6 * Size;

        readonly RenderTexture _faces;      // 2D array the capture kernel writes
        readonly RenderTexture _source;     // the same as a cube with mips
        readonly RenderTexture _prefilter;  // 2D array, one mip per roughness
        public readonly RenderTexture Reflection;
        readonly GraphicsBuffer _sums = new GraphicsBuffer(GraphicsBuffer.Target.Structured, Rows * 9, 16);
        readonly GraphicsBuffer[] _faceConstants = new GraphicsBuffer[6];
        public bool Pending { get; private set; }
        bool _disposed;

        public SkyAmbient()
        {
            _faces = Make(TextureDimension.Tex2DArray, 6, false, true, "AgesSkyCaptureFaces");
            _source = Make(TextureDimension.Cube, 1, true, false, "AgesSkyCaptureCube");
            _prefilter = Make(TextureDimension.Tex2DArray, 6, true, true, "AgesSkyPrefilterFaces");
            Reflection = Make(TextureDimension.Cube, 1, true, false, "AgesSkyReflection");
            for (int i = 0; i < 6; i++)
                _faceConstants[i] = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesSkyGpuConstants));
        }

        static RenderTexture Make(TextureDimension dimension, int slices, bool mips, bool randomWrite, string name)
        {
            var d = new RenderTextureDescriptor(Size, Size)
            {
                graphicsFormat = GraphicsFormat.R16G16B16A16_SFloat,
                dimension = dimension,
                volumeDepth = slices,
                useMipMap = mips,
                autoGenerateMips = false,
                enableRandomWrite = randomWrite,
                msaaSamples = 1,
            };
            var t = new RenderTexture(d)
            {
                name = name,
                filterMode = FilterMode.Trilinear,
                wrapMode = TextureWrapMode.Clamp,
                hideFlags = HideFlags.HideAndDontSave,
            };
            t.Create();
            return t;
        }

        // Direction through face texel (u, v): centre + u * du + v * dv.
        static readonly Vector3[] s_Centre = { Vector3.right, Vector3.left, Vector3.up, Vector3.down, Vector3.forward, Vector3.back };
        static readonly Vector3[] s_Du = { Vector3.back, Vector3.forward, Vector3.right, Vector3.right, Vector3.right, Vector3.left };
        static readonly Vector3[] s_Dv = { Vector3.down, Vector3.down, Vector3.forward, Vector3.back, Vector3.down, Vector3.down };

        /// <summary>Copies of the capture view's constants whose clip space is each face.</summary>
        public void PrepareFaces(NativeArray<AgesSkyGpuConstants> constants)
        {
            var copy = new NativeArray<AgesSkyGpuConstants>(1, Allocator.Temp);
            for (int face = 0; face < 6; face++)
            {
                copy[0] = constants[0];
                var p = (AgesSkyGpuConstants*)copy.GetUnsafePtr();
                float* m = p->view.clip_to_cr.m; // column-major
                for (int i = 0; i < 16; i++) m[i] = 0f;
                for (int i = 0; i < 3; i++)
                {
                    m[i] = s_Du[face][i];
                    m[4 + i] = s_Dv[face][i];
                    m[12 + i] = s_Centre[face][i];
                }
                m[15] = 1f;
                p->view.viewport = new AgesSkyF4 { x = Size, y = Size, z = 1f / Size, w = 1f / Size };
                p->view.exposure.w = 1f; // ndc.y = v
                _faceConstants[face].SetData(copy);
            }
        }

        /// <summary>Renders the faces, filters the reflection cube and asks for the SH sums.</summary>
        public void Record(CommandBuffer cmd, SkyShaderSet shaders, SkyBindings bindings, AgesSkyEnvironment env,
                           bool secondLight, bool matchFog, bool fog)
        {
            var capture = shaders.capture;
            int kernel = capture.FindKernel("AgesSkyCaptureCS");
            cmd.SetKeyword(capture, new LocalKeyword(capture, "AGES_SKY_SECOND_LIGHT"), secondLight);
            cmd.SetKeyword(capture, new LocalKeyword(capture, "AGES_SKY_FOG_MATCHES_VFOG"), matchFog);
            bindings.Bind(cmd, capture, kernel);
            cmd.SetComputeFloatParam(capture, "AgesSkyCaptureFog", fog ? 1f : 0f);
            cmd.SetComputeTextureParam(capture, kernel, "AgesSkyCaptureUav", _faces);
            for (int face = 0; face < 6; face++)
            {
                cmd.SetComputeConstantBufferParam(capture, SkyBindings.Constants, _faceConstants[face], 0, _faceConstants[face].stride);
                cmd.SetComputeIntParam(capture, "AgesSkyCaptureFace", face);
                cmd.DispatchCompute(capture, kernel, Size / 8, Size / 8, 1);
            }
            for (int face = 0; face < 6; face++)
            {
                cmd.CopyTexture(_faces, face, 0, _source, face, 0);
                cmd.CopyTexture(_faces, face, 0, Reflection, face, 0);
            }
            cmd.GenerateMips(_source);

            var ambient = shaders.ambient;
            int prefilter = ambient.FindKernel("AgesSkyPrefilterCS");
            cmd.SetComputeIntParam(ambient, "AgesSkyFaceSize", Size);
            cmd.SetComputeIntParam(ambient, "AgesSkyPrefilterSamples", PrefilterSamples);
            cmd.SetComputeTextureParam(ambient, prefilter, "AgesSkyCaptureCube", _source);
            for (int mip = 1; mip < Mips; mip++)
            {
                int size = Size >> mip;
                // Inverse of Unity's mip = roughness * (1.7 - 0.7 * roughness) * 6.
                float roughness = (1.7f - Mathf.Sqrt(Mathf.Max(0f, 2.89f - 2.8f * mip / (Mips - 1)))) / 1.4f;
                cmd.SetComputeIntParam(ambient, "AgesSkyPrefilterSize", size);
                cmd.SetComputeFloatParam(ambient, "AgesSkyPrefilterRoughness", roughness);
                cmd.SetComputeTextureParam(ambient, prefilter, "AgesSkyPrefilterUav", _prefilter, mip);
                int groups = (size + 7) / 8;
                cmd.DispatchCompute(ambient, prefilter, groups, groups, 6);
                for (int face = 0; face < 6; face++)
                    cmd.CopyTexture(_prefilter, face, mip, Reflection, face, mip);
            }

            int project = ambient.FindKernel("AgesSkyShProjectCS");
            cmd.SetComputeTextureParam(ambient, project, "AgesSkyCaptureTex", _faces);
            cmd.SetComputeBufferParam(ambient, project, "AgesSkyShSums", _sums);
            cmd.DispatchCompute(ambient, project, Size, 6, 1);

            Pending = true;
            float preExposure = env.PreExposure;
            cmd.RequestAsyncReadback(_sums, request => OnSums(request, env, preExposure));
        }

        void OnSums(AsyncGPUReadbackRequest request, AgesSkyEnvironment env, float preExposure)
        {
            Pending = false;
            if (_disposed || request.hasError || env == null) return;
            env.SetAmbientProbe(Probe(request.GetData<Vector4>()), preExposure);
            env.SetReflection(Reflection);
        }

        /// <summary>
        /// Unity's probe coefficients from the radiance sums: c_i = A_l k_i^2 times the
        /// integral of radiance against basis i, so that the probe evaluates to
        /// irradiance / pi.
        /// </summary>
        static SphericalHarmonicsL2 Probe(NativeArray<Vector4> rows)
        {
            Span<double> sum = stackalloc double[27];
            sum.Clear();
            for (int r = 0; r < Rows; r++)
                for (int i = 0; i < 9; i++)
                {
                    var v = rows[r * 9 + i];
                    sum[i * 3] += v.x;
                    sum[i * 3 + 1] += v.y;
                    sum[i * 3 + 2] += v.z;
                }

            // Real spherical harmonic constants for the basis order
            // 1, y, z, x, xy, yz, 3z^2-1, xz, x^2-y^2.
            ReadOnlySpan<double> k = stackalloc double[]
            {
                0.282095, 0.488603, 0.488603, 0.488603, 1.092548, 1.092548, 0.315392, 1.092548, 0.546274,
            };
            var probe = new SphericalHarmonicsL2();
            for (int i = 0; i < 9; i++)
            {
                double band = i == 0 ? 1.0 : i < 4 ? 2.0 / 3.0 : 0.25;
                for (int channel = 0; channel < 3; channel++)
                    probe[channel, i] = (float)(band * k[i] * k[i] * sum[i * 3 + channel]);
            }
            return probe;
        }

        public void Dispose()
        {
            _disposed = true;
            _sums.Dispose();
            foreach (var b in _faceConstants) b.Dispose();
            var a = _faces;
            var s = _source;
            var p = _prefilter;
            var r = Reflection;
            SkyViewGpu.Release(ref a);
            SkyViewGpu.Release(ref s);
            SkyViewGpu.Release(ref p);
            SkyViewGpu.Release(ref r);
        }
    }
}
