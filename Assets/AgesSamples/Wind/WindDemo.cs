// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Plays the wind demo's timeline in Play mode and writes one PNG per frame.
using System;
using System.IO;
using Ages;
using Ages.Wind;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

[DefaultExecutionOrder(1000)]
public class WindDemo : MonoBehaviour
{
    public const int Fps = 30, Frames = 30 * Fps;
    const int Width = 1920, Height = 1080, WarmUp = 90;

    public WindWorld world;
    public WindForce force;
    public Transform ball;
    public Transform flash;
    public int failures;

    int m_Frame = -WarmUp, m_Peak, m_Dropped;
    string m_Folder;
    RenderTexture m_Target;
    Texture2D m_Pixels;

    void Start()
    {
        m_Folder = Environment.GetEnvironmentVariable("AGES_RECORD") ?? "Temp/wind-frames";
        Directory.CreateDirectory(m_Folder);
        Time.captureFramerate = Fps;
        Pipeline();
        m_Target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 4 };
        m_Pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
        Drive(0f);
    }

    // 4096 shadow map, four cascades over what the camera sees, soft shadows high.
    static void Pipeline()
    {
        var asset = Instantiate((UniversalRenderPipelineAsset)GraphicsSettings.currentRenderPipeline);
#if UNITY_EDITOR
        var s = new UnityEditor.SerializedObject(asset);
        s.FindProperty("m_MainLightShadowsSupported").boolValue = true;
        s.FindProperty("m_MainLightShadowmapResolution").intValue = 4096;
        s.FindProperty("m_ShadowCascadeCount").intValue = 4;
        s.FindProperty("m_ShadowDistance").floatValue = 40f;
        s.FindProperty("m_Cascade4Split").vector3Value = new Vector3(0.15f, 0.35f, 0.6f);
        s.FindProperty("m_SoftShadowsSupported").boolValue = true;
        s.FindProperty("m_SoftShadowQuality").intValue = 3;
        s.ApplyModifiedPropertiesWithoutUndo();
#endif
        QualitySettings.renderPipeline = asset;
    }

    static float Ramp(float t, float from, float to) => Mathf.SmoothStep(0f, 1f, Mathf.InverseLerp(from, to, t));

    void Drive(float t)
    {
        float speed = t < 4f ? 0.3f : t < 11f ? 8f : t < 18f ? 18f : t < 23f ? 0.5f : 2f;
        world.speed = speed;
        // Blowing to the right, then swung round to blow at the camera's left.
        float yaw = Mathf.Lerp(90f, 225f, Ramp(t, 15f, 16.5f));
        if (t >= 18f) yaw = 90f;
        world.transform.rotation = Quaternion.Euler(0f, yaw, 0f);

        bool rolling = t >= 23f;
        ball.gameObject.SetActive(rolling);
        if (rolling)
        {
            float u = Mathf.InverseLerp(23f, 30f, t);
            ball.position = new Vector3(Mathf.Lerp(-11f, 11f, u), 0.75f, -2.5f + 2.5f * Mathf.Sin(u * 6.2f));
        }
    }

    void Blast(Vector3 at)
    {
        force.transform.position = at;
        force.Fire();
        flash.position = at;
    }

    void LateUpdate()
    {
        try { Step(); }
        catch (Exception e)
        {
            Debug.LogException(e);
            Finish(1);
        }
    }

    void Step()
    {
        if (m_Frame >= 0)
        {
            Capture(Path.Combine(m_Folder, $"frame_{m_Frame:00000}.png"));
            m_Peak = Mathf.Max(m_Peak, (int)world.LastInfo.promoted_count);
            m_Dropped = Mathf.Max(m_Dropped, (int)world.LastInfo.dropped_promotions);
            if (m_Frame % (2 * Fps) == Fps) LogBend();
        }
        if (++m_Frame >= Frames)
        {
            Check(m_Peak > 0, "wind.demo.promotion", $"peak {m_Peak} own tracks, most dropped in a frame {m_Dropped}");
            Finish(failures == 0 ? 0 : 1);
            return;
        }
        float t = Mathf.Max(m_Frame, 0) / (float)Fps;
        Drive(t);
        if (m_Frame == 19 * Fps) Blast(new Vector3(-3.5f, 0.6f, -1f));
        if (m_Frame == 21 * Fps) Blast(new Vector3(3.5f, 0.6f, 1f));
        bool flashing = (t >= 19f && t < 19.35f) || (t >= 21f && t < 21.35f);
        flash.gameObject.SetActive(flashing);
        if (m_Frame == 27 * Fps)
        {
#if UNITY_EDITOR
            var record = HotSwap.Swap("wind");
            Check(record != null && record.Succeeded, "wind.demo.hotswap",
                  record == null ? "no record" : $"{record.Milliseconds:F1} ms");
#endif
        }
    }

    void LogBend()
    {
        if (world.Bones == null) return;
        var rotations = new AgesWindBoneXform[(int)world.LastInfo.bone_count];
        world.Bones.GetData(rotations);
        float largest = 0f;
        foreach (var bone in rotations)
            largest = Mathf.Max(largest, 2f * Mathf.Acos(Mathf.Clamp01(Mathf.Abs(bone.rot.w))) * Mathf.Rad2Deg);
        Debug.Log($"wind demo t={m_Frame / (float)Fps:F0}s speed {world.speed} largest bone angle {largest:F1} deg, own tracks {world.LastInfo.promoted_count}");
    }

    void Check(bool ok, string name, string detail)
    {
        if (!ok) failures++;
        Debug.Log($"{(ok ? "AGES-PASS" : "AGES-FAIL")} {name} {detail}");
    }

    void Capture(string path)
    {
        var camera = Camera.main;
        var request = new RenderPipeline.StandardRequest { destination = m_Target };
        if (!RenderPipeline.SupportsRenderRequest(camera, request)) throw new InvalidOperationException("render requests are not supported");
        RenderPipeline.SubmitRenderRequest(camera, request);
        var previous = RenderTexture.active;
        RenderTexture.active = m_Target;
        m_Pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
        m_Pixels.Apply();
        RenderTexture.active = previous;
        File.WriteAllBytes(path, m_Pixels.EncodeToPNG());
    }

    void Finish(int code)
    {
        enabled = false;
        Time.captureFramerate = 0;
#if UNITY_EDITOR
        UnityEditor.SessionState.SetInt("ages.exit", code);
#endif
    }
}
