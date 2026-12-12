// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.Post.Rendering;
using UnityEditor;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace Ages.Post.Editor
{
    /// <summary>
    /// Runs the depth of field and convolution bloom compute shaders on small
    /// synthetic images and checks the result. Each returns null when it passes.
    /// Needs a GPU and the native library.
    /// </summary>
    public static unsafe class AgesPostGpuChecks
    {
        const string Shaders = "Packages/com.twest.ages.post/Shaders/Unity/";
        const float Near = 0.1f, Far = 100f;

        /// <summary>A frame's constants from the library for a small view.</summary>
        static AgesPostGpuConstants Constants(int width, int height, AgesPostSettings settings, out AgesPostFrameOutput output)
        {
            if (!PostSystem.TryGet(out var api, out var ctx)) throw new InvalidOperationException(PostSystem.Error ?? "the library did not open");
            var quality = new AgesPostQuality { size = (uint)sizeof(AgesPostQuality), version = AgesPostH.AGES_POST_QUALITY_VERSION };
            if (api.quality_preset(ctx, AgesPostH.AGES_POST_PRESET_DESKTOP, &quality) < 0 || api.set_quality(ctx, &quality) < 0)
                throw new InvalidOperationException("quality");
            var desc = new AgesPostViewDesc { size = (uint)sizeof(AgesPostViewDesc), version = AgesPostH.AGES_POST_VIEW_DESC_VERSION };
            AgesPostView view;
            if (api.view_create(ctx, &desc, &view) < 0) throw new InvalidOperationException("view_create");
            var input = new AgesPostFrameInput
            {
                size = (uint)sizeof(AgesPostFrameInput), version = AgesPostH.AGES_POST_FRAME_INPUT_VERSION,
                view_width = (uint)width, view_height = (uint)height, buffer_width = (uint)width, buffer_height = (uint)height,
                horizontal_fov = 1.5707963f, delta_time = 1f / 60f,
            };
            input.depth_params[0] = (1f - Far / Near) / Far;
            input.depth_params[1] = Far / Near / Far;
            input.depth_params[2] = Far - Near;
            input.depth_params[3] = Near;
            var o = new AgesPostFrameOutput { size = (uint)sizeof(AgesPostFrameOutput), version = AgesPostH.AGES_POST_FRAME_OUTPUT_VERSION };
            AgesPostGpuConstants constants;
            int r = api.build_frame(ctx, view, &input, &settings, &o, &constants);
            api.view_destroy(ctx, view);
            if (r < 0) throw new InvalidOperationException("build_frame " + AgesCore.ResultName(r));
            output = o;
            return constants;
        }

        static GraphicsBuffer UploadConstants(AgesPostGpuConstants constants)
        {
            var buffer = new GraphicsBuffer(GraphicsBuffer.Target.Constant, 1, sizeof(AgesPostGpuConstants));
            buffer.SetData(new[] { constants });
            return buffer;
        }

        static RenderTexture Target(int width, int height)
        {
            var rt = new RenderTexture(width, height, 0, GraphicsFormat.R16G16B16A16_SFloat) { enableRandomWrite = true, filterMode = FilterMode.Bilinear };
            rt.Create();
            return rt;
        }

        static Texture2D Image(int width, int height, Func<int, int, Color> pixel)
        {
            var texture = new Texture2D(width, height, TextureFormat.RGBAHalf, false) { filterMode = FilterMode.Bilinear };
            var colors = new Color[width * height];
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++) colors[y * width + x] = pixel(x, y);
            texture.SetPixels(colors);
            texture.Apply(false, false);
            return texture;
        }

        static Texture2D DepthImage(int width, int height, Func<int, int, float> viewDepth)
        {
            var texture = new Texture2D(width, height, TextureFormat.RFloat, false) { filterMode = FilterMode.Point };
            var colors = new Color[width * height];
            float p0 = (1f - Far / Near) / Far, p1 = Far / Near / Far;
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++) colors[y * width + x] = new Color((1f / viewDepth(x, y) - p1) / p0, 0f, 0f, 1f);
            texture.SetPixels(colors);
            texture.Apply(false, false);
            return texture;
        }

        static Color[] Read(RenderTexture rt)
        {
            var copy = new Texture2D(rt.width, rt.height, TextureFormat.RGBAHalf, false);
            var old = RenderTexture.active;
            RenderTexture.active = rt;
            copy.ReadPixels(new Rect(0, 0, rt.width, rt.height), 0, 0);
            RenderTexture.active = old;
            var pixels = copy.GetPixels();
            UnityEngine.Object.DestroyImmediate(copy);
            return pixels;
        }

        static void Execute(Action<CommandBuffer> record)
        {
            var cmd = new CommandBuffer { name = "AGES post check" };
            record(cmd);
            Graphics.ExecuteCommandBuffer(cmd);
            cmd.Release();
        }

        static ComputeShader Load(string file)
        {
            var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(Shaders + file);
            if (shader == null) throw new InvalidOperationException(file + " is missing");
            return shader;
        }

        static string NotFinite(Color[] pixels)
        {
            foreach (var p in pixels)
                if (float.IsNaN(p.r + p.g + p.b + p.a) || float.IsInfinity(p.r + p.g + p.b + p.a)) return "the output has a NaN or infinity";
            return null;
        }

        // ---- depth of field ---------------------------------------------------

        sealed class DofRun : IDisposable
        {
            public Color[] result;
            readonly System.Collections.Generic.List<UnityEngine.Object> _objects = new System.Collections.Generic.List<UnityEngine.Object>();
            readonly System.Collections.Generic.List<GraphicsBuffer> _buffers = new System.Collections.Generic.List<GraphicsBuffer>();

            public DofRun(int width, int height, Func<int, int, Color> color, Func<int, int, float> depth, float focusMeters, float fstop = 0f)
            {
                var settings = PostSystem.Defaults;
                if (fstop > 0f) settings.depth_of_field.fstop = fstop;
                settings.features = AgesPostH.AGES_POST_FEATURE_DEPTH_OF_FIELD;
                settings.depth_of_field.focal_distance_m = focusMeters;
                var constants = Constants(width, height, settings, out var output);
                if ((output.passes & AgesPostH.AGES_POST_PASS_DEPTH_OF_FIELD) == 0u) throw new InvalidOperationException("the library did not enable depth of field");
                int gw = (int)output.sizes.dof_gather_width, gh = (int)output.sizes.dof_gather_height;
                int tw = (int)output.sizes.dof_tile_width, th = (int)output.sizes.dof_tile_height;

                var source = Add(Image(width, height, color));
                var depthTexture = Add(DepthImage(width, height, depth));
                var target = Add(Target(width, height));
                var gather = Add(Target(gw, gh));
                var bg = Add(Target(gw, gh)); var fg = Add(Target(gw, gh));
                var bg2 = Add(Target(gw, gh)); var fg2 = Add(Target(gw, gh));
                var constantBuffer = Buffer(UploadConstants(constants));
                var tiles = Buffer(new GraphicsBuffer(GraphicsBuffer.Target.Structured, tw * th * 2, sizeof(uint)));
                var dilated = Buffer(new GraphicsBuffer(GraphicsBuffer.Target.Structured, tw * th * 2, sizeof(uint)));
                Execute(cmd => AgesPostCompute.Run(cmd, new AgesPostCompute.DepthOfField
                {
                    shader = Load("AgesPostDof.compute"), constants = constantBuffer, tiles = tiles, tilesDilated = dilated,
                    source = source, depth = depthTexture, gather = gather, background = bg, foreground = fg,
                    background2 = bg2, foreground2 = fg2, target = target, width = width, height = height,
                    gatherWidth = gw, gatherHeight = gh, tileWidth = tw, tileHeight = th,
                }));
                result = Read(target);
            }

            T Add<T>(T o) where T : UnityEngine.Object { _objects.Add(o); return o; }
            GraphicsBuffer Buffer(GraphicsBuffer b) { _buffers.Add(b); return b; }

            public void Dispose()
            {
                foreach (var o in _objects) UnityEngine.Object.DestroyImmediate(o);
                foreach (var b in _buffers) b.Release();
            }
        }

        static float Contrast(Color[] pixels, int width, int height)
        {
            // Mean absolute difference between horizontal neighbours, away from the borders.
            double sum = 0; int n = 0;
            for (int y = 8; y < height - 8; y++)
                for (int x = 8; x < width - 9; x++) { sum += Mathf.Abs(pixels[y * width + x].r - pixels[y * width + x + 1].r); n++; }
            return (float)(sum / n);
        }

        /// <summary>Everything at the focal distance comes out unchanged.</summary>
        public static string DepthOfFieldFocusPlane()
        {
            const int w = 128, h = 96;
            using (var run = new DofRun(w, h, (x, y) => ((x + y) & 1) == 0 ? Color.white : Color.black, (x, y) => 4f, 4f))
            {
                var bad = NotFinite(run.result);
                if (bad != null) return bad;
                float before = 1f, after = Contrast(run.result, w, h);
                if (after < 0.98f * before) return $"the focus plane was blurred: contrast {after:0.000} of {before:0.000}";
            }
            return null;
        }

        /// <summary>Far and near surfaces are blurred; the blur is not noise or a darkening.</summary>
        public static string DepthOfFieldBlursOutOfFocus()
        {
            const int w = 256, h = 192;
            // A wide open lens focused close, so the blur is several pixels even in a small image.
            foreach (float depth in new[] { 60f, 0.12f })
                using (var run = new DofRun(w, h, (x, y) => ((x / 2 + y / 2) & 1) == 0 ? new Color(2f, 2f, 2f, 1f) : Color.black, (x, y) => depth, 0.3f, 1f))
                {
                    var bad = NotFinite(run.result);
                    if (bad != null) return bad;
                    float contrast = Contrast(run.result, w, h);
                    if (contrast > 0.75f) return $"depth {depth} m was not blurred: contrast {contrast:0.000} of 1.000";
                    double mean = 0;
                    foreach (var p in run.result) mean += p.r;
                    mean /= run.result.Length;
                    if (mean < 0.8 || mean > 1.2) return $"depth {depth} m changed the mean brightness to {mean:0.00} (expected 1)";
                }
            return null;
        }

        /// <summary>A sharp subject in front of a blurred far background keeps its edge.</summary>
        public static string DepthOfFieldKeepsFocusedSubject()
        {
            const int w = 256, h = 192;
            Func<int, int, bool> subject = (x, y) => x > 80 && x < 176 && y > 48 && y < 144;
            using (var run = new DofRun(w, h, (x, y) => subject(x, y) ? new Color(1f, 0f, 0f, 1f) : new Color(0f, 0f, 1f, 1f),
                                        (x, y) => subject(x, y) ? 0.3f : 60f, 0.3f, 1f))
            {
                var inside = run.result[96 * w + 128];
                var edgeIn = run.result[96 * w + 82];
                var edgeOut = run.result[96 * w + 70];
                if (inside.r < 0.97f || inside.b > 0.03f) return $"the subject changed color: {inside}";
                if (edgeIn.r < 0.8f) return $"the subject's edge was eaten by the blurred background: {edgeIn}";
                if (edgeOut.b < 0.5f) return $"the background next to the subject lost its color: {edgeOut}";
            }
            return null;
        }

        // ---- convolution bloom ------------------------------------------------

        /// <summary>The transform followed by its inverse returns the input times the pixel count.</summary>
        public static string BloomTransformRoundTrip()
        {
            var settings = PostSystem.Defaults;
            settings.features = AgesPostH.AGES_POST_FEATURE_CONVOLUTION_BLOOM;
            var constants = Constants(96, 64, settings, out var output);
            int w = (int)output.sizes.bloom_fft_width, h = (int)output.sizes.bloom_fft_height;
            if (w == 0 || h == 0) return "the library gave no transform size";
            var shader = Load("AgesPostBloom.compute");
            var buffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 3 * w * h, 2 * sizeof(float));
            var constantBuffer = UploadConstants(constants);
            try
            {
                var data = new Vector2[3 * w * h];
                var random = new System.Random(5);
                for (int i = 0; i < data.Length; i++) data[i] = new Vector2((float)random.NextDouble(), 0f);
                buffer.SetData(data);
                Execute(cmd =>
                {
                    cmd.SetComputeConstantBufferParam(shader, Shader.PropertyToID("AgesPostConstants"), constantBuffer, 0, sizeof(AgesPostGpuConstants));
                    AgesPostCompute.Fft(cmd, shader, buffer, w, h, false);
                    AgesPostCompute.Fft(cmd, shader, buffer, w, h, true);
                });
                var back = new Vector2[data.Length];
                buffer.GetData(back);
                float scale = w * h, worst = 0f;
                for (int i = 0; i < data.Length; i++)
                    worst = Mathf.Max(worst, Mathf.Abs(back[i].x / scale - data[i].x), Mathf.Abs(back[i].y / scale));
                return worst < 2e-3f ? null : $"round trip error {worst} on a {w}x{h} transform";
            }
            finally
            {
                buffer.Release();
                constantBuffer.Release();
            }
        }

        /// <summary>A point of light spreads, and the image keeps its energy.</summary>
        public static string BloomSpreadsAndKeepsEnergy()
        {
            const int w = 96, h = 64;
            var settings = PostSystem.Defaults;
            settings.features = AgesPostH.AGES_POST_FEATURE_CONVOLUTION_BLOOM;
            settings.bloom.intensity = 1f;
            var constants = Constants(w, h, settings, out var output);
            int fw = (int)output.sizes.bloom_fft_width, fh = (int)output.sizes.bloom_fft_height;
            var source = Image(w, h, (x, y) => x == 48 && y == 32 ? new Color(100f, 100f, 100f, 1f) : new Color(0.01f, 0.01f, 0.01f, 1f));
            var target = Target(w, h);
            var constantBuffer = UploadConstants(constants);
            var spectrum = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 3 * fw * fh, 2 * sizeof(float));
            var kernel = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 3 * fw * fh, 2 * sizeof(float));
            var stats = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 5, 4 * sizeof(float));
            try
            {
                Execute(cmd => AgesPostCompute.Run(cmd, new AgesPostCompute.Bloom
                {
                    shader = Load("AgesPostBloom.compute"), constants = constantBuffer, spectrum = spectrum,
                    kernelSpectrum = kernel, stats = stats, source = source, target = target,
                    width = w, height = h, fftWidth = fw, fftHeight = fh, rebuildKernel = true,
                }));
                var pixels = Read(target);
                var bad = NotFinite(pixels);
                if (bad != null) return bad;
                double before = 100.0 + 0.01 * (w * h - 1), after = 0;
                foreach (var p in pixels) after += p.r;
                if (after < 0.85 * before || after > 1.05 * before) return $"energy {after:0.0} of {before:0.0}";
                var peak = pixels[32 * w + 48].r;
                if (peak > 0.97f * 100f) return $"the point did not spread: peak {peak}";
                if (pixels[32 * w + 60].r < pixels[32 * w + 88].r + 0.002f) return $"the glow does not fall off with distance: {pixels[32 * w + 60].r} at 12 pixels, {pixels[32 * w + 88].r} at 40";
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(source);
                UnityEngine.Object.DestroyImmediate(target);
                constantBuffer.Release(); spectrum.Release(); kernel.Release(); stats.Release();
            }
            return null;
        }

        /// <summary>With intensity 0 the bloom pass is the identity.</summary>
        public static string BloomOffIsIdentity()
        {
            const int w = 96, h = 64;
            var settings = PostSystem.Defaults;
            settings.features = AgesPostH.AGES_POST_FEATURE_CONVOLUTION_BLOOM;
            settings.bloom.intensity = 1f;
            var constants = Constants(w, h, settings, out var output);
            constants.bloom.setup.x = 0f;
            int fw = (int)output.sizes.bloom_fft_width, fh = (int)output.sizes.bloom_fft_height;
            var source = Image(w, h, (x, y) => new Color(x / (float)w, y / (float)h, 0.5f, 1f));
            var target = Target(w, h);
            var constantBuffer = UploadConstants(constants);
            var spectrum = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 3 * fw * fh, 2 * sizeof(float));
            var kernel = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 3 * fw * fh, 2 * sizeof(float));
            var stats = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 5, 4 * sizeof(float));
            try
            {
                Execute(cmd => AgesPostCompute.Run(cmd, new AgesPostCompute.Bloom
                {
                    shader = Load("AgesPostBloom.compute"), constants = constantBuffer, spectrum = spectrum,
                    kernelSpectrum = kernel, stats = stats, source = source, target = target,
                    width = w, height = h, fftWidth = fw, fftHeight = fh, rebuildKernel = true,
                }));
                var pixels = Read(target);
                for (int i = 0; i < pixels.Length; i += 97)
                {
                    int x = i % w, y = i / w;
                    if (Mathf.Abs(pixels[i].r - x / (float)w) > 2e-3f || Mathf.Abs(pixels[i].g - y / (float)h) > 2e-3f)
                        return $"pixel {x},{y} changed to {pixels[i]}";
                }
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(source);
                UnityEngine.Object.DestroyImmediate(target);
                constantBuffer.Release(); spectrum.Release(); kernel.Release(); stats.Release();
            }
            return null;
        }
    }
}
