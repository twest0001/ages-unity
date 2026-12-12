// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.SceneManagement;
using VirtualGeometry.EditorTools;

namespace VirtualGeometry.Tests
{
    /// <summary>GPU test: every kind of camera, and a reflection probe, renders with virtual geometry in the scene without the
    /// graphics API reporting a shader buffer that was never bound ("Shader requires a compute buffer ... but none provided").</summary>
    public sealed class VGRenderLogTests
    {
        const string Folder = "Assets/AGES/VGTests";
        readonly List<string> _logs = new List<string>();
        RenderPipelineAsset _savedDefault, _savedQuality;

        void OnLog(string message, string stack, LogType type) { if (type != LogType.Log) _logs.Add(message); }

        [SetUp]
        public void SetUp()
        {
            Ages.EditorKit.AgesPaths.Ensure(Folder);
            _savedDefault = GraphicsSettings.defaultRenderPipeline;
            _savedQuality = QualitySettings.renderPipeline;
            _logs.Clear();
        }

        [TearDown]
        public void TearDown()
        {
            Application.logMessageReceived -= OnLog;
            GraphicsSettings.defaultRenderPipeline = _savedDefault;
            QualitySettings.renderPipeline = _savedQuality;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            foreach (string guid in AssetDatabase.FindAssets("t:VGMeshAsset", new[] { VGProjectSettings.DataFolder }))
                if (AssetDatabase.GUIDToAssetPath(guid).Contains("VGLogTest")) AssetDatabase.DeleteAsset(AssetDatabase.GUIDToAssetPath(guid));
            AssetDatabase.DeleteAsset(Folder + "/LogTest");
            VGTextureBaker.Reset();
        }

        static Mesh Sphere(string name)
        {
            const int rings = 24, segments = 32;
            var v = new List<Vector3>();
            var t = new List<int>();
            for (int r = 0; r <= rings; r++)
                for (int s = 0; s <= segments; s++)
                {
                    float a = Mathf.PI * r / rings, b = 2 * Mathf.PI * s / segments;
                    v.Add(new Vector3(Mathf.Sin(a) * Mathf.Cos(b), Mathf.Cos(a), Mathf.Sin(a) * Mathf.Sin(b)));
                }
            for (int r = 0; r < rings; r++)
                for (int s = 0; s < segments; s++)
                {
                    int i = r * (segments + 1) + s, j = i + segments + 1;
                    t.AddRange(new[] { i, j, i + 1, i + 1, j, j + 1 });
                }
            var m = new Mesh { name = name, indexFormat = IndexFormat.UInt32 };
            m.SetVertices(v);
            m.SetNormals(v);
            m.SetTriangles(t, 0);
            return m;
        }

        void InstallPipeline(string dir, bool deferred)
        {
            Ages.EditorKit.AgesPaths.Ensure(dir);
            var data = ScriptableObject.CreateInstance<UniversalRendererData>();
            data.renderingMode = deferred ? RenderingMode.Deferred : RenderingMode.Forward;
            AssetDatabase.CreateAsset(data, dir + "/Renderer" + (deferred ? "Deferred" : "Forward") + ".asset");
            Assert.IsTrue(VGFeatureSetup.Install(data));
            var asset = UniversalRenderPipelineAsset.Create(data);
            AssetDatabase.CreateAsset(asset, dir + "/Pipeline" + (deferred ? "Deferred" : "Forward") + ".asset");
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;
        }

        // A VG sphere of radius 1 at the origin; a small unlit red cube at the given z; a camera on -z. Returns the centre pixel.
        Color32 CenterPixelWithCubeAt(float cubeZ, Scene scene, GameObject cube, Camera cam, RenderTexture rt)
        {
            cube.transform.position = new Vector3(0, 0, cubeZ);
            for (int i = 0; i < 10; i++) cam.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(rt.width, rt.height, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, rt.width, rt.height), 0, 0);
            RenderTexture.active = previous;
            var pixel = tex.GetPixel(rt.width / 2, rt.height / 2);
            Object.DestroyImmediate(tex);
            return pixel;
        }

