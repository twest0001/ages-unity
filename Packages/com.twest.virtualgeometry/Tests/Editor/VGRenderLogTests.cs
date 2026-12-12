// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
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

        [Test]
        public void GameSceneAndPreviewCamerasAndReflectionProbe_LeaveNoBufferUnbound()
        {
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null || !SystemInfo.supportsComputeShaders)
                Assert.Ignore("needs a GPU with compute shaders");

            string dir = Folder + "/LogTest";
            Ages.EditorKit.AgesPaths.Ensure(dir);
            var data = ScriptableObject.CreateInstance<UniversalRendererData>();
            AssetDatabase.CreateAsset(data, dir + "/Renderer.asset");
            Assert.IsTrue(VGFeatureSetup.Install(data));
            var asset = UniversalRenderPipelineAsset.Create(data);
            AssetDatabase.CreateAsset(asset, dir + "/Pipeline.asset");
            GraphicsSettings.defaultRenderPipeline = asset;
            QualitySettings.renderPipeline = asset;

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
