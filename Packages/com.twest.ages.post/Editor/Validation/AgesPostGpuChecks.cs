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
        /// <summary>Opens the library, so default settings read afterwards are valid.</summary>
        public static void OpenLibrary()
        {
            if (!PostSystem.TryGet(out var api, out var ctx)) throw new InvalidOperationException(PostSystem.Error ?? "the library did not open");
        }

        static AgesPostGpuConstants Constants(int width, int height, AgesPostSettings settings, out AgesPostFrameOutput output, bool cut = false, bool warm = false)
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
            // A view's first frame always cuts; `warm` builds a frame first so the next one continues the history.
            if (warm && api.build_frame(ctx, view, &input, &settings, &o, &constants) < 0) throw new InvalidOperationException("build_frame");
            if (cut) input.flags |= AgesPostH.AGES_POST_FRAME_CAMERA_CUT;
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

        /// <summary>
        /// Collects the driver warnings that mean a draw ran without a buffer it needs. The graphics driver writes these to the
        /// editor log file, not through Debug.Log, so the new part of that file is read as well as the managed log.
        /// </summary>
        public sealed class UnboundBufferWatch : IDisposable
        {
            readonly System.Collections.Generic.List<string> _hits = new System.Collections.Generic.List<string>();
            readonly string _logPath = Application.consoleLogPath;
            long _offset;

            public UnboundBufferWatch()
            {
                _offset = LogLength();
                Application.logMessageReceivedThreaded += OnLog;
            }

            static bool Matches(string message) => message.Contains("none provided") || message.Contains("Skipping draw calls");

            void OnLog(string message, string stack, LogType type)
            {
                if (Matches(message)) lock (_hits) _hits.Add(message);
            }

            long LogLength()
            {
                try { return string.IsNullOrEmpty(_logPath) || !System.IO.File.Exists(_logPath) ? 0 : new System.IO.FileInfo(_logPath).Length; }
                catch (System.IO.IOException) { return 0; }
            }

            /// <summary>Null when nothing was reported. Call after a readback, so the GPU work has finished.</summary>
            public string Problem
            {
                get
                {
                    try
                    {
                        if (!string.IsNullOrEmpty(_logPath) && System.IO.File.Exists(_logPath))
                            using (var stream = new System.IO.FileStream(_logPath, System.IO.FileMode.Open, System.IO.FileAccess.Read, System.IO.FileShare.ReadWrite))
                            {
                                long length = stream.Length;
                                if (length > _offset)
                                {
                                    stream.Seek(_offset, System.IO.SeekOrigin.Begin);
                                    using (var reader = new System.IO.StreamReader(stream))
                                        for (string line; (line = reader.ReadLine()) != null;)
                                            if (Matches(line)) lock (_hits) _hits.Add(line);
                                    _offset = length;
                                }
                            }
                    }
                    catch (System.IO.IOException) { }
                    lock (_hits) return _hits.Count == 0 ? null : string.Join(" | ", new System.Collections.Generic.HashSet<string>(_hits));
                }
            }

            public void Dispose() { Application.logMessageReceivedThreaded -= OnLog; }
        }

        sealed class DofRun : IDisposable
        {
            public Color[] result;
            readonly System.Collections.Generic.List<UnityEngine.Object> _objects = new System.Collections.Generic.List<UnityEngine.Object>();
            readonly System.Collections.Generic.List<GraphicsBuffer> _buffers = new System.Collections.Generic.List<GraphicsBuffer>();

            public int scatterSprites, maxSprites;
            public float maxCoc;

            public DofRun(int width, int height, Func<int, int, Color> color, Func<int, int, float> depth, float focusMeters, float fstop = 0f,
                SettingsTweak tweak = null)
            {
                var settings = PostSystem.Defaults;
                if (fstop > 0f) settings.depth_of_field.fstop = fstop;
                settings.features = AgesPostH.AGES_POST_FEATURE_DEPTH_OF_FIELD;
                settings.depth_of_field.focal_distance_m = focusMeters;
                tweak?.Invoke(ref settings);
                using var watch = new UnboundBufferWatch();
                var constants = Constants(width, height, settings, out var output);
                if ((output.passes & AgesPostH.AGES_POST_PASS_DEPTH_OF_FIELD) == 0u) throw new InvalidOperationException("the library did not enable depth of field");
                int gw = (int)output.sizes.dof_gather_width, gh = (int)output.sizes.dof_gather_height;
                int tw = (int)output.sizes.dof_tile_width, th = (int)output.sizes.dof_tile_height;
                int sprites = (int)output.sizes.dof_max_scatter_sprites;
                maxCoc = output.max_background_coc_px;
                maxSprites = sprites;

                var source = Add(Image(width, height, color));
                var depthTexture = Add(DepthImage(width, height, depth));
                var target = Add(Target(width, height));
                var gather = Add(Target(gw, gh)); var gather2 = Add(Target(gw, gh));
                var bg = Add(Target(gw, gh)); var fg = Add(Target(gw, gh));
                var bg2 = Add(Target(gw, gh)); var fg2 = Add(Target(gw, gh));
                var scatterFg = Add(Target(gw, gh)); var scatterBg = Add(Target(gw, gh));
                var hole = Add(Target(gw, gh)); var occlusion = Add(Target(gw, gh));
                var constantBuffer = Buffer(UploadConstants(constants));
                var view = new PostView();
                _views.Add(view);
                view.EnsureDepthOfField(tw * th, sprites, (int)Mathf.Max(output.sizes.dof_bokeh_lut_size, 32u));
                var material = new Material(AssetDatabase.LoadAssetAtPath<Shader>(Shaders + "AgesPostDofScatter.shader"));
                Add(material);
                float tanHalf = Mathf.Tan(0.5f * FieldOfView);
                var lens = AgesPostLensGeometry.Compute(settings.depth_of_field.focal_distance_m, settings.depth_of_field.fstop,
                    settings.depth_of_field.sensor_width_mm, settings.depth_of_field.squeeze_factor,
                    settings.depth_of_field.aspect_ratio_scalar, tanHalf, width, height);
                Execute(cmd => AgesPostCompute.Run(cmd, new AgesPostCompute.DepthOfField
                {
                    shader = Load("AgesPostDof.compute"), scatterMaterial = sprites > 0 ? material : null, constants = constantBuffer,
                    tiles = view.tiles, tilesDilated = view.tilesDilated, scatterCount = view.scatterCount, scatterArgs = view.scatterArgs,
                    scatterFgList = view.scatterFgList, scatterBgList = view.scatterBgList, bokehPos = view.bokehPos, bokehEdge = view.bokehEdge,
                    source = source, depth = depthTexture, gather = gather, gather2 = gather2, background = bg, foreground = fg,
                    background2 = bg2, foreground2 = fg2, scatterFg = scatterFg, scatterBg = scatterBg, hole = hole, occlusion = occlusion, occlusionTexture = occlusion, target = target,
                    width = width, height = height, gatherWidth = gw, gatherHeight = gh, tileWidth = tw, tileHeight = th,
                    maxSprites = sprites, lens = lens.LensVector, lens2 = lens.FocusVector,
                }));
                result = Read(target);
                if (watch.Problem != null) throw new InvalidOperationException("a draw ran without its buffer: " + watch.Problem);
                var counts = new uint[2];
                view.scatterCount.GetData(counts);
                scatterSprites = (int)(counts[0] + counts[1]);
            }

            readonly System.Collections.Generic.List<PostView> _views = new System.Collections.Generic.List<PostView>();

            T Add<T>(T o) where T : UnityEngine.Object { _objects.Add(o); return o; }
            GraphicsBuffer Buffer(GraphicsBuffer b) { _buffers.Add(b); return b; }

            public void Dispose()
            {
                foreach (var o in _objects) UnityEngine.Object.DestroyImmediate(o);
                foreach (var b in _buffers) b.Release();
                foreach (var v in _views) v.Dispose();
            }
        }

        delegate void SettingsTweak(ref AgesPostSettings settings);

        const float FieldOfView = 1.5707963f; // as Constants() sets it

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

        // ---- scattered bokeh and lens shaping --------------------------------

        // A bright block on black at one depth, so the sprite is one aperture image.
        sealed class BokehScene : IDisposable
        {
            public const int W = 640, H = 384;
            public readonly DofRun run;
            public readonly float centerX, centerY, total;

            public BokehScene(int x, int y, SettingsTweak tweak)
            {
                run = new DofRun(W, H, (px, py) => px >= x && px < x + 2 && py >= y && py < y + 2 ? new Color(800f, 800f, 800f, 1f) : Color.black,
                                 (px, py) => 60f, 0.04f, 1f, tweak);
                double sum = 0, sx = 0, sy = 0;
                for (int j = 0; j < H; j++)
                    for (int i = 0; i < W; i++)
                    {
                        float v = run.result[j * W + i].r;
                        sum += v; sx += v * i; sy += v * j;
                    }
                total = (float)sum;
                centerX = sum > 0 ? (float)(sx / sum) : 0f;
                centerY = sum > 0 ? (float)(sy / sum) : 0f;
            }

            public float Peak { get { float m = 0; foreach (var p in run.result) m = Mathf.Max(m, p.r); return m; } }

            /// <summary>Distance from the centre to the edge along an angle, where the value falls below half the peak.</summary>
            public float Extent(float degrees, float threshold)
            {
                float a = degrees * Mathf.Deg2Rad, dx = Mathf.Cos(a), dy = Mathf.Sin(a);
                float last = 0f;
                for (float t = 0f; t < 120f; t += 0.25f)
                {
                    int px = Mathf.RoundToInt(centerX + dx * t), py = Mathf.RoundToInt(centerY + dy * t);
                    if (px < 0 || py < 0 || px >= W || py >= H) break;
                    if (run.result[py * W + px].r >= threshold) last = t;
                    else if (t - last > 2f) break;
                }
                return last;
            }

            public int Area(float threshold)
            {
                int n = 0;
                if (Peak <= 0f) return 0;
                foreach (var p in run.result) if (p.r >= threshold) n++;
                return n;
            }

            public void Dispose() => run.Dispose();
        }

        static string Shaped(SettingsTweak tweak, int x, Func<BokehScene, string> test)
        {
            using (var scene = new BokehScene(x, 192, tweak))
            {
                var bad = NotFinite(scene.run.result);
                return bad ?? test(scene);
            }
        }

        /// <summary>A bright, widely blurred point becomes one sprite that keeps its light.</summary>
        public static string DepthOfFieldScatterSprite()
        {
            return Shaped(null, 320, scene =>
            {
                if (scene.run.scatterSprites == 0) return $"no sprite was drawn for a bright point of a wide blur (blur radius {scene.run.maxCoc:0.0} px, sprite budget {scene.run.maxSprites})";
                float input = 4f * 800f;
                if (scene.total < 0.6f * input || scene.total > 1.4f * input)
                    return $"the sprite carries {scene.total:0} of {input:0} units of light";
                if (scene.Peak > 100f) return $"the light was not spread: peak {scene.Peak:0}";
                if (scene.Area(0.2f * scene.Peak) < 60) return $"the sprite covers only {scene.Area(0.2f * scene.Peak)} pixels";
                return null;
            });
        }

        /// <summary>Blades give a polygon that is wider at the corners; a wide-open lens gives a disc.</summary>
        public static string DepthOfFieldBokehShape()
        {
            Func<BokehScene, float> roundness = scene =>
            {
                float t = 0.5f * scene.Peak, min = float.MaxValue, max = 0f;
                for (float a = 0f; a < 360f; a += 4f)
                {
                    float e = scene.Extent(a, t);
                    min = Mathf.Min(min, e); max = Mathf.Max(max, e);
                }
                return min > 0f ? max / min : 99f;
            };
            string error = Shaped((ref AgesPostSettings s) => { s.depth_of_field.blade_count = 6; s.depth_of_field.min_fstop = 0f; s.depth_of_field.fstop = 2f; }, 320, scene =>
            {
                float r = roundness(scene);
                return r > 1.08f ? null : $"six blades gave a round bokeh: widest over narrowest {r:0.000}";
            });
            if (error != null) return error;
            return Shaped((ref AgesPostSettings s) => { s.depth_of_field.blade_count = 6; s.depth_of_field.min_fstop = 4f; s.depth_of_field.fstop = 2f; }, 320, scene =>
            {
                float r = roundness(scene);
                return r < 1.07f ? null : $"a wide open lens gave a polygon: widest over narrowest {r:0.000}";
            });
        }

        /// <summary>Anamorphic squeeze makes the bokeh narrower than it is tall.</summary>
        public static string DepthOfFieldSqueeze()
        {
            return Shaped((ref AgesPostSettings s) => s.depth_of_field.squeeze_factor = 2f, 320, scene =>
            {
                float t = 0.5f * scene.Peak;
                float width = scene.Extent(0f, t) + scene.Extent(180f, t), height = scene.Extent(90f, t) + scene.Extent(270f, t);
                float ratio = width / Mathf.Max(height, 1f);
                return ratio > 0.35f && ratio < 0.7f ? null : $"squeeze 2 gave a bokeh {width:0} wide and {height:0} tall (ratio {ratio:0.00}, expected near 0.5)";
            });
        }

        /// <summary>Swirl shapes the bokeh away from the centre of the image, one way or the other with the sign.</summary>
        public static string DepthOfFieldSwirl()
        {
            Func<BokehScene, float> radialOverTangential = scene =>
            {
                float t = 0.5f * scene.Peak;
                return (scene.Extent(0f, t) + scene.Extent(180f, t)) / Mathf.Max(scene.Extent(90f, t) + scene.Extent(270f, t), 1f);
            };
            string none = Shaped(null, 560, scene =>
            {
                float r = radialOverTangential(scene);
                return r > 0.9f && r < 1.1f ? null : $"without swirl the off-center bokeh is not round: {r:0.00}";
            });
            if (none != null) return none;
            string positive = Shaped((ref AgesPostSettings s) => { s.depth_of_field.petzval_bokeh = 6f; s.depth_of_field.petzval_falloff = 1f; }, 560, scene =>
            {
                float r = radialOverTangential(scene);
                return r < 0.85f ? null : $"swirl +6 did not narrow the bokeh across the image: radial over tangential {r:0.00}";
            });
            if (positive != null) return positive;
            return Shaped((ref AgesPostSettings s) => { s.depth_of_field.petzval_bokeh = -6f; s.depth_of_field.petzval_falloff = 1f; }, 560, scene =>
            {
                float r = radialOverTangential(scene);
                return r > 1.15f ? null : $"swirl -6 did not narrow the bokeh along the image: radial over tangential {r:0.00}";
            });
        }

        /// <summary>The lens barrel cuts the bokeh of off-center lights (cat's eye) and leaves the centre alone.</summary>
        public static string DepthOfFieldBarrel()
        {
            SettingsTweak barrel = (ref AgesPostSettings s) => { s.depth_of_field.barrel_radius = 10f; s.depth_of_field.barrel_length = 20f; };
            int plainOff, plainCenter, cutOff, cutCenter;
            using (var scene = new BokehScene(560, 192, null)) { plainOff = scene.Area(0.2f * scene.Peak); }
            using (var scene = new BokehScene(320, 192, null)) { plainCenter = scene.Area(0.2f * scene.Peak); }
            using (var scene = new BokehScene(560, 192, barrel)) { cutOff = scene.Area(0.2f * scene.Peak); }
            using (var scene = new BokehScene(320, 192, barrel)) { cutCenter = scene.Area(0.2f * scene.Peak); }
            if (plainOff < 60) return $"the plain off-center bokeh covers only {plainOff} pixels";
            if (cutOff > 0.92f * plainOff) return $"the barrel did not cut the off-center bokeh: {cutOff} of {plainOff} pixels";
            if (cutCenter < 0.9f * plainCenter) return $"the barrel cut the center bokeh: {cutCenter} of {plainCenter} pixels";
            return null;
        }

        /// <summary>A sprite of a far light does not shine over a sharp object in front of it.</summary>
        public static string DepthOfFieldScatterOcclusion()
        {
            const int w = 640, h = 384;
            // Left half: a sharp grey wall at the focus. Right half: far away, with a bright point near the seam.
            using (var run = new DofRun(w, h,
                       (x, y) => x >= 322 && x < 324 && y >= 191 && y < 193 ? new Color(800f, 800f, 800f, 1f) : new Color(0.5f, 0.5f, 0.5f, 1f),
                       (x, y) => x < 320 ? 0.04f : 60f, 0.04f, 1f))
            {
                var bad = NotFinite(run.result);
                if (bad != null) return bad;
                if (run.scatterSprites == 0) return "no sprite was drawn for the bright point";
                double sum = 0; int n = 0;
                for (int y = 176; y < 208; y++)
                    for (int x = 306; x < 316; x++) { sum += run.result[y * w + x].r; n++; }
                float wall = (float)(sum / n);
                // Without occlusion the sprite adds several units of light over the wall.
                return wall < 0.65f ? null : $"the sprite shines over the sharp wall in front of it: wall brightness {wall:0.00} (expected 0.5)";
            }
        }

        /// <summary>The soft edge of a blurred foreground shows the background behind it, not a dark rim.</summary>
        public static string DepthOfFieldForegroundHoleFilling()
        {
            const int w = 640, h = 384;
            Func<int, int, bool> near = (x, y) => x >= 200 && x < 440 && y >= 80 && y < 304;
            using (var run = new DofRun(w, h, (x, y) => near(x, y) ? Color.black : Color.white, (x, y) => near(x, y) ? 0.02f : 60f, 0.04f, 1f))
            {
                var bad = NotFinite(run.result);
                if (bad != null) return bad;
                float dark = 1f;
                for (int x = 196; x < 212; x++)
                {
                    double sum = 0;
                    for (int y = 180; y < 204; y++) sum += run.result[y * w + x].r;
                    dark = Mathf.Min(dark, (float)(sum / 24));
                }
                float edge = 0f;
                for (int y = 180; y < 204; y++) edge += run.result[y * w + 200].r / 24f;
                // Halfway across the soft edge the picture is about half way between black and white.
                return edge > 0.3f ? null : $"the foreground edge is dark: {edge:0.00} at the edge pixel (darkest column {dark:0.00})";
            }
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

        // ---- exposure start ---------------------------------------------------

        /// <summary>
        /// One run of the exposure kernels over a still image, from an empty exposure buffer, as for a camera's first frames
        /// after a scene load. Returns the centre pixel's luminance of each frame. A frame in `cutFrames` is built with the camera-cut flag, which jumps to the target; the others continue the history.
        /// </summary>
        static float[] ExposureFrames(float sceneLuminance, int frames, System.Collections.Generic.HashSet<int> cutFrames, float[] carried)
        {
            const int w = 64, h = 64;
            var settings = PostSystem.Defaults;
            settings.features = AgesPostH.AGES_POST_FEATURE_EXPOSURE;
            settings.exposure.method = AgesPostH.AGES_POST_EXPOSURE_HISTOGRAM;
            var steady = Constants(w, h, settings, out _, false, true);
            var cut = Constants(w, h, settings, out _, true, true);
            var cs = Load("AgesPostExposure.compute");
            var source = Image(w, h, (x, y) => { float v = sceneLuminance * (0.8f + 0.4f * ((x / 8 + y / 8) % 2)); return new Color(v, v, v, 1f); });
            var target = Target(w, h);
            var steadyBuffer = UploadConstants(steady);
            var cutBuffer = UploadConstants(cut);
            var histogram = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)AgesPostH.AGES_POST_HISTOGRAM_BUCKETS, sizeof(uint));
            var exposure = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 4, sizeof(float));
            var grid = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, sizeof(uint));
            var blurred = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, sizeof(float));
            var result = new float[frames];
            try
            {
                exposure.SetData(carried ?? new float[4]);
                for (int f = 0; f < frames; f++)
                {
                    var constantBuffer = cutFrames != null && cutFrames.Contains(f) ? cutBuffer : steadyBuffer;
                    Execute(cmd =>
                    {
                        cmd.SetComputeConstantBufferParam(cs, "AgesPostConstants", constantBuffer, 0, sizeof(AgesPostGpuConstants));
                        int clear = cs.FindKernel("ClearHistogram");
                        cmd.SetComputeBufferParam(cs, clear, "_AgesPostHistogram", histogram);
                        cmd.DispatchCompute(cs, clear, 1, 1, 1);
                        int hist = cs.FindKernel("Histogram");
                        cmd.SetComputeTextureParam(cs, hist, "_AgesPostSource", source);
                        cmd.SetComputeBufferParam(cs, hist, "_AgesPostHistogram", histogram);
                        cmd.DispatchCompute(cs, hist, (w + 15) / 16, (h + 15) / 16, 1);
                        int adapt = cs.FindKernel("Adapt");
                        cmd.SetComputeBufferParam(cs, adapt, "_AgesPostHistogram", histogram);
                        cmd.SetComputeBufferParam(cs, adapt, "_AgesPostExposure", exposure);
                        cmd.DispatchCompute(cs, adapt, 1, 1, 1);
                        int apply = cs.FindKernel("Apply");
                        cmd.SetComputeTextureParam(cs, apply, "_AgesPostSource", source);
                        cmd.SetComputeTextureParam(cs, apply, "_AgesPostOutput", target);
                        cmd.SetComputeBufferParam(cs, apply, "_AgesPostExposure", exposure);
                        cmd.SetComputeBufferParam(cs, apply, "_AgesPostGrid", grid);
                        cmd.SetComputeBufferParam(cs, apply, "_AgesPostBlurred", blurred);
                        cmd.DispatchCompute(cs, apply, (w + 7) / 8, (h + 7) / 8, 1);
                    });
                    var px = Read(target);
                    var c = px[(h / 2) * w + w / 2];
                    result[f] = (c.r + c.g + c.b) / 3f;
                }
                if (carried != null) exposure.GetData(carried);
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(source);
                UnityEngine.Object.DestroyImmediate(target);
                steadyBuffer.Release(); cutBuffer.Release(); histogram.Release(); exposure.Release(); grid.Release(); blurred.Release();
            }
            return result;
        }

        /// <summary>The first frame after a scene load must not flash: it matches the settled frame, in bright and dark scenes.</summary>
        public static string ExposureFirstFrameMatchesSettled()
        {
            foreach (float luminance in new[] { 40f, 0.02f })
            {
                var frames = ExposureFrames(luminance, 10, new System.Collections.Generic.HashSet<int> { 0 }, null);
                for (int f = 0; f < frames.Length; f++)
                    if (float.IsNaN(frames[f]) || float.IsInfinity(frames[f])) return $"frame {f} is not finite";
                float settled = frames[9];
                if (settled <= 0f) return $"the settled frame is {settled} for a scene of {luminance}";
                for (int f = 0; f < 10; f++)
                    if (Mathf.Abs(frames[f] - settled) > 0.02f * settled)
                        return $"scene {luminance}: frame {f} is {frames[f]}, the settled frame is {settled}";
            }
            return null;
        }

        /// <summary>A camera cut (camera enable, scene change, Play mode change) jumps an adapted exposure straight to the new scene's target.</summary>
        public static string ExposureSnapJumpsToTarget()
        {
            var reference = ExposureFrames(0.02f, 1, new System.Collections.Generic.HashSet<int> { 0 }, null)[0];
            var carried = new float[4];
            ExposureFrames(40f, 3, new System.Collections.Generic.HashSet<int> { 0 }, carried); // adapted to a bright scene
            var slow = ExposureFrames(0.02f, 1, null, (float[])carried.Clone())[0];
            var cutFrame = ExposureFrames(0.02f, 1, new System.Collections.Generic.HashSet<int> { 0 }, (float[])carried.Clone())[0];
            if (Mathf.Abs(cutFrame - reference) > 0.02f * reference) return $"the cut frame is {cutFrame}, the target is {reference}";
            if (Mathf.Abs(slow - reference) <= 0.02f * reference) return "without a cut the exposure should still be adapting";
            return null;
        }
    }
}