        [TestCase(false)]
        [TestCase(true)]
        public void PlainMeshBehindAVirtualGeometryWall_IsHidden_AndVisibleInFront(bool deferred)
        {
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null || !SystemInfo.supportsComputeShaders)
                Assert.Ignore("needs a GPU with compute shaders");
            string dir = Folder + "/LogTest";
            InstallPipeline(dir, deferred);
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var mesh = Sphere("VGLogTestWall");
            AssetDatabase.CreateAsset(mesh, dir + "/Wall" + (deferred ? "D" : "F") + ".asset");
            var lit = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            lit.SetColor("_BaseColor", Color.green);
            AssetDatabase.CreateAsset(lit, dir + "/Wall" + (deferred ? "D" : "F") + ".mat");
            var wall = new GameObject("wall") { isStatic = true };
            wall.AddComponent<MeshFilter>().sharedMesh = mesh;
            wall.AddComponent<MeshRenderer>().sharedMaterial = lit;
            var s = VGProjectSettings.instance;
            int savedMin = s.minTriangles; bool savedStatic = s.staticOnly;
            s.minTriangles = 200; s.staticOnly = true;
            try { VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult())); }
            finally { s.minTriangles = savedMin; s.staticOnly = savedStatic; }
            Assert.IsNotNull(wall.GetComponent<VirtualGeometryRenderer>(), "the wall was converted");

            var unlit = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
            unlit.SetColor("_BaseColor", Color.red);
            AssetDatabase.CreateAsset(unlit, dir + "/Red" + (deferred ? "D" : "F") + ".mat");
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            cube.GetComponent<MeshRenderer>().sharedMaterial = unlit;
            cube.transform.localScale = Vector3.one * 0.3f;
            var light = new GameObject("sun").AddComponent<Light>();
            light.type = LightType.Directional;
            var rt = new RenderTexture(64, 64, 24);
            var cam = new GameObject("cam").AddComponent<Camera>();
            cam.transform.position = new Vector3(0, 0, -4);
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = Color.blue;
            cam.targetTexture = rt;
            try
            {
                var wallOnly = CenterPixelWithCubeAt(4f, scene, cube, cam, rt);  // far behind the sphere
                Assert.Greater(wallOnly.g, wallOnly.r, $"the VG wall is not drawn at all (pixel {wallOnly}, deferred {deferred})");
                var behind = CenterPixelWithCubeAt(1.6f, scene, cube, cam, rt); // just behind the sphere's far side: hidden whichever way it is wound
                var front = CenterPixelWithCubeAt(-2f, scene, cube, cam, rt);   // between camera and sphere: visible
                Assert.Less(behind.r, 200, $"the cube behind the VG wall shows through (pixel {behind}, deferred {deferred})");
                Assert.Greater(front.r, 200, $"the cube in front of the VG wall is not drawn (pixel {front}, deferred {deferred})");
            }
            finally
            {
                Object.DestroyImmediate(cam.gameObject);
                rt.Release();
                Object.DestroyImmediate(rt);
            }
        }

        static Color32 Center(Camera cam, RenderTexture rt)
        {
            cam.targetTexture = rt;
            for (int i = 0; i < 10; i++) cam.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = rt;
            var tex = new Texture2D(rt.width, rt.height, TextureFormat.RGB24, false);
            tex.ReadPixels(new Rect(0, 0, rt.width, rt.height), 0, 0);
            RenderTexture.active = previous;
            var pixel = tex.GetPixel(rt.width / 2, rt.height / 2);
            Object.DestroyImmediate(tex);
            return pixel;
        }

        [Test]
        public void DebugViewOverride_ChangesOnlyTheCameraItIsSetOn()
        {
            var a = new GameObject("a").AddComponent<Camera>();
            var b = new GameObject("b").AddComponent<Camera>();
            try
            {
                Assert.AreEqual(VGDebugView.None, VGDebugOverride.Of(a));
                VGDebugOverride.Set(a, VGDebugView.Clusters);
                Assert.AreEqual(VGDebugView.Clusters, VGDebugOverride.Of(a));
                Assert.AreEqual(VGDebugView.None, VGDebugOverride.Of(b), "other cameras keep the feature's setting");
                Assert.AreEqual(VGDebugView.Depth, VGDebugOverride.Get(b, VGDebugView.Depth));
                VGDebugOverride.Set(a, VGDebugView.None);
                Assert.AreEqual(VGDebugView.None, VGDebugOverride.Of(a), "None removes the override");
            }
            finally { VGDebugOverride.Clear(); Object.DestroyImmediate(a.gameObject); Object.DestroyImmediate(b.gameObject); }
        }

        [Test]
        public void DebugViewOverride_ColorsThatCameraOnly()
        {
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null || !SystemInfo.supportsComputeShaders)
                Assert.Ignore("needs a GPU with compute shaders");
            string dir = Folder + "/LogTest";
            InstallPipeline(dir, false);
            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var mesh = Sphere("VGLogTestDebug");
            AssetDatabase.CreateAsset(mesh, dir + "/Debug.asset");
            var lit = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            lit.SetColor("_BaseColor", Color.white);
            AssetDatabase.CreateAsset(lit, dir + "/Debug.mat");
            var ball = new GameObject("ball") { isStatic = true };
            ball.AddComponent<MeshFilter>().sharedMesh = mesh;
            ball.AddComponent<MeshRenderer>().sharedMaterial = lit;
            var s = VGProjectSettings.instance;
            int savedMin = s.minTriangles; bool savedStatic = s.staticOnly;
            s.minTriangles = 200; s.staticOnly = true;
            try { VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult())); }
            finally { s.minTriangles = savedMin; s.staticOnly = savedStatic; }
            var light = new GameObject("sun").AddComponent<Light>();
            light.type = LightType.Directional;
            var rtA = new RenderTexture(64, 64, 24);
            var rtB = new RenderTexture(64, 64, 24);
            var a = new GameObject("a").AddComponent<Camera>();
            var b = new GameObject("b").AddComponent<Camera>();
            a.transform.position = b.transform.position = new Vector3(0, 0, -4);
            try
            {
                var plainA = Center(a, rtA);
                var plainB = Center(b, rtB);
                Assert.AreEqual(plainA, plainB, "same view, same picture");
                VGDebugOverride.Set(a, VGDebugView.Clusters);
                var debugA = Center(a, rtA);
                var stillB = Center(b, rtB);
                Assert.AreNotEqual(plainA, debugA, "the override colors camera a");
                Assert.AreEqual(plainB, stillB, "camera b is unchanged");
            }
            finally
            {
                VGDebugOverride.Clear();
                Object.DestroyImmediate(a.gameObject); Object.DestroyImmediate(b.gameObject);
                rtA.Release(); rtB.Release(); Object.DestroyImmediate(rtA); Object.DestroyImmediate(rtB);
            }
        }

        [Test]
        public void GameSceneAndPreviewCamerasAndReflectionProbe_LeaveNoBufferUnbound()
        {
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null || !SystemInfo.supportsComputeShaders)
                Assert.Ignore("needs a GPU with compute shaders");

            string dir = Folder + "/LogTest";
            InstallPipeline(dir, false);

            var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene);
            var mesh = Sphere("VGLogTest");
            AssetDatabase.CreateAsset(mesh, dir + "/Sphere.asset");
            var mat = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            AssetDatabase.CreateAsset(mat, dir + "/Mat.mat");
            var ball = new GameObject("ball") { isStatic = true };
            ball.AddComponent<MeshFilter>().sharedMesh = mesh;
            ball.AddComponent<MeshRenderer>().sharedMaterial = mat;
            var s = VGProjectSettings.instance;
            int savedMin = s.minTriangles; bool savedStatic = s.staticOnly;
            s.minTriangles = 200; s.staticOnly = true;
            try { VGJobs.RunNow(VGAuto.ConvertScene(scene, new VGResult())); }
            finally { s.minTriangles = savedMin; s.staticOnly = savedStatic; }
            Assert.IsNotNull(ball.GetComponent<VirtualGeometryRenderer>(), "the ball was converted");

            var light = new GameObject("sun").AddComponent<Light>();
            light.type = LightType.Directional;
            var rt = new RenderTexture(128, 128, 24);
            var cams = new List<Camera>();
            foreach (var type in new[] { CameraType.Game, CameraType.SceneView, CameraType.Preview })
            {
                var cam = new GameObject("cam " + type).AddComponent<Camera>();
                cam.transform.position = new Vector3(0, 0, -5);
                cam.targetTexture = rt;
                cam.cameraType = type;
                cams.Add(cam);
            }
            var probeObject = new GameObject("probe");
            var probe = probeObject.AddComponent<ReflectionProbe>();
            probe.mode = ReflectionProbeMode.Realtime;
            probe.refreshMode = ReflectionProbeRefreshMode.ViaScripting;
            probe.resolution = 32;

            Application.logMessageReceived += OnLog;
            try
            {
                for (int frame = 0; frame < 3; frame++)
                {
                    foreach (var cam in cams) cam.Render();
                    probe.RenderProbe();
                }
            }
            finally
            {
                Application.logMessageReceived -= OnLog;
                foreach (var cam in cams) Object.DestroyImmediate(cam.gameObject);
                rt.Release();
                Object.DestroyImmediate(rt);
            }

            var unbound = _logs.FindAll(m => m.Contains("none provided") || m.Contains("requires a compute buffer"));
            Assert.IsEmpty(unbound, "unbound buffers: " + string.Join(" | ", unbound));
        }
    }
}
