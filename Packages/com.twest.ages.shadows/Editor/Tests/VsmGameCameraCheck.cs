// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The Game camera gets virtual shadow maps too. Renders the scene's Main Camera
// (a Game-type camera, as the URP blank template creates it) with the sun's
// shadows off and with virtual shadow maps and compares the pictures.
//   -executeMethod Ages.Shadows.Editor.Tests.VsmGameCameraCheck.RunProject
// runs against the project's own URP assets (a temp copy of the URP blank template);
// Execute(report) runs against a throwaway pipeline.
using System;
using System.IO;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.SceneManagement;

namespace Ages.Shadows.Editor.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VsmGameCameraCheck
    {
        const int Width = 640, Height = 360, Frames = 8;

        public static void RunProject()
        {
            var report = new AgesReport();
            try { ExecuteWith(report, null); }
            catch (Exception e) { report.Check("game camera check ran", false, e.ToString()); }
            if (Application.isBatchMode) EditorApplication.Exit(report.Failures == 0 ? 0 : 1);
        }

        public static void RunThrowaway()
        {
            var report = new AgesReport();
            try { Execute(report); }
            catch (Exception e) { report.Check("game camera check ran", false, e.ToString()); }
            if (Application.isBatchMode) EditorApplication.Exit(report.Failures == 0 ? 0 : 1);
        }

        /// <summary>Runs against a throwaway pipeline (no project assets are changed).</summary>
        public static void Execute(AgesReport report)
        {
            // Forward+ is the template's PC renderer; Deferred is what many projects switch to.
            foreach (var mode in new[] { RenderingMode.ForwardPlus, RenderingMode.Deferred })
            {
                using var pipeline = new AgesTestPipeline(mode);
                ExecuteWith(report, pipeline, mode.ToString().ToLowerInvariant() + ": ");
            }
            using (new AgesTestPipeline(RenderingMode.ForwardPlus))
                VirtualGeometryCaster(report);
            foreach (var mode in new[] { RenderingMode.ForwardPlus, RenderingMode.Deferred, RenderingMode.Forward })
                using (var pipeline = new AgesTestPipeline(mode))
                {
                    // VG draws through its own renderer feature (in a project, VG's setup adds it).
                    var vg = ScriptableObject.CreateInstance<VirtualGeometry.VirtualGeometryRendererFeature>();
                    vg.name = "Virtual Geometry";
                    vg.hideFlags = HideFlags.DontSave;
                    vg.castShadows = false; // virtual shadow maps draw VG casters
                    pipeline.Renderer.rendererFeatures.Add(vg);
                    pipeline.Renderer.SetDirty();
                    try { VirtualGeometryReceiver(report, mode.ToString().ToLowerInvariant() + ": "); }
                    finally
                    {
                        pipeline.Renderer.rendererFeatures.Remove(vg);
                        pipeline.Renderer.SetDirty();
                        UnityEngine.Object.DestroyImmediate(vg);
                    }
                }
            using (new AgesTestPipeline(RenderingMode.ForwardPlus))
                SunReach(report);
        }

        /// <summary>
        /// A virtual-geometry ground is lit by the sun and darkened by the virtual shadow of a mesh box, in the picture
        /// itself. VG resolves in a full-screen pass, which once lost the sun outside Forward+ and read the screen shadow
        /// at the wrong place.
        /// </summary>
        static void VirtualGeometryReceiver(AgesReport report, string label)
        {
            if (!AgesGraphics.GpuFeaturesSupported) return;
            var oldFactory = AgesShadowWorld.BackendFactory;
            AgesShadowWorld.BackendFactory = null;
            AgesShadowWorld.Shutdown();
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { name = "AgesVgReceiverCheck" };
            int handle = -1;
            VirtualGeometry.VGMeshAsset asset = null;
            try
            {
                RenderSettings.ambientMode = AmbientMode.Flat;
                RenderSettings.ambientLight = new Color(0.05f, 0.05f, 0.05f);
                var camera = new GameObject("Main Camera", typeof(Camera), typeof(UniversalAdditionalCameraData)) { tag = "MainCamera" }.GetComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.transform.SetPositionAndRotation(new Vector3(0, 12, 0), Quaternion.Euler(90, 0, 0));
                var sun = new GameObject("Sun", typeof(Light)).GetComponent<Light>();
                sun.type = LightType.Directional;
                sun.shadows = LightShadows.Soft;
                sun.transform.rotation = Quaternion.LookRotation(new Vector3(-1, -1.5f, 0).normalized, Vector3.up);
                var lit = new Material(Shader.Find("Universal Render Pipeline/Lit")) { hideFlags = HideFlags.DontSave, color = new Color(0.5f, 0.5f, 0.5f) };
                var box = GameObject.CreatePrimitive(PrimitiveType.Cube);
                box.GetComponent<Renderer>().sharedMaterial = lit;
                box.transform.SetPositionAndRotation(new Vector3(0, 1.5f, 0), Quaternion.identity);
                box.transform.localScale = new Vector3(1, 3, 1);
                AgesShadowsSetup.SetUpScene();
                asset = QuadAsset();
                handle = VirtualGeometry.VGScene.AddInstance(asset, Matrix4x4.TRS(Vector3.zero, Quaternion.identity, new Vector3(12, 1, 12)));

                // The ground left of the box (where its shadow falls, the sun is to +x) and right of it.
                float Luma(Texture2D tex, float u, float v)
                {
                    var c = tex.GetPixelBilinear(u, v);
                    return c.r + c.g + c.b;
                }
                Render(camera, target, 4);
                var shadowed = Render(camera, target, 6);
                AgesShadowStatus.TryGet(camera, out var status);
                sun.shadows = LightShadows.None;
                var unshadowed = Render(camera, target, 4);
                float intensity = sun.intensity;
                sun.intensity = 0;
                var dark = Render(camera, target, 4);
                sun.intensity = intensity;
                sun.shadows = LightShadows.Soft;
                // Viewport: +x is right. The shadow lies at x 0.5..2.5 m left of the box (u < 0.5); x +3 m is in the sun.
                float shadowU = 0.5f - 1.5f / (2f * 12f * Mathf.Tan(camera.fieldOfView * 0.5f * Mathf.Deg2Rad) * camera.aspect);
                float sunU = 0.5f + 3f / (2f * 12f * Mathf.Tan(camera.fieldOfView * 0.5f * Mathf.Deg2Rad) * camera.aspect);
                float sunlit = Luma(unshadowed, sunU, 0.5f), unlit = Luma(dark, sunU, 0.5f);
                Save(shadowed, Slug(label) + "-vg-receiver");
                report.Check(label + "virtual geometry ground is lit by the sun", sunlit > unlit * 1.5f + 0.05f,
                    $"ground luma with sun {sunlit:F3}, without {unlit:F3}");
                float inShadow = Luma(shadowed, shadowU, 0.5f), outside = Luma(shadowed, sunU, 0.5f), noShadow = Luma(unshadowed, shadowU, 0.5f);
                report.Check(label + "virtual geometry ground receives the virtual shadow", status.State == AgesShadowCameraState.Applied && inShadow < noShadow * 0.7f && outside > inShadow * 1.4f,
                    $"{status.State} {status.Reason}; shadow spot {inShadow:F3} (without shadows {noShadow:F3}), sunlit spot {outside:F3}");
                foreach (var t in new[] { shadowed, unshadowed, dark }) UnityEngine.Object.DestroyImmediate(t);
            }
            finally
            {
                if (handle >= 0) VirtualGeometry.VGScene.RemoveInstance(handle);
                if (asset != null) UnityEngine.Object.DestroyImmediate(asset);
                UnityEngine.Object.DestroyImmediate(target);
                AgesShadowWorld.Shutdown();
                AgesShadowWorld.BackendFactory = oldFactory;
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            }
        }

        // A unit quad in XZ facing up, one cluster.
        static VirtualGeometry.VGMeshAsset QuadAsset()
        {
            var asset = ScriptableObject.CreateInstance<VirtualGeometry.VGMeshAsset>();
            asset.name = "AgesVsmCheckQuad";
            var positions = new[] { new Vector3(-0.5f, 0, -0.5f), new Vector3(0.5f, 0, -0.5f), new Vector3(0.5f, 0, 0.5f), new Vector3(-0.5f, 0, 0.5f) };
            asset.vertices = Array.ConvertAll(positions, v => new VirtualGeometry.VGVertex
                { position = v, normalOct = VirtualGeometry.VGPacking.EncodeOctNormal(Vector3.up) });
            asset.triangles = new[] { VirtualGeometry.VGPacking.PackTriangle(0, 2, 1), VirtualGeometry.VGPacking.PackTriangle(0, 3, 2) };
            asset.bounds = new Bounds(Vector3.zero, new Vector3(1, 0.01f, 1));
            var sphere = new Vector4(0, 0, 0, 0.75f);
            asset.clusters = new[]
            {
                new VirtualGeometry.VGCluster
                {
                    boundsCenter = Vector3.zero, boundsExtents = new Vector3(0.5f, 0.005f, 0.5f), lodSphere = sphere, parentLodSphere = sphere,
                    parentLodError = VirtualGeometry.VGConstants.InfiniteError,
                    counts = VirtualGeometry.VGCluster.PackCounts(positions.Length, asset.triangles.Length),
                    groupIndex = VirtualGeometry.VGConstants.InvalidIndex,
                }
            };
            asset.lodLevelCount = 1;
            return asset;
        }

        /// <summary>
        /// A sun whose cookie (where the AGES Sky puts its cloud shadow) is black over the camera casts shadows nobody can see:
        /// the camera status says Hidden with the reason, and the validator says it too. A white cookie and no cookie are fine.
        /// </summary>
        static void SunReach(AgesReport report)
        {
            if (!AgesGraphics.GpuFeaturesSupported || !SystemInfo.supportsAsyncGPUReadback) return;
            var scene = OpenScene(out var camera, out var sun);
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { name = "AgesSunReachCheck" };
            var black = new Texture2D(8, 8, TextureFormat.R8, false) { name = "Black Cookie", wrapMode = TextureWrapMode.Repeat };
            var white = new Texture2D(8, 8, TextureFormat.R8, false) { name = "White Cookie", wrapMode = TextureWrapMode.Repeat };
            try
            {
                var px = new Color32[64];
                black.SetPixels32(px);
                black.Apply();
                for (int i = 0; i < px.Length; i++) px[i] = new Color32(255, 255, 255, 255);
                white.SetPixels32(px);
                white.Apply();
                sun.shadows = LightShadows.Soft;
                AgesShadowsSetup.SetUpScene();
                var data = sun.GetUniversalAdditionalLightData();
                data.lightCookieSize = new Vector2(1000, 1000);

                sun.cookie = null;
                report.Check("sun reach: no cookie lets the whole sun through", AgesShadowSunReach.Reach(sun, camera.transform.position, true) == 1f &&
                    AgesShadowSunReach.WhyHidden(sun, camera, true) == null);
                sun.cookie = white;
                float through = AgesShadowSunReach.CookieAt(sun, camera.transform.position, true);
                report.Check("sun reach: a white cookie lets the sun through", through > 0.95f && AgesShadowSunReach.WhyHidden(sun, camera, true) == null, $"{through:F2}");
                sun.cookie = black;
                float blocked = AgesShadowSunReach.CookieAt(sun, camera.transform.position, true);
                string why = AgesShadowSunReach.WhyHidden(sun, camera, true);
                report.Check("sun reach: a black cookie over the camera blocks the sun", blocked < 0.05f && why != null && (why.Contains("cookie") || why.Contains("cloud shadow")), $"{blocked:F2}: {why}");
                Render(camera, target, 3);
                AgesShadowStatus.TryGet(camera, out var status);
                report.Check("sun reach: the camera status says the shadows are hidden and why", status.State == AgesShadowCameraState.Hidden && status.Reason.Contains("% of"),
                    $"{status.State} {status.Reason}");
                var issues = AgesShadowsSetup.VisibilityIssues(sun, new[] { camera }, true);
                report.Check("sun reach: the validator explains it", issues.Count == 1 && issues[0].Message.Contains("no sun shadows can be seen"),
                    string.Join(" | ", issues.ConvertAll(i => i.Message)));
                sun.cookie = null;
                float intensity = sun.intensity;
                sun.intensity = 0;
                why = AgesShadowSunReach.WhyHidden(sun, camera, true);
                report.Check("sun reach: a sun with intensity 0 is reported", why != null && why.Contains("intensity 0"), why ?? "null");
                sun.intensity = intensity;
            }
            finally
            {
                sun.cookie = null;
                UnityEngine.Object.DestroyImmediate(black);
                UnityEngine.Object.DestroyImmediate(white);
                UnityEngine.Object.DestroyImmediate(target);
                AgesShadowSunReach.Clear();
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            }
        }

        /// <summary>One cube that exists only as a virtual geometry instance (no MeshRenderer) casts onto a plane.</summary>
        static void VirtualGeometryCaster(AgesReport report)
        {
            if (!AgesGraphics.GpuFeaturesSupported) return;
            var oldFactory = AgesShadowWorld.BackendFactory;
            AgesShadowWorld.BackendFactory = null; // the loaded assemblies' backends, as in a project
            AgesShadowWorld.Shutdown();
            var scene = OpenScene(out var camera, out var sun, withWall: false);
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { name = "AgesVgCasterCheck" };
            int handle = -1;
            VirtualGeometry.VGMeshAsset asset = null;
            try
            {
                sun.shadows = LightShadows.Soft;
                AgesShadowsSetup.SetUpScene();
                float none = MaskDark(camera, target, 3);
                report.Check("virtual geometry caster: no shadow before the instance exists", none < 0.001f, $"{none * 100f:F2}% of the mask is shadow");

                var cube = Resources.GetBuiltinResource<Mesh>("Cube.fbx");
                asset = ClusterAsset(cube);
                var at = Matrix4x4.TRS(new Vector3(0, 1.5f, 3), Quaternion.identity, new Vector3(3, 3, 0.5f));
                handle = VirtualGeometry.VGScene.AddInstance(asset, at);
                float dark = MaskDark(camera, target, 6, "vg-caster-mask");
                AgesShadowStatus.TryGet(camera, out var status);
                report.Check("virtual geometry caster: a VG-only object shadows the plane", dark > 0.005f && status.State == AgesShadowCameraState.Applied,
                    $"{dark * 100f:F2}% of the mask is shadow; {status.State} {status.Reason}");
                VirtualGeometry.VGScene.RemoveInstance(handle);
                handle = -1;
                float gone = MaskDark(camera, target, 6);
                report.Check("virtual geometry caster: the shadow goes when the instance is removed", gone < dark * 0.25f, $"{gone * 100f:F2}% left");
            }
            finally
            {
                if (handle >= 0) VirtualGeometry.VGScene.RemoveInstance(handle);
                if (asset != null) UnityEngine.Object.DestroyImmediate(asset);
                UnityEngine.Object.DestroyImmediate(target);
                AgesShadowWorld.Shutdown();
                AgesShadowWorld.BackendFactory = oldFactory;
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            }
        }

        // One cluster covering the whole mesh: all VG needs to draw it and to cast its shadow.
        static VirtualGeometry.VGMeshAsset ClusterAsset(Mesh mesh)
        {
            var asset = ScriptableObject.CreateInstance<VirtualGeometry.VGMeshAsset>();
            asset.name = "AgesVsmCheckCube";
            var positions = mesh.vertices;
            var indices = mesh.triangles;
            asset.vertices = Array.ConvertAll(positions, v => new VirtualGeometry.VGVertex
                { position = v, normalOct = VirtualGeometry.VGPacking.EncodeOctNormal(Vector3.up) });
            asset.triangles = new uint[indices.Length / 3];
            for (int t = 0; t < asset.triangles.Length; t++)
                asset.triangles[t] = VirtualGeometry.VGPacking.PackTriangle(indices[t * 3], indices[t * 3 + 1], indices[t * 3 + 2]);
            asset.bounds = mesh.bounds;
            var sphere = new Vector4(0, 0, 0, mesh.bounds.extents.magnitude);
            asset.clusters = new[]
            {
                new VirtualGeometry.VGCluster
                {
                    boundsExtents = mesh.bounds.extents, lodSphere = sphere, parentLodSphere = sphere,
                    parentLodError = VirtualGeometry.VGConstants.InfiniteError,
                    counts = VirtualGeometry.VGCluster.PackCounts(positions.Length, asset.triangles.Length),
                    groupIndex = VirtualGeometry.VGConstants.InvalidIndex,
                }
            };
            asset.lodLevelCount = 1;
            return asset;
        }

        static void ExecuteWith(AgesReport report, AgesTestPipeline throwaway, string label = "")
        {
            if (!AgesGraphics.GpuFeaturesSupported)
            {
                report.Skip("game camera", "no GPU features on this device");
                return;
            }
            if (throwaway != null)
            {
                ExecuteMode(report, throwaway, label);
                return;
            }
            // The project's own assets: every quality level, since the Game view renders with the current one.
            int original = QualitySettings.GetQualityLevel();
            try
            {
                for (int i = 0; i < QualitySettings.count; i++)
                {
                    QualitySettings.SetQualityLevel(i, false);
                    if (!(AgesShadowsSetup.ActivePipeline != null)) continue;
                    var renderer = AgesShadowsSetup.ActiveRenderer() as UniversalRendererData;
                    string mode = renderer != null ? renderer.renderingMode.ToString() : "renderer";
                    ExecuteMode(report, null, $"{QualitySettings.names[i]} ({mode}): ".ToLowerInvariant());
                }
            }
            finally { QualitySettings.SetQualityLevel(original, false); }
        }

        /// <summary>The share of mask pixels (the debug view of the projected sun shadow) that are shadowed.</summary>
        static float MaskDark(Camera cam, RenderTexture target, int frames, string save = null)
        {
            AgesShadowsRendererFeature.DebugViewOverride = AgesShadowDebugView.ShadowMask;
            try
            {
                var mask = Render(cam, target, frames);
                var px = mask.GetPixels32();
                int dark = 0;
                foreach (var c in px) if (c.r + c.g + c.b < 150) dark++;
                if (save != null) Save(mask, save);
                UnityEngine.Object.DestroyImmediate(mask);
                return dark / (float)px.Length;
            }
            finally { AgesShadowsRendererFeature.DebugViewOverride = null; }
        }

        static void SceneViewShot(AgesReport report, string label, Light sun, RenderTexture target)
        {
            SceneView view;
            try { view = EditorWindow.GetWindow<SceneView>(); }
            catch (Exception e) { report.Skip(label + "scene view", e.Message); return; }
            if (view == null || view.camera == null) { report.Skip(label + "scene view", "no Scene view in this run"); return; }
            var main = Camera.main;
            var cam = view.camera;
            cam.transform.SetPositionAndRotation(main.transform.position, main.transform.rotation);
            cam.fieldOfView = main.fieldOfView;
            sun.shadows = LightShadows.Soft;
            float dark = MaskDark(cam, target, 4, Slug(label) + "-scene-view-mask");
            AgesShadowStatus.TryGet(cam, out var status);
            report.Check(label + "scene view is shadowed by virtual shadow maps", status.State == AgesShadowCameraState.Applied && dark > 0.005f,
                $"{status.State} {status.Reason}; {dark * 100f:F2}% of the mask is shadow");
            view.Close();
        }

        /// <summary>
        /// "Use VG for this scene" while the editor runs: every object that has a virtual geometry renderer swaps its
        /// ordinary renderer for it. Shadows have to survive the switch in both directions.
        /// </summary>
        static void HotConversion(AgesReport report, string label, Camera camera, RenderTexture target)
        {
            var vgs = UnityEngine.Object.FindObjectsByType<VirtualGeometry.VirtualGeometryRenderer>();
            if (vgs.Length == 0) return;
            foreach (var v in vgs)
            {
                v.enabled = false;
                if (v.fallbackRenderer != null) v.fallbackRenderer.enabled = true;
            }
            float before = MaskDark(camera, target, 4);
            foreach (var v in vgs)
            {
                v.enabled = true;
                if (v.fallbackRenderer != null) v.fallbackRenderer.enabled = false;
            }
            float after = MaskDark(camera, target, 6, Slug(label) + "-vg-converted-mask");
            report.Check(label + "virtual geometry objects cast after the scene is converted", after > 0.005f && after > before * 0.5f,
                $"{vgs.Length} VG renderers; ordinary renderers {before * 100f:F2}%, converted {after * 100f:F2}% of the mask is shadow");
        }

        static void ExecuteMode(AgesReport report, AgesTestPipeline throwaway, string label)
        {
            var scene = OpenScene(out var camera, out var sun);
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { name = "AgesGameCameraCheck" };
            try
            {
                report.Check(label + "main camera is a Game camera", camera.cameraType == CameraType.Game, camera.cameraType.ToString());

                // A second camera, like the Scene view next to the Game view: both render every frame.
                var second = new GameObject("Second Camera", typeof(Camera), typeof(UniversalAdditionalCameraData)).GetComponent<Camera>();
                second.transform.SetPositionAndRotation(KeepScene ? camera.transform.position + camera.transform.right * 1.5f : new Vector3(6, 5, 11),
                                                        KeepScene ? camera.transform.rotation : Quaternion.Euler(25, 210, 0));

                // 1. no shadows at all
                sun.shadows = LightShadows.None;
                var lit = Render(camera, target, 2);
                var lit2 = Render(second, target, 2);

                // URP's own shadows, as the reference for what the scene can show
                sun.shadows = LightShadows.Soft;
                var featuresOff = new System.Collections.Generic.List<ScriptableRendererFeature>();
                foreach (var r in AgesShadowsSetup.AllRenderers())
                {
                    var f = AgesShadowsSetup.FindFeature(r);
                    if (f != null && f.isActive) { f.SetActive(false); featuresOff.Add(f); }
                }
                var urp = Render(camera, target, 2);
                foreach (var f in featuresOff) f.SetActive(true);
                float reference = DarkerFraction(lit, urp);
                Save(urp, Slug(label) + "-urp");
                UnityEngine.Object.DestroyImmediate(urp);
                if (reference <= 0.01f && throwaway != null)
                {
                    // A throwaway pipeline made in memory can lack shader variants (deferred); the project run checks it for real.
                    report.Skip(label + "game camera", "URP's own shadows do not render with the throwaway pipeline");
                    UnityEngine.Object.DestroyImmediate(second.gameObject);
                    UnityEngine.Object.DestroyImmediate(lit);
                    UnityEngine.Object.DestroyImmediate(lit2);
                    return;
                }
                report.Check(label + "reference: URP shadows show in this setup", reference > 0.01f, $"{reference * 100f:F2}% darker");

                // 2. the setup a user gets from one click, then virtual shadow maps
                var summary = AgesShadowsSetup.SetUpScene();
                var renderers = AgesShadowsSetup.AllRenderers();
                report.Check(label + "setup adds the feature to every renderer",
                    renderers.Count > 0 && renderers.TrueForAll(r => AgesShadowsSetup.FindFeature(r) != null), $"{renderers.Count} renderers; {summary}");
                var issues = AgesShadowsSetup.Validate();
                report.Check(label + "setup leaves nothing to fix", issues.Count == 0, string.Join(" | ", issues.ConvertAll(i => i.Message)));

                // A still Game view repaints only on changes, so the very first frame has to show the shadow.
                AgesShadowWorld.Shutdown();
                AgesTestRender.Frame(camera, target);
                var first = AgesTestRender.Read(target);
                float firstFrame = DarkerFraction(lit, first);
                report.Check(label + "game camera shows the shadow on its first frame", firstFrame > 0.01f, $"{firstFrame * 100f:F2}% darker");
                UnityEngine.Object.DestroyImmediate(first);

                // both cameras alternate, as the Game and Scene views do
                Texture2D vsm = null, vsm2 = null;
                for (int i = 0; i < Frames; i++)
                {
                    AgesTestRender.Frame(camera, target);
                    if (i == Frames - 1) vsm = AgesTestRender.Read(target);
                    AgesTestRender.Frame(second, target);
                    if (i == Frames - 1) vsm2 = AgesTestRender.Read(target);
                }
                foreach (var (cam, name, picture, baseline) in new[] { (camera, "game camera", vsm, lit), (second, "second game camera", vsm2, lit2) })
                {
                    AgesShadowStatus.TryGet(cam, out var status);
                    report.Check(label + name + " is shadowed by virtual shadow maps", status.State == AgesShadowCameraState.Applied, $"{status.State} {status.Reason}");
                    float darker = DarkerFraction(baseline, picture);
                    report.Check(label + name + " picture has virtual shadows", darker > 0.01f, $"{darker * 100f:F2}% of pixels darker than without shadows");
                    Save(picture, Slug(label) + "-" + name.Replace(' ', '-'));
                    Save(baseline, Slug(label) + "-" + name.Replace(' ', '-') + "-lit");
                }
                // The Scene view camera, which the owner looks through while editing.
                SceneViewShot(report, label, sun, target);
                HotConversion(report, label, camera, target);

                // Where it breaks, for the log: the projected mask itself (the shader may still ignore it).
                AgesShadowsRendererFeature.DebugViewOverride = AgesShadowDebugView.ShadowMask;
                try
                {
                    var mask = Render(camera, target, 2);
                    var px = mask.GetPixels32();
                    int dark = 0;
                    foreach (var c in px) if (c.r + c.g + c.b < 150) dark++;
                    Save(mask, Slug(label) + "-mask");
                    report.Check(label + "projected shadow mask has shadows", dark > px.Length * 0.005f, $"{dark * 100f / px.Length:F2}% dark pixels");
                    UnityEngine.Object.DestroyImmediate(mask);
                }
                finally { AgesShadowsRendererFeature.DebugViewOverride = null; }
                UnityEngine.Object.DestroyImmediate(second.gameObject);
                foreach (var t in new[] { lit, lit2, vsm, vsm2 }) UnityEngine.Object.DestroyImmediate(t);
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(target);
                if (throwaway != null) EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            }
        }

        /// <summary>-agesKeepScene: render the project's own scene from its Main Camera instead of the built test geometry.</summary>
        static bool KeepScene => Array.IndexOf(Environment.GetCommandLineArgs(), "-agesKeepScene") >= 0;

        static string SceneArg()
        {
            var args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, "-agesScene");
            return i >= 0 && i + 1 < args.Length ? args[i + 1] : "Assets/Scenes/SampleScene.unity";
        }

        static Scene OpenScene(out Camera camera, out Light sun, bool withWall = true)
        {
            Scene scene;
            string template = SceneArg();
            if (File.Exists(template)) scene = EditorSceneManager.OpenScene(template, OpenSceneMode.Single);
            else
            {
                scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                var cam = new GameObject("Main Camera", typeof(Camera), typeof(UniversalAdditionalCameraData)) { tag = "MainCamera" };
                cam.transform.position = new Vector3(0, 1, -10);
                var camera0 = cam.GetComponent<Camera>();
                camera0.clearFlags = CameraClearFlags.SolidColor;
                camera0.backgroundColor = new Color(0.2f, 0.25f, 0.3f);
                RenderSettings.ambientMode = AmbientMode.Flat;
                RenderSettings.ambientLight = new Color(0.25f, 0.25f, 0.28f);
                var l = new GameObject("Directional Light", typeof(Light));
                l.GetComponent<Light>().type = LightType.Directional;
                l.transform.rotation = Quaternion.Euler(50, -30, 0);
            }
            camera = Camera.main;
            sun = null;
            foreach (var l in UnityEngine.Object.FindObjectsByType<Light>())
                if (l.type == LightType.Directional) sun = l;
            if (camera == null || sun == null) throw new InvalidOperationException("the scene needs a Main Camera and a directional light");
            if (KeepScene) return scene; // the project's own scene and camera, as they are
            var lit = new Material(Shader.Find("Universal Render Pipeline/Lit")) { hideFlags = HideFlags.DontSave, color = new Color(0.4f, 0.4f, 0.4f) };
            var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.GetComponent<Renderer>().sharedMaterial = lit;
            ground.transform.localScale = new Vector3(5, 1, 5);
            var wall = GameObject.CreatePrimitive(PrimitiveType.Cube);
            wall.name = "Wall";
            wall.GetComponent<Renderer>().sharedMaterial = lit;
            wall.transform.SetPositionAndRotation(new Vector3(0, 1.5f, 3), Quaternion.identity);
            wall.transform.localScale = new Vector3(3, 3, 0.5f);
            if (!withWall) UnityEngine.Object.DestroyImmediate(wall);
            camera.transform.SetPositionAndRotation(new Vector3(-4, 5, 11), Quaternion.Euler(25, 160, 0));
            return scene;
        }

        static Texture2D Render(Camera camera, RenderTexture target, int frames)
        {
            for (int i = 0; i < frames - 1; i++) AgesTestRender.Frame(camera, target);
            AgesTestRender.Frame(camera, target);
            return AgesTestRender.Read(target);
        }

        /// <summary>The share of pixels that are clearly darker in <paramref name="b"/>.</summary>
        static float DarkerFraction(Texture2D a, Texture2D b)
        {
            var pa = a.GetPixels32();
            var pb = b.GetPixels32();
            int count = 0;
            for (int i = 0; i < pa.Length; i++)
            {
                int la = pa[i].r + pa[i].g + pa[i].b, lb = pb[i].r + pb[i].g + pb[i].b;
                if (la > 60 && lb < la * 0.8f) count++;
            }
            return count / (float)pa.Length;
        }

        static string Slug(string label) => System.Text.RegularExpressions.Regex.Replace(label, "[^a-zA-Z0-9]+", "-").Trim('-');

        static void Save(Texture2D tex, string name) => AgesTestRender.SavePng(tex, name);

        // ---- Play mode: the camera renders through the player loop, as the Game view does ----

        const string PlayKey = "Ages.Shadows.GameCameraCheck.Play";
        static int s_Frame, s_Stage;
        static Texture2D s_Lit;
        static System.Diagnostics.Stopwatch s_Clock;
        static RenderTexture s_Target;

        /// <summary>
        /// Builds the scene, sets virtual shadow maps up, enters Play mode and checks the Main Camera's picture there.
        /// -executeMethod Ages.Shadows.Editor.Tests.VsmGameCameraCheck.RunPlayMode
        /// </summary>
        public static void RunPlayMode()
        {
            var scene = OpenScene(out var camera, out var sun);
            sun.shadows = LightShadows.Soft;
            AgesShadowsSetup.SetUpScene();
            Directory.CreateDirectory("Assets/AgesGameCameraCheck");
            EditorSceneManager.SaveScene(scene, "Assets/AgesGameCameraCheck/Check.unity");
            AssetDatabase.SaveAssets();
            SessionState.SetBool(PlayKey, true);
            HookPlay(); // survives Play mode when the project turns the domain reload off (the URP template does)
            EditorApplication.EnterPlaymode();
        }

        [InitializeOnLoadMethod]
        static void HookPlay()
        {
            if (!SessionState.GetBool(PlayKey, false)) return;
            s_Stage = 0;
            EditorApplication.update -= PlayUpdate;
            EditorApplication.update += PlayUpdate;
        }

        static void PlayUpdate()
        {
            if (!EditorApplication.isPlaying) return;
            EditorApplication.QueuePlayerLoopUpdate();
            if (s_Clock == null) s_Clock = System.Diagnostics.Stopwatch.StartNew();
            if (s_Clock.Elapsed.TotalSeconds > 150)
            {
                Debug.Log($"AGES-FAIL play mode: timed out in stage {s_Stage} (camera {Camera.main}, frame {s_Frame})");
                EditorApplication.Exit(1);
                return;
            }
            var camera = Camera.main;
            var sun = RenderSettings.sun != null ? RenderSettings.sun : UnityEngine.Object.FindAnyObjectByType<Light>();
            if (camera == null || sun == null) return;
            s_Frame++;
            var report = new AgesReport();
            if (s_Stage == 0)
            {
                s_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32);
                camera.targetTexture = s_Target; // the player loop renders it, like the Game view
                sun.shadows = LightShadows.None;
                s_Stage = 1;
                s_Frame = 0;
            }
            else if (s_Stage == 1 && s_Frame >= 8)
            {
                s_Lit = AgesTestRender.Read(s_Target);
                sun.shadows = LightShadows.Soft;
                s_Stage = 2;
                s_Frame = 0;
            }
            else if (s_Stage == 2 && s_Frame >= 30)
            {
                var vsm = AgesTestRender.Read(s_Target);
                AgesShadowStatus.TryGet(camera, out var status);
                report.Check("play mode: game camera is shadowed by virtual shadow maps", status.State == AgesShadowCameraState.Applied,
                    $"{status.State} {status.Reason}");
                float darker = DarkerFraction(s_Lit, vsm);
                report.Check("play mode: game camera picture has virtual shadows", darker > 0.01f, $"{darker * 100f:F2}% of pixels darker than without shadows");
                Save(vsm, "play-vsm");
                Save(s_Lit, "play-lit");
                SessionState.SetBool(PlayKey, false);
                EditorApplication.update -= PlayUpdate;
                if (Application.isBatchMode) EditorApplication.Exit(report.Failures == 0 ? 0 : 1);
                else EditorApplication.ExitPlaymode();
            }
        }

    }
}
