// Test scene: >= 1000 virtual-geometry instances, ordinary URP meshes cutting through them,
// a compare toggle (C key or button) and a frame-time readout.
using System;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;
using UnityEngine.Rendering;
using VirtualGeometry;
using VirtualGeometry.Raster;

public sealed class VGTestScene : MonoBehaviour
{
    public int instancesPerSide = 32;
    public float tileSize = 8f;
    [Tooltip("Levels of the stub terrain DAG (used until the mesh builder is present).")]
    public int stubLevels = 5;
    [Tooltip("Rock sphere segments per source mesh when the builder is present (triangles = segments^2; 1024 -> 1.05M).")]
    public int[] rockSegments = { 1024, 512, 384 };
    [Tooltip("Debug: also cast VG instances' shadows from the coarse proxy mesh (the old behaviour; turn the feature's Cast Shadows off).")]
    public bool proxyShadows;

    struct Source { public VGMeshAsset asset; public Mesh full, shadow; }
    struct Fallback { public MeshFilter filter; public MeshRenderer renderer; public int source; }

    readonly List<Source> m_Sources = new List<Source>();
    readonly List<Fallback> m_Fallbacks = new List<Fallback>();
    readonly List<int> m_Handles = new List<int>();
    readonly List<UnityEngine.Object> m_Owned = new List<UnityEngine.Object>();
    readonly FrameTiming[] m_Timing = new FrameTiming[1];
    GameObject m_Root;

    public int InstanceCount => m_Handles.Count;
    public bool UsingBuilder { get; private set; }
    public int MaxSourceTriangles { get; private set; }
    public double CpuMs { get; private set; }
    public double GpuMs { get; private set; }

    void Start() => Build();

    void OnDestroy() => Clear();

    public void Build()
    {
        Clear();
        m_Root = new GameObject("VG generated");
        CreateSources();

        var shader = Shader.Find("Universal Render Pipeline/Lit");
        var colors = new[] { new Color(.55f, .5f, .42f), new Color(.42f, .55f, .35f), new Color(.6f, .45f, .35f), new Color(.45f, .48f, .55f) };
        var materials = new Material[colors.Length];
        var vgMaterials = new VGMaterial[colors.Length];
        for (int i = 0; i < colors.Length; i++)
        {
            materials[i] = NewMaterial(shader, colors[i], 0f, 0.3f);
            var m = VGMaterial.Default;
            m.baseColor = VGMaterial.ShaderColor(colors[i]);
            m.smoothness = 0.3f;
            vgMaterials[i] = m;
        }

        var random = new System.Random(7);
        float half = (instancesPerSide - 1) * tileSize * 0.5f;
        for (int z = 0; z < instancesPerSide; z++)
        for (int x = 0; x < instancesPerSide; x++)
        {
            int source = random.Next(m_Sources.Count), color = random.Next(colors.Length);
            var position = new Vector3(x * tileSize - half, 0f, z * tileSize - half);
            var rotation = Quaternion.Euler(0f, 90f * random.Next(4), 0f);
            m_Handles.Add(VGScene.AddInstance(m_Sources[source].asset, Matrix4x4.TRS(position, rotation, Vector3.one), new[] { vgMaterials[color] }));

            var go = new GameObject("fallback");
            go.transform.SetParent(m_Root.transform, false);
            go.transform.SetPositionAndRotation(position, rotation);
            var filter = go.AddComponent<MeshFilter>();
            var renderer = go.AddComponent<MeshRenderer>();
            renderer.sharedMaterial = materials[color];
            m_Fallbacks.Add(new Fallback { filter = filter, renderer = renderer, source = source });
        }

        // Ordinary URP Lit geometry intersecting the virtual geometry: ground below and shapes half sunk into it.
        var red = NewMaterial(shader, new Color(.8f, .2f, .15f), 0f, 0.5f);
        var metal = NewMaterial(shader, new Color(.8f, .75f, .6f), 1f, 0.7f);
        var ground = Primitive(PrimitiveType.Cube, new Vector3(0, -3f, 0), new Vector3(half * 2 + 40, 1f, half * 2 + 40), NewMaterial(shader, new Color(.25f, .25f, .27f), 0f, 0.1f));
        ground.GetComponent<MeshRenderer>().shadowCastingMode = ShadowCastingMode.Off;
        for (int i = 0; i < 80; i++)
        {
            var p = new Vector3((float)(random.NextDouble() - 0.5) * 100f, 0f, -half + (float)random.NextDouble() * 80f);
            Primitive(i % 2 == 0 ? PrimitiveType.Cube : PrimitiveType.Sphere, p, Vector3.one * (1.5f + (float)random.NextDouble() * 2.5f), i % 3 == 0 ? metal : red)
                .transform.rotation = Quaternion.Euler(0, i * 37f, 0);
        }

        SetVirtualGeometry(true);
    }

    public void SetVirtualGeometry(bool on)
    {
        VGScene.Enabled = on;
        foreach (var f in m_Fallbacks)
        {
            // With VG on the renderer feature casts the shadows from the clusters themselves, so the ordinary renderer is off.
            f.filter.sharedMesh = on ? m_Sources[f.source].shadow : m_Sources[f.source].full;
            f.renderer.shadowCastingMode = on ? ShadowCastingMode.ShadowsOnly : ShadowCastingMode.On;
            f.renderer.enabled = !on || proxyShadows;
        }
    }

    void CreateSources()
    {
        // Track A's builder (editor only, found by name so this compiles without it).
        MethodInfo build = null;
        foreach (var assembly in AppDomain.CurrentDomain.GetAssemblies())
        {
            var type = assembly.GetType("VirtualGeometry.EditorTools.VGMeshBuilder");
            if (type == null) continue;
            foreach (var m in type.GetMethods(BindingFlags.Public | BindingFlags.Static))
                if (m.Name == "Build" && m.ReturnType == typeof(VGMeshAsset) && m.GetParameters().Length > 0 && m.GetParameters()[0].ParameterType == typeof(Mesh))
                    build = m;
        }
        UsingBuilder = build != null;

        for (int i = 0; i < 3; i++)
        {
            Source s;
            if (build != null)
            {
                var rock = VGDenseMeshes.Rock(rockSegments[i % rockSegments.Length], tileSize * 0.4f, i);
                var parameters = build.GetParameters();
                var args = new object[parameters.Length];
                args[0] = rock;
                for (int p = 1; p < args.Length; p++) args[p] = parameters[p].HasDefaultValue ? parameters[p].DefaultValue : null;
                var asset = (VGMeshAsset)build.Invoke(null, args);
                s = new Source { asset = asset, full = rock, shadow = asset.fallbackMesh != null ? asset.fallbackMesh : rock };
            }
            else
            {
                var asset = VGStubMeshFactory.CreateTerrainDag(stubLevels, tileSize, 0.35f + 0.35f * i);
                s = new Source { asset = asset, full = VGDenseMeshes.FromDagLevel(asset, 0), shadow = VGDenseMeshes.FromDagLevel(asset, Mathf.Max(0, asset.lodLevelCount - 3)) };
                m_Owned.Add(s.shadow);
            }
            MaxSourceTriangles = Mathf.Max(MaxSourceTriangles, s.asset.SourceTriangleCount);
            m_Owned.Add(s.asset);
            m_Owned.Add(s.full);
            m_Sources.Add(s);
        }
    }

    Material NewMaterial(Shader shader, Color color, float metallic, float smoothness)
    {
        var m = new Material(shader);
        m.SetColor("_BaseColor", color);
        m.SetFloat("_Metallic", metallic);
        m.SetFloat("_Smoothness", smoothness);
        m_Owned.Add(m);
        return m;
    }

    GameObject Primitive(PrimitiveType type, Vector3 position, Vector3 scale, Material material)
    {
        var go = GameObject.CreatePrimitive(type);
        go.transform.SetParent(m_Root.transform, false);
        go.transform.position = position;
        go.transform.localScale = scale;
        go.GetComponent<MeshRenderer>().sharedMaterial = material;
        return go;
    }

    void Clear()
    {
        foreach (var h in m_Handles) VGScene.RemoveInstance(h);
        m_Handles.Clear();
        m_Fallbacks.Clear();
        m_Sources.Clear();
        if (m_Root != null) DestroyImmediate(m_Root);
        foreach (var o in m_Owned) if (o != null) DestroyImmediate(o);
        m_Owned.Clear();
        VGScene.Enabled = true;
    }

    void Update()
    {
        if (Input.GetKeyDown(KeyCode.C)) SetVirtualGeometry(!VGScene.Enabled);
        FrameTimingManager.CaptureFrameTimings();
        if (FrameTimingManager.GetLatestTimings(1, m_Timing) > 0)
        {
            CpuMs = m_Timing[0].cpuFrameTime;
            GpuMs = m_Timing[0].gpuFrameTime;
        }
    }

    void OnGUI()
    {
        var s = VGGpuRaster.Stats;
        string vg = VGScene.Enabled
            ? $"VG clusters: {s.SwClusters + s.HwClusters:N0} (SW {s.SwClusters:N0} / HW {s.HwClusters:N0})\nVG triangles: {s.SwTriangles + s.HwTriangles:N0}"
            : "ordinary MeshRenderers";
        GUI.Box(new Rect(10, 10, 360, 110), $"CPU {CpuMs:F1} ms   GPU {GpuMs:F1} ms\ninstances: {InstanceCount:N0}\n{vg}");
        if (GUI.Button(new Rect(10, 125, 360, 32), VGScene.Enabled ? "Virtual geometry ON (C)" : "Virtual geometry OFF (C)"))
            SetVirtualGeometry(!VGScene.Enabled);
    }
}
